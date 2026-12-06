using System.Buffers.Binary;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class LargeAddressAwareService
{
    private const ushort LargeAddressAware = 0x0020, ImageDllCharacteristicsForceIntegrity = 0x0080;
    private readonly record struct Header(long FlagsOffset, ushort Flags, long CheckSumOffset, uint CheckSum, ushort DllCharacteristics);
    public sealed record Result(bool Changed, string? BackupPath);

    public static void Validate(string gameDirectory) => CheckNeedsPatch(ReadHeaderFromPath(Executable(gameDirectory)));

    public static bool? TryCheckEnabled(string gameDirectory)
    {
        try { return (ReadHeaderFromPath(Executable(gameDirectory)).Flags & LargeAddressAware) != 0; }
        catch { return null; }
    }

    public static Result Enable(string gameDirectory, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        string executable = Executable(gameDirectory);
        if (!CheckNeedsPatch(ReadHeaderFromPath(executable))) return new(false, null);

        ClearReadOnlyIfExists(executable);
        using var stream = new FileStream(executable, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
        var header = ReadHeader(stream);
        if (!CheckNeedsPatch(header)) return new(false, null);

        string backupFolder = AllocateUniqueBackupDirectory(Path.GetDirectoryName(executable)!, "LargeAddressAware");
        RejectLinks(backupFolder);
        Directory.CreateDirectory(backupFolder);
        string backupPath = Path.Combine(backupFolder, "War3.exe"), originalHash = ComputeSha256(stream);

        stream.Position = 0;
        using (var backup = new FileStream(backupPath, FileMode.CreateNew, FileAccess.Write, FileShare.None))
        {
            stream.CopyTo(backup);
            backup.Flush(true);
        }
        if (ComputeSha256(backupPath) != originalHash) throw new IOException("War3.exe 原始備份校驗失敗，未修改 LAA 標記。");

        WriteIndentedJson(Path.Combine(backupFolder, "backup.json"), new
        {
            OriginalSHA256 = originalHash, OriginalCharacteristics = header.Flags, header.FlagsOffset,
            OriginalCheckSum = header.CheckSum, header.CheckSumOffset, Executable = "War3.exe"
        });

        cancellationToken.ThrowIfCancellationRequested();
        try
        {
            ushort nextFlags = (ushort)(header.Flags | LargeAddressAware);
            WriteHeaderFields(stream, header.FlagsOffset, nextFlags, header.CheckSumOffset, null);
            uint expectedCheckSum = header.CheckSum != 0 ? ComputePeCheckSum(stream, header.CheckSumOffset) : 0;
            if (header.CheckSum != 0) WriteHeaderFields(stream, header.FlagsOffset, null, header.CheckSumOffset, expectedCheckSum);
            stream.Flush(true);
            var updated = ReadHeader(stream);
            if (updated.Flags != nextFlags || updated.CheckSum != expectedCheckSum)
                throw new IOException("LAA 標記或 PE 校驗和寫入後校驗失敗。");
        }
        catch (Exception failure)
        {
            try { WriteHeaderFields(stream, header.FlagsOffset, header.Flags, header.CheckSumOffset, header.CheckSum != 0 ? header.CheckSum : null); stream.Flush(true); }
            catch (Exception restoreFailure)
            {
                throw new IOException($"LAA 修改失敗且無法還原標記；原始檔案保留於 {backupPath}。", new AggregateException(failure, restoreFailure));
            }
            throw;
        }
        return new(true, backupPath);
    }

    private static bool CheckNeedsPatch(Header header)
    {
        if ((header.Flags & LargeAddressAware) != 0) return false;
        if ((header.DllCharacteristics & ImageDllCharacteristicsForceIntegrity) != 0)
            throw new IOException("War3.exe 已啟用強制簽章完整性檢查（FORCE_INTEGRITY），不可修改 PE 標頭；未修改檔案。");
        return true;
    }

    private static void WriteHeaderFields(FileStream stream, long flagsOffset, ushort? flags, long checkSumOffset, uint? checkSum)
    {
        Span<byte> buf = stackalloc byte[4];
        if (flags.HasValue) { BinaryPrimitives.WriteUInt16LittleEndian(buf, flags.Value); stream.Position = flagsOffset; stream.Write(buf[..2]); }
        if (checkSum.HasValue) { BinaryPrimitives.WriteUInt32LittleEndian(buf, checkSum.Value); stream.Position = checkSumOffset; stream.Write(buf); }
    }

    public static uint ComputePeCheckSum(Stream stream, long checkSumOffset)
    {
        long length = stream.Length;
        if (length > uint.MaxValue) throw new IOException("執行檔大小超過 PE32 校驗上限。");

        ulong sum = 0;
        byte[] buffer = new byte[65536];
        stream.Position = 0;
        bool hasCarry = false;
        byte carry = 0;
        static ulong Fold(ulong s, ushort word) { s += word; return (s & 0xFFFF) + (s >> 16); }

        for (long pos = 0; pos < length;)
        {
            int read = stream.Read(buffer, 0, (int)Math.Min(buffer.Length, length - pos));
            if (read <= 0) break;
            for (long k = Math.Max(checkSumOffset, pos), end = Math.Min(checkSumOffset + 4, pos + read); k < end; k++)
                buffer[k - pos] = 0;

            int i = 0;
            if (hasCarry) { sum = Fold(sum, (ushort)(carry | (buffer[0] << 8))); hasCarry = false; i = 1; }
            for (; i + 1 < read; i += 2) sum = Fold(sum, (ushort)(buffer[i] | (buffer[i + 1] << 8)));
            if (i < read) { carry = buffer[i]; hasCarry = true; }
            pos += read;
        }
        if (hasCarry) sum = Fold(sum, carry);
        return (uint)(((sum & 0xFFFF) + (sum >> 16)) + (ulong)length);
    }

    private static Header ReadHeaderFromPath(string path) { using var s = File.OpenRead(path); return ReadHeader(s); }
    private static ushort U16(ReadOnlySpan<byte> b, int o) => BinaryPrimitives.ReadUInt16LittleEndian(b[o..]);
    private static uint U32(ReadOnlySpan<byte> b, int o) => BinaryPrimitives.ReadUInt32LittleEndian(b[o..]);

    private static Header ReadHeader(Stream stream)
    {
        if (stream.Length < 64) throw InvalidImage();
        Span<byte> dos = stackalloc byte[64], coff = stackalloc byte[24], optHead = stackalloc byte[72], section = stackalloc byte[40];
        stream.Position = 0;
        stream.ReadExactly(dos);
        long peOffset = BinaryPrimitives.ReadInt32LittleEndian(dos[0x3c..]);
        if (U16(dos, 0) != 0x5a4d || peOffset < 64 || peOffset > stream.Length - 24) throw InvalidImage();

        stream.Position = peOffset;
        stream.ReadExactly(coff);
        ushort sections = U16(coff, 6), optionalBytes = U16(coff, 20), characteristics = U16(coff, 22);
        long sectionTableEnd = peOffset + 24 + optionalBytes + (long)sections * 40;
        if (U32(coff, 0) != 0x00004550 || U16(coff, 4) != 0x014c || sections is 0 or > 96 || optionalBytes < 96 ||
            sectionTableEnd > stream.Length || (characteristics & 0x0002) == 0 || (characteristics & 0x2000) != 0)
            throw InvalidImage();

        stream.ReadExactly(optHead);
        if (U16(optHead, 0) != 0x010b) throw InvalidImage();

        stream.Position = peOffset + 24 + optionalBytes;
        for (int index = 0; index < sections; index++)
        {
            stream.ReadExactly(section);
            uint size = U32(section, 16), offset = U32(section, 20);
            if (size != 0 && (offset < sectionTableEnd || (long)offset + size > stream.Length)) throw InvalidImage();
        }
        return new(peOffset + 22, characteristics, peOffset + 88, U32(optHead, 64), U16(optHead, 70));
    }

    private static IOException InvalidImage() => new("War3.exe 必須是完整的 32 位元 PE 遊戲執行檔，未修改檔案。");

    private static string Executable(string gameDirectory)
    {
        string path = Path.Combine(PathGuard.Full(gameDirectory), "War3.exe");
        RejectLinks(path);
        return path;
    }

    private static void RejectLinks(string path) => RejectLinksInAncestors(path, cur => new IOException("LAA 修改與備份不可跟隨連結：" + cur));
}
