using System.Buffers;
using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Runtime.ExceptionServices;
using System.Text;

namespace war3launcherWPF.Services;

[Flags]
public enum MpqFileFlags : uint
{
    None = 0,
    Imploded = 0x00000100,
    CompressedMulti = 0x00000200,
    Compressed = 0x0000FF00,
    Encrypted = 0x00010000,
    BlockOffsetAdjustedKey = 0x00020000,
    PatchFile = 0x00100000,
    SingleUnit = 0x01000000,
    DeleteMarker = 0x02000000,
    SectorCrc = 0x04000000,
    Exists = 0x80000000,
}

public sealed class MpqFileSpec(string name, byte[] data, MpqFileFlags flags = MpqFileFlags.Exists | MpqFileFlags.CompressedMulti)
{
    public string Name { get; } = name;
    public byte[] Data { get; } = data;
    public MpqFileFlags TargetFlags { get; set; } = flags;

    public static MpqFileSpec New(Stream stream, string fileName, bool leaveOpen = false)
    {
        using var ms = new MemoryStream();
        stream.CopyTo(ms);
        if (!leaveOpen) stream.Dispose();
        return new MpqFileSpec(fileName, ms.ToArray());
    }
}

public sealed class W3iMapInfo
{
    public int FormatVersion { get; set; }
    public int MapVersion { get; set; }
    public int EditorVersion { get; set; }
    public string? MapName { get; set; }
    public string? MapAuthor { get; set; }
    public string? MapDescription { get; set; }
    public string? RecommendedPlayers { get; set; }
    public List<int> Players { get; } = new();

    public static W3iMapInfo Read(BinaryReader reader)
    {
        int fv = reader.ReadInt32();
        if (fv is not (8 or 10 or 11 or 15 or 18 or 23 or 24 or 25 or 26 or 27 or 28 or 31 or 32 or 33))
            throw new InvalidDataException($"不支援的 war3map.w3i 版本：{fv}");

        var info = new W3iMapInfo { FormatVersion = fv };
        if (fv >= 18) { info.MapVersion = reader.ReadInt32(); info.EditorVersion = reader.ReadInt32(); }
        if (fv >= 27) SkipBytes(reader, 16);

        info.MapName = ReadCString(reader);
        info.MapAuthor = ReadCString(reader);
        info.MapDescription = ReadCString(reader);
        info.RecommendedPlayers = ReadCString(reader);

        SkipBytes(reader, (fv == 8 ? 24 : 0) + 32 + (fv >= 15 ? 16 : 0));
        int width = reader.ReadInt32(), height = reader.ReadInt32();
        if (width is < 0 or > 65536 || height is < 0 or > 65536) throw new InvalidDataException("地圖尺寸無效。");
        SkipBytes(reader, (fv == 8 ? 4 : 0) + 5);

        if (fv >= 23)
        {
            SkipBytes(reader, 4); SkipStrings(reader, 4); SkipBytes(reader, 4); SkipStrings(reader, 4);
            SkipBytes(reader, fv >= 25 ? 24 : 20); SkipStrings(reader, 1);
            SkipBytes(reader, 5 + (fv >= 28 ? 4 : 0) + (fv >= 31 ? 8 : 0) + (fv >= 32 ? 8 : 0) + (fv >= 33 ? 4 : 0));
        }
        else
        {
            if (fv >= 18) SkipBytes(reader, 4);
            if (fv == 15) SkipStrings(reader, 1);
            if (fv >= 10) SkipStrings(reader, 2);
            if (fv >= 11) SkipStrings(reader, 1);
            if (fv >= 18) SkipBytes(reader, 4);
            if (fv == 15) SkipStrings(reader, 1);
            if (fv >= 11) SkipStrings(reader, 3);
        }

        int playerCount = reader.ReadInt32();
        if (playerCount is < 0 or > 64) throw new InvalidDataException("玩家數量無效。");
        for (int i = 0; i < playerCount; i++)
        {
            info.Players.Add(reader.ReadInt32());
            SkipBytes(reader, 12); SkipStrings(reader, 1); SkipBytes(reader, 16 + (fv >= 31 ? 8 : 0));
        }

        try
        {
            int forceCount = reader.ReadInt32();
            if (forceCount is >= 0 and <= 64)
                for (int i = 0; i < forceCount; i++) { SkipBytes(reader, 8); SkipStrings(reader, 1); }
        }
        catch (EndOfStreamException) { }
        return info;
    }

    public static byte[] CreateMinimal(string mapName, string mapAuthor, string description = "", string recommendedPlayers = "1", int playerCount = 0)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, leaveOpen: true);
        writer.Write(25); writer.Write(1); writer.Write(6061);
        WriteCString(writer, mapName); WriteCString(writer, mapAuthor); WriteCString(writer, description); WriteCString(writer, recommendedPlayers);
        writer.Write(new byte[48]);
        writer.Write(64); writer.Write(64); writer.Write(0u); writer.Write((byte)'L');
        writer.Write(-1); for (int i = 0; i < 4; i++) WriteCString(writer, "");
        writer.Write(0); for (int i = 0; i < 4; i++) WriteCString(writer, "");
        writer.Write(new byte[24]); WriteCString(writer, "");
        writer.Write((byte)0); writer.Write((byte[])[255, 255, 255, 255]);
        writer.Write(playerCount);
        for (int i = 0; i < playerCount; i++) { writer.Write(i); writer.Write(1); writer.Write(1); writer.Write(0); WriteCString(writer, $"Player {i + 1}"); writer.Write(new byte[16]); }
        writer.Write(0); writer.Flush();
        return stream.ToArray();
    }

    private static void SkipStrings(BinaryReader reader, int count) { for (int i = 0; i < count; i++) _ = ReadCString(reader); }

    private static string ReadCString(BinaryReader reader)
    {
        var bytes = new List<byte>(32);
        while (true)
        {
            int b = reader.BaseStream.ReadByte();
            if (b < 0) throw new EndOfStreamException("字串未正常結尾。");
            if (b == 0) break;
            if (bytes.Count >= 65536) throw new InvalidDataException("字串長度超過上限。");
            bytes.Add((byte)b);
        }
        return Encoding.UTF8.GetString(bytes.ToArray());
    }

    private static void WriteCString(BinaryWriter writer, string value) { writer.Write(Encoding.UTF8.GetBytes(value)); writer.Write((byte)0); }

    private static void SkipBytes(BinaryReader reader, int count)
    {
        Span<byte> scratch = stackalloc byte[Math.Min(count, 64)];
        for (int remaining = count; remaining > 0;)
        {
            int chunk = Math.Min(remaining, scratch.Length);
            reader.BaseStream.ReadExactly(scratch[..chunk]);
            remaining -= chunk;
        }
    }
}

public static class W3iMapInfoExtensions
{
    public static W3iMapInfo ReadMapInfo(this BinaryReader reader) => W3iMapInfo.Read(reader);
}

public sealed class MapMpqArchive : IDisposable
{
    private const uint MagicMpq1A = 0x1A51504D, MagicMpq1B = 0x1B51504D;
    private const int MaxTableEntries = 262_144, MaxDecompressedFileBytes = 32 * 1024 * 1024;
    private static readonly uint[] StormBuffer = BuildStormBuffer();

    private readonly Stream _stream;
    private readonly bool _leaveOpen;
    private readonly string? _filePath;
    private readonly long _headerOffset;
    private readonly int _sectorSize;
    private readonly HashEntry[] _hashTable;
    private readonly BlockEntry[] _blockTable;
    private readonly MapArchiveNative.ArchiveHandle? _nativeArchive;

    internal bool OpenedViaNativeFallback => _nativeArchive != null;

    private readonly record struct HashEntry(uint Name1, uint Name2, ushort Locale, ushort Platform, uint BlockIndex);
    private readonly record struct BlockEntry(uint FilePos, uint CompressedSize, uint FileSize, MpqFileFlags Flags);

    private static uint[] BuildStormBuffer()
    {
        var table = new uint[0x500];
        uint seed = 0x00100001;
        for (uint index1 = 0; index1 < 0x100; index1++)
            for (uint i = 0, index2 = index1; i < 5; i++, index2 += 0x100)
            {
                seed = (seed * 125 + 3) % 0x2AAAAB;
                uint temp1 = (seed & 0xFFFF) << 16;
                seed = (seed * 125 + 3) % 0x2AAAAB;
                table[index2] = temp1 | (seed & 0xFFFF);
            }
        return table;
    }

    internal static uint HashString(string input, uint offset)
    {
        uint seed1 = 0x7FED7FED, seed2 = 0xEEEEEEEE;
        Span<byte> utf8 = input.Length <= 256 ? stackalloc byte[input.Length * 3] : new byte[Encoding.UTF8.GetMaxByteCount(input.Length)];
        int len = Encoding.UTF8.GetBytes(input, utf8);
        for (int i = 0; i < len; i++)
        {
            byte b = utf8[i];
            if (b == (byte)'/') b = (byte)'\\';
            else if (b is >= (byte)'a' and <= (byte)'z') b = (byte)(b - 32);
            seed1 = StormBuffer[offset + b] ^ (seed1 + seed2);
            seed2 = b + seed1 + seed2 + (seed2 << 5) + 3;
        }
        return seed1;
    }

    private static uint ComputeFileKey(string fileName, uint filePos, uint fileSize, MpqFileFlags flags)
    {
        int slash = fileName.LastIndexOfAny(['\\', '/']);
        uint key = HashString(slash >= 0 ? fileName[(slash + 1)..] : fileName, 0x300);
        return (flags & MpqFileFlags.BlockOffsetAdjustedKey) != 0 ? (key + filePos) ^ fileSize : key;
    }

    private static void CryptBlock(Span<byte> bytes, uint key, bool encrypt)
    {
        if (key == 0) return;
        uint seed = 0xEEEEEEEE;
        for (int i = 0, dwords = bytes.Length / 4; i < dwords; i++)
        {
            seed += StormBuffer[0x400 + (key & 0xFF)];
            uint val = BinaryPrimitives.ReadUInt32LittleEndian(bytes.Slice(i * 4, 4));
            uint outVal = val ^ (key + seed);
            key = ((~key << 0x15) + 0x11111111) | (key >> 0x0B);
            seed = (encrypt ? val : outVal) + seed + (seed << 5) + 3;
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.Slice(i * 4, 4), outVal);
        }
    }

    private MapMpqArchive(Stream stream, bool leaveOpen, string? filePath, long headerOffset, int sectorSize, HashEntry[] hashTable, BlockEntry[] blockTable) =>
        (_stream, _leaveOpen, _filePath, _headerOffset, _sectorSize, _hashTable, _blockTable) =
        (stream, leaveOpen, filePath, headerOffset, sectorSize, hashTable, blockTable);

    private MapMpqArchive(string filePath, MapArchiveNative.ArchiveHandle nativeArchive)
        : this(Stream.Null, true, filePath, 0, 4096, [], []) => _nativeArchive = nativeArchive;

    internal static bool HasMpqHeader(string filePath)
    {
        try { using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite); return FindMpqHeader(fs) >= 0; }
        catch { return false; }
    }

    private static uint OpenNativeReadOnly(string filePath, out MapArchiveNative.ArchiveHandle handle)
    {
        uint err = MapArchiveNative.Open(filePath, 0x100u, out handle);
        if (err != 0) { handle.Dispose(); err = MapArchiveNative.Open(filePath, 0x100u | 0x80000u, out handle); }
        return err;
    }

    private static bool TryOpenNative(string filePath, out MapMpqArchive? archive)
    {
        archive = null;
        try
        {
            lock (MapArchiveNative.Gate)
            {
                if (OpenNativeReadOnly(filePath, out var handle) != 0 || handle.IsInvalid) { handle.Dispose(); return false; }
                archive = new MapMpqArchive(filePath, handle);
                return true;
            }
        }
        catch { return false; }
    }

    private static MemoryStream ReadFromNativeHandle(MapArchiveNative.ArchiveHandle handle, string fileName, uint locale)
    {
        uint err = MapArchiveNative.Read(handle, fileName, locale, null, 0, out uint size);
        if (err == 2) throw new FileNotFoundException($"MPQ 內找不到檔案：{fileName}");
        if (err != 0 && err != 122) MapArchiveNative.Check(err);
        if (size > MaxDecompressedFileBytes) throw new InvalidDataException("MPQ 內部檔案過大。");
        if (size == 0) return new MemoryStream([], writable: false);
        byte[] buf = new byte[size];
        MapArchiveNative.Check(MapArchiveNative.Read(handle, fileName, locale, buf, size, out _));
        return new MemoryStream(buf, writable: false);
    }

    public static MapMpqArchive Open(string filePath)
    {
        var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        try { return OpenCore(fs, leaveOpen: false, filePath); }
        catch (InvalidDataException)
        {
            bool hasHeader = false;
            try { hasHeader = FindMpqHeader(fs) >= 0; } catch { }
            fs.Dispose();
            if (hasHeader && TryOpenNative(filePath, out var nativeArchive) && nativeArchive != null) return nativeArchive;
            throw;
        }
        catch { fs.Dispose(); throw; }
    }

    public static MapMpqArchive Open(Stream stream, bool leaveOpen = false) => OpenCore(stream, leaveOpen, filePath: null);

    private static byte[] ReadEncryptedTable(Stream stream, long offset, long byteCount, string keyName)
    {
        if (offset < 0 || offset + byteCount > stream.Length) throw new InvalidDataException("MPQ 索引表超出檔案範圍。");
        byte[] raw = new byte[byteCount];
        stream.Position = offset;
        stream.ReadExactly(raw);
        CryptBlock(raw, HashString(keyName, 0x300), encrypt: false);
        return raw;
    }

    private static MapMpqArchive OpenCore(Stream stream, bool leaveOpen, string? filePath)
    {
        if (!stream.CanSeek || stream.Length < 32) throw new InvalidDataException("不是有效的 MPQ 壓縮檔。");
        long headerOffset = FindMpqHeader(stream);
        if (headerOffset < 0 || headerOffset + 32 > stream.Length) throw new InvalidDataException("找不到 MPQ 標頭。");

        Span<byte> h = stackalloc byte[32];
        stream.Position = headerOffset;
        stream.ReadExactly(h);
        uint headerSize = BinaryPrimitives.ReadUInt32LittleEndian(h[4..8]);
        ushort formatVersion = BinaryPrimitives.ReadUInt16LittleEndian(h[12..14]), sectorShift = BinaryPrimitives.ReadUInt16LittleEndian(h[14..16]);
        uint hashTablePos = BinaryPrimitives.ReadUInt32LittleEndian(h[16..20]), blockTablePos = BinaryPrimitives.ReadUInt32LittleEndian(h[20..24]);
        uint hashTableSize = BinaryPrimitives.ReadUInt32LittleEndian(h[24..28]), blockTableSize = BinaryPrimitives.ReadUInt32LittleEndian(h[28..32]);

        if (headerSize < 32 || sectorShift > 15 || formatVersion > 4 || hashTableSize == 0 || hashTableSize > MaxTableEntries ||
            (hashTableSize & (hashTableSize - 1)) != 0 || blockTableSize > MaxTableEntries)
            throw new InvalidDataException("MPQ 標頭參數無效。");

        byte[] rawHash = ReadEncryptedTable(stream, headerOffset + hashTablePos, (long)hashTableSize * 16, "(hash table)");
        byte[] rawBlock = ReadEncryptedTable(stream, headerOffset + blockTablePos, (long)blockTableSize * 16, "(block table)");

        var hashTable = new HashEntry[hashTableSize];
        for (int i = 0; i < hashTable.Length; i++)
        {
            var s = rawHash.AsSpan(i * 16, 16);
            hashTable[i] = new(BinaryPrimitives.ReadUInt32LittleEndian(s[0..4]), BinaryPrimitives.ReadUInt32LittleEndian(s[4..8]),
                BinaryPrimitives.ReadUInt16LittleEndian(s[8..10]), BinaryPrimitives.ReadUInt16LittleEndian(s[10..12]),
                BinaryPrimitives.ReadUInt32LittleEndian(s[12..16]));
        }
        var blockTable = new BlockEntry[blockTableSize];
        for (int i = 0; i < blockTable.Length; i++)
        {
            var s = rawBlock.AsSpan(i * 16, 16);
            blockTable[i] = new(BinaryPrimitives.ReadUInt32LittleEndian(s[0..4]), BinaryPrimitives.ReadUInt32LittleEndian(s[4..8]),
                BinaryPrimitives.ReadUInt32LittleEndian(s[8..12]), (MpqFileFlags)BinaryPrimitives.ReadUInt32LittleEndian(s[12..16]));
        }
        return new MapMpqArchive(stream, leaveOpen, filePath, headerOffset, 512 << sectorShift, hashTable, blockTable);
    }

    private static long FindMpqHeader(Stream stream)
    {
        long maxSearch = Math.Min(stream.Length - 32, 4 * 1024 * 1024);
        if (maxSearch < 0) return -1;
        const int chunkSize = 65536;
        byte[] buf = ArrayPool<byte>.Shared.Rent(chunkSize);
        Span<byte> targetMagic = stackalloc byte[4];
        try
        {
            stream.Position = 0;
            for (long baseOffset = 0; baseOffset <= maxSearch;)
            {
                int toRead = (int)Math.Min(chunkSize, stream.Length - baseOffset);
                int read = stream.ReadAtLeast(buf.AsSpan(0, toRead), toRead, false);
                if (read < 16) break;

                int limit = (int)Math.Min(read - 16, maxSearch - baseOffset);
                for (int off = 0; off <= limit; off += 0x200)
                {
                    uint magic = BinaryPrimitives.ReadUInt32LittleEndian(buf.AsSpan(off, 4));
                    if (magic == MagicMpq1A) return baseOffset + off;
                    if (magic == MagicMpq1B)
                    {
                        long target = baseOffset + off + BinaryPrimitives.ReadUInt32LittleEndian(buf.AsSpan(off + 8, 4));
                        if (target >= 0 && target + 32 <= stream.Length)
                        {
                            stream.Position = target;
                            if (stream.Read(targetMagic) == 4 && BinaryPrimitives.ReadUInt32LittleEndian(targetMagic) == MagicMpq1A) return target;
                            stream.Position = baseOffset + read;
                        }
                    }
                }
                baseOffset += read;
                if (read < toRead) break;
            }
            return -1;
        }
        finally { ArrayPool<byte>.Shared.Return(buf); }
    }

    public Stream OpenFile(string fileName)
    {
        if (_nativeArchive != null) lock (MapArchiveNative.Gate) return ReadFromNativeHandle(_nativeArchive, fileName, 0);
        uint matchedLocale = 0;
        try { return new MemoryStream(ReadFileBytes(fileName, out matchedLocale), writable: false); }
        catch (Exception ex) when ((ex is NotSupportedException or InvalidDataException) && _filePath != null)
        {
            lock (MapArchiveNative.Gate)
            {
                MapArchiveNative.Check(OpenNativeReadOnly(_filePath, out var nativeArchive));
                using (nativeArchive) return ReadFromNativeHandle(nativeArchive, fileName, matchedLocale);
            }
        }
    }

    private byte[] ReadFileBytes(string fileName, out uint matchedLocale)
    {
        matchedLocale = 0;
        uint mask = (uint)_hashTable.Length - 1, start = HashString(fileName, 0x000) & mask;
        uint name1 = HashString(fileName, 0x100), name2 = HashString(fileName, 0x200);

        int blockIndex = -1;
        for (uint i = 0; i < (uint)_hashTable.Length; i++)
        {
            ref readonly var entry = ref _hashTable[(start + i) & mask];
            if (entry.BlockIndex == 0xFFFFFFFFu) break;
            if (entry.BlockIndex == 0xFFFFFFFEu || entry.Name1 != name1 || entry.Name2 != name2 || entry.BlockIndex >= (uint)_blockTable.Length) continue;
            var candidate = _blockTable[entry.BlockIndex];
            if ((candidate.Flags & MpqFileFlags.Exists) == 0 || (candidate.Flags & MpqFileFlags.DeleteMarker) != 0) continue;
            blockIndex = (int)entry.BlockIndex;
            matchedLocale = entry.Locale;
            if (entry.Locale == 0) break;
        }
        if ((uint)blockIndex >= (uint)_blockTable.Length) throw new FileNotFoundException($"MPQ 內找不到檔案：{fileName}");

        var block = _blockTable[blockIndex];
        if ((block.Flags & MpqFileFlags.Exists) == 0 || (block.Flags & MpqFileFlags.DeleteMarker) != 0)
            throw new FileNotFoundException($"MPQ 檔案不存在：{fileName}");
        if (block.FileSize > MaxDecompressedFileBytes || block.CompressedSize > (uint)(MaxDecompressedFileBytes + 65536 * 4))
            throw new InvalidDataException("MPQ 內部檔案過大。");
        if (block.FileSize == 0) return [];

        long fileOffset = _headerOffset + block.FilePos;
        if (fileOffset < 0 || fileOffset + block.CompressedSize > _stream.Length) throw new InvalidDataException("MPQ 檔案區塊超出範圍。");

        bool encrypted = (block.Flags & MpqFileFlags.Encrypted) != 0, compressed = (block.Flags & MpqFileFlags.Compressed) != 0;
        uint fileKey = encrypted ? ComputeFileKey(fileName, block.FilePos, block.FileSize, block.Flags) : 0;

        if (!compressed || (block.Flags & MpqFileFlags.SingleUnit) != 0)
        {
            byte[] raw = new byte[block.CompressedSize];
            _stream.Position = fileOffset; _stream.ReadExactly(raw);
            if (encrypted) CryptBlock(raw, fileKey, encrypt: false);
            if (!compressed || block.CompressedSize == block.FileSize)
                return raw.Length < block.FileSize ? throw new InvalidDataException("未壓縮區塊長度不足。") : raw.Length == block.FileSize ? raw : raw[..(int)block.FileSize];
            byte[] singleOut = new byte[block.FileSize];
            DecompressSectorInto(raw, 0, raw.Length, singleOut, 0, (int)block.FileSize, block.Flags);
            return singleOut;
        }

        int sectorCount = (int)((block.FileSize + (uint)_sectorSize - 1) / (uint)_sectorSize);
        if (sectorCount is <= 0 or > 65536) throw new InvalidDataException("MPQ 區段數量無效。");
        int offsetTableBytes = (sectorCount + 1 + ((block.Flags & MpqFileFlags.SectorCrc) != 0 ? 1 : 0)) * 4;
        if (offsetTableBytes > block.CompressedSize) throw new InvalidDataException("MPQ 區段位移表損壞。");

        byte[] packed = ArrayPool<byte>.Shared.Rent((int)block.CompressedSize);
        try
        {
            _stream.Position = fileOffset; _stream.ReadExactly(packed, 0, (int)block.CompressedSize);
            if (encrypted) CryptBlock(packed.AsSpan(0, offsetTableBytes), fileKey - 1, encrypt: false);

            var offsets = new uint[sectorCount + 1];
            for (int i = 0; i <= sectorCount; i++) offsets[i] = BinaryPrimitives.ReadUInt32LittleEndian(packed.AsSpan(i * 4, 4));
            for (int s = 0; s < sectorCount; s++)
            {
                int expectedLen = Math.Min(_sectorSize, (int)block.FileSize - s * _sectorSize);
                if (offsets[s + 1] < offsets[s] || offsets[s + 1] > block.CompressedSize) throw new InvalidDataException("MPQ 區段範圍無效。");
                if ((int)(offsets[s + 1] - offsets[s]) > expectedLen + 65536) throw new InvalidDataException("MPQ 壓縮區段過大。");
            }

            byte[] output = new byte[block.FileSize];
            int sectorSize = _sectorSize, totalFileSize = (int)block.FileSize;
            var flags = block.Flags;

            void ProcessSector(int s)
            {
                int startPos = (int)offsets[s], compLen = (int)(offsets[s + 1] - offsets[s]), dstOff = s * sectorSize;
                int expectedLen = Math.Min(sectorSize, totalFileSize - dstOff);
                if (encrypted) CryptBlock(packed.AsSpan(startPos, compLen), fileKey + (uint)s, encrypt: false);
                if (compLen == expectedLen) Buffer.BlockCopy(packed, startPos, output, dstOff, expectedLen);
                else DecompressSectorInto(packed, startPos, compLen, output, dstOff, expectedLen, flags);
            }

            if (sectorCount >= 16)
            {
                Exception? firstError = null;
                Parallel.For(0, sectorCount, (s, state) =>
                {
                    try { ProcessSector(s); }
                    catch (Exception ex) { Interlocked.CompareExchange(ref firstError, ex, null); state.Stop(); }
                });
                if (firstError != null) ExceptionDispatchInfo.Capture(firstError).Throw();
            }
            else for (int s = 0; s < sectorCount; s++) ProcessSector(s);
            return output;
        }
        finally { ArrayPool<byte>.Shared.Return(packed); }
    }

    private static void DecompressSectorInto(byte[] src, int srcOffset, int srcLen, byte[] dst, int dstOffset, int expectedLength, MpqFileFlags flags)
    {
        if ((flags & MpqFileFlags.CompressedMulti) == 0) throw new NotSupportedException("需要進階 MPQ 解壓縮支援。");
        if (srcLen < 2) throw new InvalidDataException("MPQ 壓縮區段損壞。");
        byte mask = src[srcOffset];
        if (mask == 0)
        {
            if (srcLen - 1 != expectedLength) throw new InvalidDataException("MPQ 區段長度不符。");
            Buffer.BlockCopy(src, srcOffset + 1, dst, dstOffset, expectedLength);
            return;
        }
        if (mask != 0x02) throw new NotSupportedException($"不支援的壓縮遮罩：0x{mask:X2}");
        using var input = new MemoryStream(src, srcOffset + 1, srcLen - 1, writable: false);
        using var zlib = new ZLibStream(input, CompressionMode.Decompress);
        if (zlib.ReadAtLeast(dst.AsSpan(dstOffset, expectedLength), expectedLength, false) != expectedLength)
            throw new InvalidDataException("MPQ zlib 區段長度不符。");
    }

    public static void Create(Stream output, IReadOnlyList<MpqFileSpec> files, int hashTableSize = 0, bool leaveOpen = true)
    {
        if (hashTableSize == 0) { hashTableSize = 32; while (hashTableSize <= files.Count && hashTableSize < MaxTableEntries) hashTableSize <<= 1; }
        if (hashTableSize < 4 || hashTableSize > MaxTableEntries || (hashTableSize & (hashTableSize - 1)) != 0 || files.Count >= hashTableSize)
            throw new ArgumentOutOfRangeException(nameof(hashTableSize));

        const ushort sectorShift = 3;
        const int sectorSize = 512 << sectorShift;
        using var body = new MemoryStream();
        var blockEntries = new List<BlockEntry>(files.Count);
        var hashEntries = new HashEntry[hashTableSize];
        Array.Fill(hashEntries, new HashEntry(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFF, 0xFFFF, 0xFFFFFFFFu));

        uint mask = (uint)hashTableSize - 1;
        for (int f = 0; f < files.Count; f++)
        {
            var spec = files[f];
            uint filePos = (uint)(32 + body.Position), fileSize = (uint)spec.Data.Length, compressedSize = 0;
            byte[] plain = spec.Data;
            var flags = spec.TargetFlags | MpqFileFlags.Exists;
            bool encrypted = (flags & MpqFileFlags.Encrypted) != 0;
            uint fileKey = encrypted ? ComputeFileKey(spec.Name, filePos, fileSize, flags) : 0;

            if (fileSize > 0 && (flags & MpqFileFlags.CompressedMulti) != 0 && (flags & MpqFileFlags.SingleUnit) == 0)
            {
                int sectorCount = (int)((fileSize + sectorSize - 1) / sectorSize);
                var compressedSectors = new byte[sectorCount][];
                uint offsetCursor = (uint)((sectorCount + 1) * 4);
                byte[] offsetBytes = new byte[offsetCursor];
                for (int s = 0; s < sectorCount; s++)
                {
                    BinaryPrimitives.WriteUInt32LittleEndian(offsetBytes.AsSpan(s * 4, 4), offsetCursor);
                    int srcOffset = s * sectorSize, srcLen = Math.Min(sectorSize, (int)fileSize - srcOffset);
                    byte[] comp = CompressZlibSector(plain.AsSpan(srcOffset, srcLen));
                    if (comp.Length >= srcLen) comp = plain.AsSpan(srcOffset, srcLen).ToArray();
                    if (encrypted) CryptBlock(comp, fileKey + (uint)s, encrypt: true);
                    compressedSectors[s] = comp;
                    offsetCursor += (uint)comp.Length;
                }
                BinaryPrimitives.WriteUInt32LittleEndian(offsetBytes.AsSpan(sectorCount * 4, 4), offsetCursor);
                if (encrypted) CryptBlock(offsetBytes, fileKey - 1, encrypt: true);
                body.Write(offsetBytes);
                foreach (var sector in compressedSectors) body.Write(sector);
                compressedSize = offsetCursor;
            }
            else if (fileSize > 0)
            {
                byte[] chunk = (flags & MpqFileFlags.CompressedMulti) != 0 && CompressZlibSector(plain) is { } c && c.Length < plain.Length ? c : (byte[])plain.Clone();
                if (encrypted) CryptBlock(chunk, fileKey, encrypt: true);
                body.Write(chunk);
                compressedSize = (uint)chunk.Length;
            }

            blockEntries.Add(new(filePos, compressedSize, fileSize, flags));
            uint start = HashString(spec.Name, 0x000) & mask, name1 = HashString(spec.Name, 0x100), name2 = HashString(spec.Name, 0x200);
            for (uint i = 0; i < (uint)hashTableSize; i++)
                if (hashEntries[(start + i) & mask].BlockIndex == 0xFFFFFFFFu) { hashEntries[(start + i) & mask] = new(name1, name2, 0, 0, (uint)f); break; }
        }

        byte[] rawHash = new byte[hashTableSize * 16];
        for (int i = 0; i < hashTableSize; i++)
        {
            var s = rawHash.AsSpan(i * 16, 16);
            BinaryPrimitives.WriteUInt32LittleEndian(s[0..4], hashEntries[i].Name1);
            BinaryPrimitives.WriteUInt32LittleEndian(s[4..8], hashEntries[i].Name2);
            BinaryPrimitives.WriteUInt16LittleEndian(s[8..10], hashEntries[i].Locale);
            BinaryPrimitives.WriteUInt16LittleEndian(s[10..12], hashEntries[i].Platform);
            BinaryPrimitives.WriteUInt32LittleEndian(s[12..16], hashEntries[i].BlockIndex);
        }
        CryptBlock(rawHash, HashString("(hash table)", 0x300), encrypt: true);

        byte[] rawBlock = new byte[blockEntries.Count * 16];
        for (int i = 0; i < blockEntries.Count; i++)
        {
            var s = rawBlock.AsSpan(i * 16, 16);
            BinaryPrimitives.WriteUInt32LittleEndian(s[0..4], blockEntries[i].FilePos);
            BinaryPrimitives.WriteUInt32LittleEndian(s[4..8], blockEntries[i].CompressedSize);
            BinaryPrimitives.WriteUInt32LittleEndian(s[8..12], blockEntries[i].FileSize);
            BinaryPrimitives.WriteUInt32LittleEndian(s[12..16], (uint)blockEntries[i].Flags);
        }
        CryptBlock(rawBlock, HashString("(block table)", 0x300), encrypt: true);

        uint hashPos = (uint)(32 + body.Length), blockPos = (uint)(hashPos + rawHash.Length);
        Span<byte> header = stackalloc byte[32];
        BinaryPrimitives.WriteUInt32LittleEndian(header[0..4], MagicMpq1A);
        BinaryPrimitives.WriteUInt32LittleEndian(header[4..8], 32u);
        BinaryPrimitives.WriteUInt32LittleEndian(header[8..12], (uint)(blockPos + rawBlock.Length));
        BinaryPrimitives.WriteUInt16LittleEndian(header[14..16], sectorShift);
        BinaryPrimitives.WriteUInt32LittleEndian(header[16..20], hashPos);
        BinaryPrimitives.WriteUInt32LittleEndian(header[20..24], blockPos);
        BinaryPrimitives.WriteUInt32LittleEndian(header[24..28], (uint)hashTableSize);
        BinaryPrimitives.WriteUInt32LittleEndian(header[28..32], (uint)blockEntries.Count);

        output.Write(header);
        body.Position = 0; body.CopyTo(output);
        output.Write(rawHash); output.Write(rawBlock);
        output.Flush();
        if (!leaveOpen) output.Dispose();
    }

    private static byte[] CompressZlibSector(ReadOnlySpan<byte> plain)
    {
        using var ms = new MemoryStream();
        ms.WriteByte(0x02);
        using (var zlib = new ZLibStream(ms, CompressionLevel.Optimal, leaveOpen: true)) zlib.Write(plain);
        return ms.ToArray();
    }

    public void Dispose()
    {
        if (_nativeArchive != null) lock (MapArchiveNative.Gate) _nativeArchive.Dispose();
        if (!_leaveOpen) _stream.Dispose();
    }
}
