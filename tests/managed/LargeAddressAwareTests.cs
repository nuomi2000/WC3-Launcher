using System.Buffers.Binary;
using System.IO;
using war3apienvWPF;

internal static class LargeAddressAwareTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "原檔 LAA");
        Directory.CreateDirectory(root);
        // Never execute or modify the reference EXE; use a private copy with its LAA bit cleared.
        byte[] reference = LoadReferenceExecutable();
        int pe = BinaryPrimitives.ReadInt32LittleEndian(reference.AsSpan(0x3c));
        int flagsOffset = pe + 22;
        byte[] original = (byte[])reference.Clone();
        ushort oldFlags = (ushort)(BinaryPrimitives.ReadUInt16LittleEndian(original.AsSpan(flagsOffset)) & ~0x20);
        BinaryPrimitives.WriteUInt16LittleEndian(original.AsSpan(flagsOffset), oldFlags);
        string executable = Path.Combine(root, "War3.exe");
        File.WriteAllBytes(executable, original);
        LargeAddressAwareService.Validate(root);
        var result = LargeAddressAwareService.Enable(root);
        byte[] updated = File.ReadAllBytes(executable);
        check(result.Changed && result.BackupPath is not null && File.ReadAllBytes(result.BackupPath).SequenceEqual(original),
            "LAA backs up the exact original Warcraft executable before modifying its flag");
        check(updated.Length == original.Length &&
            BinaryPrimitives.ReadUInt16LittleEndian(updated.AsSpan(flagsOffset)) == (oldFlags | 0x20),
            "LAA sets the existing PE Characteristics flag without changing file size or other flags");
        int checkSumOffset = pe + 24 + 64;
        uint oldCheckSum = BinaryPrimitives.ReadUInt32LittleEndian(original.AsSpan(checkSumOffset));
        uint newCheckSum = BinaryPrimitives.ReadUInt32LittleEndian(updated.AsSpan(checkSumOffset));
        using (var ms = new MemoryStream(updated, writable: false))
        {
            uint expectedCheckSum = oldCheckSum == 0 ? 0u : LargeAddressAwareService.ComputePeCheckSum(ms, checkSumOffset);
            check(newCheckSum == expectedCheckSum,
                "LAA recalculates non-zero OptionalHeader.CheckSum to keep PE header checksum valid");
        }
        byte[] restoredComparison = (byte[])updated.Clone();
        BinaryPrimitives.WriteUInt16LittleEndian(restoredComparison.AsSpan(flagsOffset), oldFlags);
        BinaryPrimitives.WriteUInt32LittleEndian(restoredComparison.AsSpan(checkSumOffset), oldCheckSum);
        check(restoredComparison.SequenceEqual(original), "LAA preserves every original EXE byte except the flag and PE CheckSum");
        var repeated = LargeAddressAwareService.Enable(root);
        check(!repeated.Changed && repeated.BackupPath is null && File.ReadAllBytes(executable).SequenceEqual(updated) &&
            Directory.GetDirectories(Path.Combine(root, "Backups")).Length == 1,
            "An already-enabled EXE is not modified again or given redundant backups");

        int dllCharsOffset = pe + 24 + 70;
        string fiLaaDir = Path.Combine(fixture, "force-integrity-already-laa");
        Directory.CreateDirectory(fiLaaDir);
        byte[] fiAlreadyLaa = (byte[])updated.Clone();
        ushort dllChars = BinaryPrimitives.ReadUInt16LittleEndian(fiAlreadyLaa.AsSpan(dllCharsOffset));
        BinaryPrimitives.WriteUInt16LittleEndian(fiAlreadyLaa.AsSpan(dllCharsOffset), (ushort)(dllChars | 0x0080));
        File.WriteAllBytes(Path.Combine(fiLaaDir, "War3.exe"), fiAlreadyLaa);
        bool validateAllowedAlreadyLaa = !Rejects(() => LargeAddressAwareService.Validate(fiLaaDir));
        var enableAlreadyLaaResult = LargeAddressAwareService.Enable(fiLaaDir);
        byte[] fiNotLaa = (byte[])original.Clone();
        BinaryPrimitives.WriteUInt16LittleEndian(fiNotLaa.AsSpan(dllCharsOffset), (ushort)(dllChars | 0x0080));
        string fiNotLaaDir = Path.Combine(fixture, "force-integrity-no-laa");
        Directory.CreateDirectory(fiNotLaaDir);
        File.WriteAllBytes(Path.Combine(fiNotLaaDir, "War3.exe"), fiNotLaa);
        check(validateAllowedAlreadyLaa && !enableAlreadyLaaResult.Changed &&
              Rejects(() => LargeAddressAwareService.Validate(fiNotLaaDir)) &&
              Rejects(() => LargeAddressAwareService.Enable(fiNotLaaDir)),
            "LargeAddressAwareService.Validate matches Enable by allowing already-LAA FORCE_INTEGRITY executables and rejecting non-LAA FORCE_INTEGRITY");

        string payload = Path.Combine(fixture, "替代檔舊安裝包");
        Directory.CreateDirectory(payload);
        File.WriteAllText(Path.Combine(payload, "wAr3.ExE"), "replacement EXE must not be copied");
        File.WriteAllText(Path.Combine(payload, "SodaFat.mix"), "new loader");
        FileCopyService.CopyCoreFilesAsync(payload, root).GetAwaiter().GetResult();
        check(File.ReadAllBytes(executable).SequenceEqual(updated) && File.ReadAllText(Path.Combine(root, "SodaFat.mix")) == "new loader",
            "Old payloads cannot overwrite the player's original War3.exe while installing the other core files");
        string missing = Path.Combine(fixture, "missing-original");
        FileCopyService.CopyCoreFilesAsync(payload, missing).GetAwaiter().GetResult();
        check(!File.Exists(Path.Combine(missing, "War3.exe")), "Core copying never installs a substitute EXE even if an original is absent");

        File.SetAttributes(executable, File.GetAttributes(executable) | FileAttributes.ReadOnly);
        try
        {
            check(!LargeAddressAwareService.Enable(root).Changed, "An already-enabled read-only EXE requires no write access");
        }
        finally { File.SetAttributes(executable, File.GetAttributes(executable) & ~FileAttributes.ReadOnly); }
        File.WriteAllBytes(executable, original);
        using (var locked = new FileStream(executable, FileMode.Open, FileAccess.Read, FileShare.Read))
            check(Rejects(() => LargeAddressAwareService.Enable(root)), "An executing or locked EXE is rejected before LAA writes");
        string cancelled = Path.Combine(fixture, "cancelled-LAA");
        Directory.CreateDirectory(cancelled); File.WriteAllBytes(Path.Combine(cancelled, "War3.exe"), original);
        bool rejectedCancellation = false;
        try { LargeAddressAwareService.Enable(cancelled, new CancellationToken(true)); }
        catch (OperationCanceledException) { rejectedCancellation = true; }
        check(rejectedCancellation && File.ReadAllBytes(Path.Combine(cancelled, "War3.exe")).SequenceEqual(original) &&
            !Directory.Exists(Path.Combine(cancelled, "Backups")), "Cancellation preserves the original EXE without starting a backup");

        var malformed = new List<byte[]> { Array.Empty<byte>(), new byte[64], original[..64] };
        byte[] BadField(int offset, ushort value)
        {
            byte[] bytes = (byte[])original.Clone(); BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(offset), value); return bytes;
        }
        malformed.Add(BadField(0, 0));
        malformed.Add(BadField(pe, 0));
        malformed.Add(BadField(pe + 4, 0x8664));
        malformed.Add(BadField(pe + 6, 0));
        malformed.Add(BadField(pe + 6, 97));
        malformed.Add(BadField(pe + 20, 0));
        malformed.Add(BadField(pe + 22, (ushort)(oldFlags | 0x2000)));
        malformed.Add(BadField(pe + 24, 0x20b));
        byte[] badOffset = (byte[])original.Clone(); BinaryPrimitives.WriteInt32LittleEndian(badOffset.AsSpan(0x3c), int.MaxValue); malformed.Add(badOffset);
        malformed.Add(original[..(pe + 26)]);
        for (int index = 0; index < malformed.Count; index++)
        {
            string game = Path.Combine(fixture, "invalid-LAA-" + index);
            Directory.CreateDirectory(game); File.WriteAllBytes(Path.Combine(game, "War3.exe"), malformed[index]);
            check(Rejects(() => LargeAddressAwareService.Enable(game)) &&
                File.ReadAllBytes(Path.Combine(game, "War3.exe")).SequenceEqual(malformed[index]) && !Directory.Exists(Path.Combine(game, "Backups")),
                "Malformed, truncated, DLL or unsupported PE image is rejected unchanged: " + index);
        }
    }

    private static bool Rejects(Action action)
    {
        try { action(); return false; }
        catch (IOException) { return true; }
    }

    private static byte[] LoadReferenceExecutable()
    {
        for (var directory = new DirectoryInfo(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
        {
            foreach (string rel in new[] { "FULLPACK/root/War3.exe", "runtime/japi-2.0.9/bin/YDWEConfig.exe", "artifacts/native/Release/YDWEConfig.exe" })
            {
                string candidate = Path.Combine(directory.FullName, rel);
                if (!File.Exists(candidate)) continue;
                byte[] bytes = File.ReadAllBytes(candidate);
                int pe = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(0x3c));
                int checkSumOffset = pe + 24 + 64;
                if (BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(checkSumOffset)) == 0u)
                {
                    using var ms = new MemoryStream(bytes, writable: false);
                    uint sum = LargeAddressAwareService.ComputePeCheckSum(ms, checkSumOffset);
                    BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(checkSumOffset), sum);
                }
                return bytes;
            }
        }
        throw new IOException("Missing 32-bit PE32 executable test fixture.");
    }
}
