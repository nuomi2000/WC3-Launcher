using System.Buffers;
using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace war3launcherWPF.Services;

public static class MapImageTools
{
    public const int MaxPixels = 16_777_216;

    public static void ValidateDimensions(int width, int height)
    {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192 || (long)width * height > MaxPixels)
            throw new InvalidDataException("圖片尺寸超過上限（8192 邊長 / 1600 萬像素）。");
    }

    public static BitmapSource Decode(byte[] data, string extension, int mip = 0)
    {
        if (data.Length > MapArchiveEditor.MaxPreviewBytes) throw new InvalidDataException("圖片檔案過大。");
        using var stream = new MemoryStream(data, false);
        BitmapSource result;
        if (extension.Equals(".blp", StringComparison.OrdinalIgnoreCase))
        {
            byte[] pixels = BlpCodec.DecodeMip(data, mip, out int width, out int height);
            ValidateDimensions(width, height);
            result = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, width * 4);
        }
        else if (extension.Equals(".tga", StringComparison.OrdinalIgnoreCase))
            result = DecodeTga(stream);
        else
        {
            BitmapFrame OpenFrame(BitmapCreateOptions opt, BitmapCacheOption cache)
            {
                stream.Position = 0;
                var dec = BitmapDecoder.Create(stream, opt, cache);
                if (dec.Frames.Count == 0) throw new InvalidDataException("圖片不包含任何畫面。");
                ValidateDimensions(dec.Frames[0].PixelWidth, dec.Frames[0].PixelHeight);
                return dec.Frames[0];
            }
            try
            {
                _ = OpenFrame(BitmapCreateOptions.DelayCreation, BitmapCacheOption.None);
                result = OpenFrame(BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            }
            catch (Exception ex) when (ex is not InvalidDataException && ex is FileFormatException or NotSupportedException or ArgumentException or OverflowException or ExternalException)
            {
                throw new InvalidDataException("無法解碼圖片格式：" + ex.Message, ex);
            }
        }
        result.Freeze();
        return result;
    }

    public static byte[] Encode(BitmapSource image, string extension, int jpegQuality = 90, bool mipmaps = true)
    {
        ValidateDimensions(image.PixelWidth, image.PixelHeight);
        if (jpegQuality is < 1 or > 100) throw new ArgumentOutOfRangeException(nameof(jpegQuality));
        using var stream = new MemoryStream();
        string format = extension.ToLowerInvariant();
        if (format is ".blp" or ".tga")
        {
            var converted = new FormatConvertedBitmap(image, PixelFormats.Bgra32, null, 0);
            byte[] pixels = new byte[checked(converted.PixelWidth * converted.PixelHeight * 4)];
            converted.CopyPixels(pixels, converted.PixelWidth * 4, 0);
            if (format == ".blp") BlpCodec.EncodeBlp1Jpeg(stream, image.PixelWidth, image.PixelHeight, pixels, jpegQuality, mipmaps);
            else
            {
                Span<byte> hdr = stackalloc byte[18];
                hdr[2] = 2;
                BinaryPrimitives.WriteUInt16LittleEndian(hdr[12..14], (ushort)image.PixelWidth);
                BinaryPrimitives.WriteUInt16LittleEndian(hdr[14..16], (ushort)image.PixelHeight);
                hdr[16] = 32; hdr[17] = 0x28;
                stream.Write(hdr);
                stream.Write(pixels);
            }
        }
        else
        {
            BitmapEncoder encoder = format switch
            {
                ".png" => new PngBitmapEncoder(),
                ".bmp" => new BmpBitmapEncoder(),
                ".jpg" or ".jpeg" => new JpegBitmapEncoder { QualityLevel = jpegQuality },
                ".tif" or ".tiff" => new TiffBitmapEncoder { Compression = TiffCompressOption.Zip },
                _ => throw new InvalidDataException("不支援的輸出格式。")
            };
            encoder.Frames.Add(BitmapFrame.Create(image, null, null, null));
            encoder.Save(stream);
        }
        return stream.ToArray();
    }

    private static BitmapSource DecodeTga(Stream stream)
    {
        if (stream.CanSeek && stream.Length - stream.Position < 18) throw new InvalidDataException("TGA 資料不完整。");
        try
        {
            using var reader = new BinaryReader(stream, Encoding.UTF8, true);
            byte id = reader.ReadByte(), mapType = reader.ReadByte(), type = reader.ReadByte();
            ushort paletteStart = reader.ReadUInt16(), paletteSize = reader.ReadUInt16();
            byte paletteDepth = reader.ReadByte();
            reader.ReadUInt32(); // xOrigin, yOrigin
            int width = reader.ReadUInt16(), height = reader.ReadUInt16();
            byte depth = reader.ReadByte(), descriptor = reader.ReadByte();
            ValidateDimensions(width, height);
            if (type is not (1 or 2 or 3 or 9 or 10 or 11) || mapType > 1 || depth is not (8 or 15 or 16 or 24 or 32))
                throw new InvalidDataException("不支援的 TGA 格式。");
            if (stream.Position + id > stream.Length) throw new InvalidDataException("TGA 資料不完整。");
            stream.Position += id;

            uint ReadColor(int bits, bool grayscale = false)
            {
                if (grayscale) { uint g = reader.ReadByte(), a = bits == 16 ? reader.ReadByte() : 255u; return g | (g << 8) | (g << 16) | (a << 24); }
                if (bits is 15 or 16)
                {
                    ushort v = reader.ReadUInt16();
                    uint b = (uint)((v & 31) * 255 / 31), g = (uint)(((v >> 5) & 31) * 255 / 31), r = (uint)(((v >> 10) & 31) * 255 / 31);
                    uint a = bits == 15 || (v & 0x8000) != 0 || (descriptor & 15) == 0 ? 255u : 0u;
                    return b | (g << 8) | (r << 16) | (a << 24);
                }
                if (bits is not (24 or 32)) throw new InvalidDataException("TGA 色盤格式不支援。");
                uint b0 = reader.ReadByte(), g0 = reader.ReadByte(), r0 = reader.ReadByte(), a0 = bits == 32 ? reader.ReadByte() : 255u;
                return b0 | (g0 << 8) | (r0 << 16) | (a0 << 24);
            }

            bool indexed = type is 1 or 9, gray = type is 3 or 11, compressed = type >= 9;
            if (indexed && mapType != 1) throw new InvalidDataException("TGA 缺少色盤。");
            if (((indexed || gray) && depth is not (8 or 16)) || (!indexed && !gray && depth is not (15 or 16 or 24 or 32)))
                throw new InvalidDataException("TGA 像素位元數與圖片類型不符。");
            uint[] palette = indexed ? new uint[paletteSize] : [];
            if (mapType == 1)
            {
                if (indexed) for (int i = 0; i < palette.Length; i++) palette[i] = ReadColor(paletteDepth);
                else
                {
                    long palBytes = (long)paletteSize * ((paletteDepth + 7) / 8);
                    if (paletteDepth is not (15 or 16 or 24 or 32) || stream.Position + palBytes > stream.Length)
                        throw new InvalidDataException("TGA 色盤格式不支援。");
                    stream.Position += palBytes;
                }
            }

            byte[] pixels = new byte[checked(width * height * 4)];
            // Fast bulk path for standard uncompressed 24bpp/32bpp true-color TGA without horizontal flip.
            if (!compressed && !indexed && !gray && depth is 24 or 32 && (descriptor & 0x10) == 0)
            {
                bool topDown = (descriptor & 0x20) != 0;
                int dstStride = width * 4;
                if (depth == 32)
                {
                    if (topDown) stream.ReadExactly(pixels, 0, pixels.Length);
                    else for (int y = height - 1; y >= 0; y--) stream.ReadExactly(pixels, y * dstStride, dstStride);
                }
                else
                {
                    int rawBytes = checked(width * height * 3), srcStride = width * 3;
                    byte[] raw = ArrayPool<byte>.Shared.Rent(rawBytes);
                    try
                    {
                        stream.ReadExactly(raw, 0, rawBytes);
                        for (int y = 0; y < height; y++)
                        {
                            int s = y * srcStride, d = (topDown ? y : height - 1 - y) * dstStride, sEnd = s + srcStride;
                            while (s + 12 <= sEnd)
                            {
                                pixels[d] = raw[s]; pixels[d + 1] = raw[s + 1]; pixels[d + 2] = raw[s + 2]; pixels[d + 3] = 255;
                                pixels[d + 4] = raw[s + 3]; pixels[d + 5] = raw[s + 4]; pixels[d + 6] = raw[s + 5]; pixels[d + 7] = 255;
                                pixels[d + 8] = raw[s + 6]; pixels[d + 9] = raw[s + 7]; pixels[d + 10] = raw[s + 8]; pixels[d + 11] = 255;
                                pixels[d + 12] = raw[s + 9]; pixels[d + 13] = raw[s + 10]; pixels[d + 14] = raw[s + 11]; pixels[d + 15] = 255;
                                s += 12; d += 16;
                            }
                            while (s < sEnd)
                            {
                                pixels[d] = raw[s]; pixels[d + 1] = raw[s + 1]; pixels[d + 2] = raw[s + 2]; pixels[d + 3] = 255;
                                s += 3; d += 4;
                            }
                        }
                    }
                    finally { ArrayPool<byte>.Shared.Return(raw); }
                }
                var fastBmp = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, dstStride);
                fastBmp.Freeze();
                return fastBmp;
            }

            uint ReadPixel()
            {
                if (!indexed) return ReadColor(depth, gray);
                int index = (depth == 8 ? reader.ReadByte() : reader.ReadUInt16()) - paletteStart;
                if ((uint)index >= (uint)palette.Length) throw new InvalidDataException("TGA 色盤索引超出範圍。");
                return palette[index];
            }

            for (int pixel = 0; pixel < width * height;)
            {
                int packet = compressed ? reader.ReadByte() : 0, count = compressed ? (packet & 127) + 1 : 1;
                if (pixel + count > width * height) throw new InvalidDataException("TGA RLE 長度無效。");
                bool rle = compressed && (packet & 128) != 0;
                uint rleColor = rle ? ReadPixel() : 0;
                for (int i = 0; i < count; i++, pixel++)
                {
                    int x = pixel % width, y = pixel / width;
                    if ((descriptor & 0x20) == 0) y = height - y - 1;
                    if ((descriptor & 0x10) != 0) x = width - x - 1;
                    BinaryPrimitives.WriteUInt32LittleEndian(pixels.AsSpan((y * width + x) * 4, 4), rle ? rleColor : ReadPixel());
                }
            }
            return BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, width * 4);
        }
        catch (EndOfStreamException ex) { throw new InvalidDataException("TGA 資料不完整。", ex); }
    }
}

internal static class BlpCodec
{
    private static readonly byte[] ZigZag =
    [
         0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
        12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
        58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
    ];

    private static readonly byte[] BaseQuantTable =
    [
        16, 11, 10, 16,  24,  40,  51,  61, 12, 12, 14, 19,  26,  58,  60,  55,
        14, 13, 16, 24,  40,  57,  69,  56, 14, 17, 22, 29,  51,  87,  80,  62,
        18, 22, 37, 56,  68, 109, 103,  77, 24, 35, 55, 64,  81, 104, 113,  92,
        49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103,  99
    ];

    private static readonly byte[] StdDcBits = [0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0];
    private static readonly byte[] StdDcVals = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11];
    private static readonly byte[] StdAcBits = [0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d];
    private static readonly byte[] StdAcVals =
    [
        0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
        0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
        0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
        0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
        0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
        0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
        0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
        0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
        0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
        0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa
    ];

    private static readonly (ushort Code, byte Len)[] DcHuff = BuildEncHuff(StdDcBits, StdDcVals);
    private static readonly (ushort Code, byte Len)[] AcHuff = BuildEncHuff(StdAcBits, StdAcVals);
    private static readonly float[] AanScale = [1.0f, 1.387039845f, 1.306562965f, 1.175875602f, 1.0f, 0.785694958f, 0.541196100f, 0.275899379f];

    private static uint U32(byte[] b, int o) => BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(o, 4));
    private static int Be16(byte[] b, int o) => (b[o] << 8) | b[o + 1];

    public static byte[] DecodeMip(byte[] bytes, int mip, out int width, out int height)
    {
        if (bytes.Length < 4) throw new InvalidDataException("BLP 標頭不完整。");
        string magic = Encoding.ASCII.GetString(bytes, 0, 4);
        if (magic is not ("BLP1" or "BLP2")) throw new InvalidDataException("只支援 BLP1 / BLP2。");
        bool isBlp1 = magic == "BLP1";
        int headerSize = isBlp1 ? 156 : 148, start = isBlp1 ? 28 : 20;
        if (bytes.Length < headerSize) throw new InvalidDataException("BLP 標頭不完整。");

        uint type = U32(bytes, 4);
        if (type > 1) throw new InvalidDataException("不支援的 BLP 類型。");
        int baseWidth = (int)U32(bytes, 12), baseHeight = (int)U32(bytes, 16);
        MapImageTools.ValidateDimensions(baseWidth, baseHeight);

        bool hasMips = (isBlp1 ? U32(bytes, 24) : bytes[11]) != 0;
        int slots = hasMips ? 16 : 1;
        for (int i = 0; i < slots; i++)
            if ((ulong)U32(bytes, start + i * 4) + U32(bytes, start + 64 + i * 4) > (ulong)bytes.Length)
                throw new InvalidDataException("BLP mip 資料超出檔案範圍。");
        if (type == 0 && (bytes.Length < headerSize + 4 || (ulong)U32(bytes, headerSize) + (uint)headerSize + 4UL > (ulong)bytes.Length))
            throw new InvalidDataException("BLP JPEG 標頭損壞。");

        int maxMips = 1;
        for (int d = Math.Max(baseWidth, baseHeight); d > 1; d >>= 1) maxMips++;
        int limitMips = hasMips ? Math.Min(16, maxMips) : 1, mipCount = 0;
        while (mipCount < limitMips && U32(bytes, start + mipCount * 4) != 0 && U32(bytes, start + 64 + mipCount * 4) != 0)
            mipCount++;
        if (mipCount == 0) throw new InvalidDataException("BLP 不含有效的 Mip 資料。");
        if ((uint)mip >= (uint)mipCount) throw new InvalidDataException("Mip 層級不存在。");

        width = Math.Max(1, baseWidth >> mip);
        height = Math.Max(1, baseHeight >> mip);
        int mipOffset = (int)U32(bytes, start + mip * 4), mipSize = (int)U32(bytes, start + 64 + mip * 4);
        ReadOnlySpan<byte> mipData = bytes.AsSpan(mipOffset, mipSize);
        uint alphaBits = isBlp1 ? U32(bytes, 8) : bytes[9];

        if (type == 0)
        {
            if (alphaBits is not (0 or 1 or 4 or 8)) throw new InvalidDataException($"不支援的 BLP Alpha 位元數：{alphaBits}");
            int jpegHeaderSize = (int)U32(bytes, headerSize);
            if (jpegHeaderSize < 0 || (long)(uint)jpegHeaderSize + mipSize > MapArchiveEditor.MaxPreviewBytes)
                throw new InvalidDataException("BLP JPEG 標頭長度無效。");
            byte[] fullJpeg = new byte[jpegHeaderSize + mipSize];
            Buffer.BlockCopy(bytes, headerSize + 4, fullJpeg, 0, jpegHeaderSize);
            Buffer.BlockCopy(bytes, mipOffset, fullJpeg, jpegHeaderSize, mipSize);
            return DecodeBlpJpeg(fullJpeg, width, height, hasAlpha: alphaBits == 8);
        }

        byte compression = isBlp1 ? (byte)1 : bytes[8], alphaType = isBlp1 ? (byte)0 : bytes[10];
        return compression switch
        {
            1 => bytes.Length < headerSize + 1024 ? throw new InvalidDataException("BLP 色盤不完整。")
                 : DecodePaletted(bytes.AsSpan(headerSize, 1024), mipData, width, height, (int)alphaBits),
            2 => DecodeDxt(mipData, width, height, alphaBits, alphaType),
            3 => mipData.Length < checked(width * height * 4) ? throw new InvalidDataException("BLP BGRA 像素資料不足。")
                 : mipData[..checked(width * height * 4)].ToArray(),
            _ => throw new InvalidDataException($"不支援的 BLP 壓縮格式：{compression}")
        };
    }

    private static byte[] DecodePaletted(ReadOnlySpan<byte> palette, ReadOnlySpan<byte> data, int width, int height, int alphaBits)
    {
        int pixelCount = checked(width * height);
        int alphaBytes = alphaBits switch { 0 => 0, 1 => (pixelCount + 7) / 8, 4 => (pixelCount + 1) / 2, 8 => pixelCount, _ => throw new InvalidDataException($"不支援的 BLP Alpha 位元數：{alphaBits}") };
        if (data.Length < pixelCount + alphaBytes) throw new InvalidDataException("BLP 色盤像素資料不足。");

        byte[] output = new byte[pixelCount * 4];
        ReadOnlySpan<byte> alphaSpan = data.Slice(pixelCount, alphaBytes);
        for (int i = 0; i < pixelCount; i++)
        {
            int pal = data[i] * 4, dst = i * 4;
            output[dst] = palette[pal]; output[dst + 1] = palette[pal + 1]; output[dst + 2] = palette[pal + 2];
            output[dst + 3] = alphaBits switch
            {
                8 => alphaSpan[i],
                4 => (byte)(((alphaSpan[i >> 1] >> ((i & 1) * 4)) & 0x0F) * 17),
                1 => (byte)(((alphaSpan[i >> 3] >> (i & 7)) & 1) * 255),
                _ => (byte)255
            };
        }
        return output;
    }

    private static (byte B, byte G, byte R, byte A) Unpack565(ushort v) =>
        ((byte)((v & 31) * 255 / 31), (byte)(((v >> 5) & 63) * 255 / 63), (byte)(((v >> 11) & 31) * 255 / 31), 255);

    private static (byte B, byte G, byte R, byte A) LerpColor((byte B, byte G, byte R, byte A) a, (byte B, byte G, byte R, byte A) b, int wa, int wb, int div) =>
        ((byte)((wa * a.B + wb * b.B) / div), (byte)((wa * a.G + wb * b.G) / div), (byte)((wa * a.R + wb * b.R) / div), 255);

    private static byte[] DecodeDxt(ReadOnlySpan<byte> data, int width, int height, uint alphaBits, byte alphaType)
    {
        int blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
        bool isDxt5 = alphaType == 7, isDxt3 = !isDxt5 && (alphaType == 1 || alphaBits > 1);
        int blockSize = isDxt3 || isDxt5 ? 16 : 8;
        if (data.Length < blocksX * blocksY * blockSize) throw new InvalidDataException("BLP DXT 資料不足。");

        byte[] output = new byte[checked(width * height * 4)];
        Span<(byte B, byte G, byte R, byte A)> colors = stackalloc (byte, byte, byte, byte)[4];
        Span<byte> alphas = stackalloc byte[8];

        for (int by = 0, src = 0; by < blocksY; by++)
            for (int bx = 0; bx < blocksX; bx++, src += blockSize)
            {
                int colorOff = isDxt3 || isDxt5 ? src + 8 : src;
                ushort c0 = BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(colorOff, 2));
                ushort c1 = BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(colorOff + 2, 2));
                uint code = BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(colorOff + 4, 4));
                colors[0] = Unpack565(c0); colors[1] = Unpack565(c1);
                if (c0 > c1 || isDxt3 || isDxt5) { colors[2] = LerpColor(colors[0], colors[1], 2, 1, 3); colors[3] = LerpColor(colors[0], colors[1], 1, 2, 3); }
                else { colors[2] = LerpColor(colors[0], colors[1], 1, 1, 2); colors[3] = (0, 0, 0, alphaBits > 0 ? (byte)0 : (byte)255); }

                ulong alphaBits5 = 0;
                if (isDxt5)
                {
                    alphas[0] = data[src]; alphas[1] = data[src + 1];
                    if (alphas[0] > alphas[1])
                        for (int i = 1; i <= 6; i++) alphas[i + 1] = (byte)(((7 - i) * alphas[0] + i * alphas[1]) / 7);
                    else
                    {
                        for (int i = 1; i <= 4; i++) alphas[i + 1] = (byte)(((5 - i) * alphas[0] + i * alphas[1]) / 5);
                        alphas[6] = 0; alphas[7] = 255;
                    }
                    for (int i = 0; i < 6; i++) alphaBits5 |= (ulong)data[src + 2 + i] << (8 * i);
                }

                for (int py = 0; py < 4; py++)
                {
                    int y = by * 4 + py;
                    if (y >= height) continue;
                    for (int px = 0; px < 4; px++)
                    {
                        int x = bx * 4 + px;
                        if (x >= width) continue;
                        int idx = py * 4 + px, dst = (y * width + x) * 4;
                        var c = colors[(int)((code >> (idx * 2)) & 3)];
                        output[dst] = c.B; output[dst + 1] = c.G; output[dst + 2] = c.R;
                        output[dst + 3] = isDxt3 ? (byte)(((data[src + (idx >> 1)] >> ((idx & 1) * 4)) & 0x0F) * 17)
                            : isDxt5 ? alphas[(int)((alphaBits5 >> (idx * 3)) & 7)] : c.A;
                    }
                }
            }
        return output;
    }

    public static void EncodeBlp1Jpeg(Stream output, int width, int height, byte[] bgraPixels, int quality, bool generateMipmaps)
    {
        int[] quant = BuildQuantTable(quality);
        byte[] sharedHeader = BuildSharedJpegHeader(quant);
        var mips = new List<byte[]>();
        int curW = width, curH = height;
        byte[] curPixels = bgraPixels;
        while (true)
        {
            mips.Add(EncodeJpegMipBody(curW, curH, curPixels, quant));
            if (!generateMipmaps || (curW == 1 && curH == 1) || mips.Count >= 16) break;
            curPixels = DownsampleBox2x2(curPixels, curW, curH, out curW, out curH);
        }

        using var writer = new BinaryWriter(output, Encoding.ASCII, leaveOpen: true);
        writer.Write("BLP1"u8); writer.Write(0u); writer.Write(8u); writer.Write(width); writer.Write(height); writer.Write(5u); writer.Write(generateMipmaps ? 1u : 0u);
        uint currentOffset = (uint)(156 + 4 + sharedHeader.Length);
        Span<uint> offsets = stackalloc uint[16], sizes = stackalloc uint[16];
        for (int i = 0; i < mips.Count; i++) { offsets[i] = currentOffset; sizes[i] = (uint)mips[i].Length; currentOffset += sizes[i]; }
        for (int i = 0; i < 16; i++) writer.Write(offsets[i]);
        for (int i = 0; i < 16; i++) writer.Write(sizes[i]);
        writer.Write((uint)sharedHeader.Length);
        writer.Write(sharedHeader);
        foreach (var mip in mips) writer.Write(mip);
        writer.Flush();
    }

    private static byte[] DownsampleBox2x2(byte[] src, int w, int h, out int nextW, out int nextH)
    {
        nextW = Math.Max(1, w >> 1); nextH = Math.Max(1, h >> 1);
        byte[] dst = new byte[nextW * nextH * 4];
        for (int y = 0; y < nextH; y++)
        {
            int sy0 = Math.Min(h - 1, y * 2), sy1 = Math.Min(h - 1, y * 2 + 1);
            for (int x = 0; x < nextW; x++)
            {
                int sx0 = Math.Min(w - 1, x * 2), sx1 = Math.Min(w - 1, x * 2 + 1);
                int p00 = (sy0 * w + sx0) * 4, p10 = (sy0 * w + sx1) * 4, p01 = (sy1 * w + sx0) * 4, p11 = (sy1 * w + sx1) * 4, d = (y * nextW + x) * 4;
                for (int c = 0; c < 4; c++) dst[d + c] = (byte)((src[p00 + c] + src[p10 + c] + src[p01 + c] + src[p11 + c] + 2) >> 2);
            }
        }
        return dst;
    }

    private static int[] BuildQuantTable(int quality)
    {
        int scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
        var q = new int[64];
        for (int i = 0; i < 64; i++) q[i] = Math.Clamp((BaseQuantTable[i] * scale + 50) / 100, 1, 255);
        return q;
    }

    private static byte[] BuildSharedJpegHeader(int[] quant)
    {
        using var ms = new MemoryStream();
        ms.Write([0xFF, 0xD8, 0xFF, 0xDB, 0x00, 67, 0x00]);
        for (int i = 0; i < 64; i++) ms.WriteByte((byte)quant[ZigZag[i]]);
        WriteDhtSegment(ms, 0x00, StdDcBits, StdDcVals);
        WriteDhtSegment(ms, 0x10, StdAcBits, StdAcVals);
        return ms.ToArray();
    }

    private static void WriteDhtSegment(Stream s, byte tableClassAndId, byte[] bits, byte[] vals)
    {
        int len = 19 + vals.Length;
        s.Write([0xFF, 0xC4, (byte)(len >> 8), (byte)len, tableClassAndId]);
        s.Write(bits, 0, 16);
        s.Write(vals, 0, vals.Length);
    }

    private static (ushort Code, byte Len)[] BuildEncHuff(byte[] bits, byte[] vals)
    {
        var table = new (ushort Code, byte Len)[256];
        ushort code = 0;
        for (int len = 1, k = 0; len <= 16; len++, code <<= 1)
            for (int i = 0; i < bits[len - 1]; i++) table[vals[k++]] = (code++, (byte)len);
        return table;
    }

    private static byte[] EncodeJpegMipBody(int width, int height, byte[] bgraPixels, int[] quant)
    {
        int mcuW = (width + 7) >> 3, mcuH = (height + 7) >> 3, totalBlocks = mcuW * mcuH * 4;
        float[] invQ = new float[64];
        for (int i = 0; i < 64; i++) invQ[i] = 1.0f / (8.0f * AanScale[i >> 3] * AanScale[i & 7] * quant[i]);

        short[] qBlocks = ArrayPool<short>.Shared.Rent(totalBlocks * 64);
        try
        {
            void TransformRow(int my)
            {
                Span<float> blk = stackalloc float[64];
                int by = my * 8;
                for (int mx = 0; mx < mcuW; mx++)
                {
                    int bx = mx * 8, mcuBase = (my * mcuW + mx) * 4;
                    for (int c = 0; c < 4; c++)
                    {
                        for (int py = 0; py < 8; py++)
                        {
                            int rowOff = Math.Min(height - 1, by + py) * width * 4 + c, bRow = py * 8;
                            for (int px = 0; px < 8; px++)
                                blk[bRow + px] = bgraPixels[rowOff + Math.Min(width - 1, bx + px) * 4] - 128.0f;
                        }
                        AanFdct8x8(blk, invQ, qBlocks.AsSpan((mcuBase + c) * 64, 64));
                    }
                }
            }

            if (mcuH >= 8) Parallel.For(0, mcuH, TransformRow);
            else for (int my = 0; my < mcuH; my++) TransformRow(my);

            byte[] outBuf = new byte[Math.Max(4096, width * height * 2 + 128)];
            int outPos = 0;
            void EnsureCap(int extra) { if (outPos + extra > outBuf.Length) Array.Resize(ref outBuf, Math.Max(outBuf.Length * 2, outPos + extra + 4096)); }

            ReadOnlySpan<byte> sofSos = [0xFF, 0xC0, 0x00, 20, 8, (byte)(height >> 8), (byte)height, (byte)(width >> 8), (byte)width, 4,
                0, 0x11, 0, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0,
                0xFF, 0xDA, 0x00, 14, 4, 0, 0, 1, 0, 2, 0, 3, 0, 0x00, 63, 0x00];
            sofSos.CopyTo(outBuf);
            outPos = sofSos.Length;

            uint bitBuf = 0;
            int bitCount = 0;
            [MethodImpl(MethodImplOptions.AggressiveInlining)]
            void WriteBits(uint val, int nbits)
            {
                bitBuf = (bitBuf << nbits) | (val & ((1u << nbits) - 1u));
                bitCount += nbits;
                while (bitCount >= 8)
                {
                    byte b = (byte)(bitBuf >> (bitCount -= 8));
                    outBuf[outPos++] = b;
                    if (b == 0xFF) outBuf[outPos++] = 0x00;
                }
            }

            Span<int> prevDc = stackalloc int[4];
            var dcHuff = DcHuff; var acHuff = AcHuff; var zzMap = ZigZag;
            for (int m = 0, totalMcus = mcuW * mcuH; m < totalMcus; m++)
            {
                EnsureCap(1024);
                int mcuBase = m * 4;
                for (int c = 0; c < 4; c++)
                {
                    int bOff = (mcuBase + c) * 64, dc = qBlocks[bOff], diff = dc - prevDc[c];
                    prevDc[c] = dc;
                    EncodeMagnitude(diff, out int dcCat, out uint dcBits);
                    var dcCode = dcHuff[dcCat];
                    WriteBits(dcCode.Code, dcCode.Len);
                    if (dcCat > 0) WriteBits(dcBits, dcCat);

                    int zeroRun = 0;
                    for (int i = 1; i < 64; i++)
                    {
                        int ac = qBlocks[bOff + zzMap[i]];
                        if (ac == 0) { zeroRun++; continue; }
                        while (zeroRun >= 16) { var zrl = acHuff[0xF0]; WriteBits(zrl.Code, zrl.Len); zeroRun -= 16; }
                        EncodeMagnitude(ac, out int acCat, out uint acBits);
                        var acCode = acHuff[(zeroRun << 4) | acCat];
                        WriteBits(acCode.Code, acCode.Len);
                        WriteBits(acBits, acCat);
                        zeroRun = 0;
                    }
                    if (zeroRun > 0) { var eob = acHuff[0x00]; WriteBits(eob.Code, eob.Len); }
                }
            }

            EnsureCap(16);
            if (bitCount > 0) WriteBits((1u << (8 - bitCount)) - 1u, 8 - bitCount);
            outBuf[outPos++] = 0xFF; outBuf[outPos++] = 0xD9;
            return outBuf[..outPos];
        }
        finally { ArrayPool<short>.Shared.Return(qBlocks); }
    }

    private static void AanFdct8x8(Span<float> d, float[] invQ, Span<short> dst)
    {
        for (int r = 0; r < 8; r++)
        {
            int o = r * 8;
            float t0 = d[o] + d[o + 7], t7 = d[o] - d[o + 7], t1 = d[o + 1] + d[o + 6], t6 = d[o + 1] - d[o + 6];
            float t2 = d[o + 2] + d[o + 5], t5 = d[o + 2] - d[o + 5], t3 = d[o + 3] + d[o + 4], t4 = d[o + 3] - d[o + 4];
            float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
            d[o] = t10 + t11; d[o + 4] = t10 - t11;
            float z1 = (t12 + t13) * 0.707106781f;
            d[o + 2] = t13 + z1; d[o + 6] = t13 - z1;
            float t10b = t4 + t5, t11b = t5 + t6, t12b = t6 + t7, z5 = (t10b - t12b) * 0.382683433f;
            float z2 = 0.541196100f * t10b + z5, z4 = 1.306562965f * t12b + z5, z3 = t11b * 0.707106781f;
            float z11 = t7 + z3, z13 = t7 - z3;
            d[o + 5] = z13 + z2; d[o + 3] = z13 - z2; d[o + 1] = z11 + z4; d[o + 7] = z11 - z4;
        }
        for (int c = 0; c < 8; c++)
        {
            float t0 = d[c] + d[56 + c], t7 = d[c] - d[56 + c], t1 = d[8 + c] + d[48 + c], t6 = d[8 + c] - d[48 + c];
            float t2 = d[16 + c] + d[40 + c], t5 = d[16 + c] - d[40 + c], t3 = d[24 + c] + d[32 + c], t4 = d[24 + c] - d[32 + c];
            float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
            dst[c] = (short)MathF.Round((t10 + t11) * invQ[c]);
            dst[32 + c] = (short)MathF.Round((t10 - t11) * invQ[32 + c]);
            float z1 = (t12 + t13) * 0.707106781f;
            dst[16 + c] = (short)MathF.Round((t13 + z1) * invQ[16 + c]);
            dst[48 + c] = (short)MathF.Round((t13 - z1) * invQ[48 + c]);
            float t10b = t4 + t5, t11b = t5 + t6, t12b = t6 + t7, z5 = (t10b - t12b) * 0.382683433f;
            float z2 = 0.541196100f * t10b + z5, z4 = 1.306562965f * t12b + z5, z3 = t11b * 0.707106781f;
            float z11 = t7 + z3, z13 = t7 - z3;
            dst[40 + c] = (short)MathF.Round((z13 + z2) * invQ[40 + c]);
            dst[24 + c] = (short)MathF.Round((z13 - z2) * invQ[24 + c]);
            dst[8 + c] = (short)MathF.Round((z11 + z4) * invQ[8 + c]);
            dst[56 + c] = (short)MathF.Round((z11 - z4) * invQ[56 + c]);
        }
    }

    private static void AanIdct8x8(ReadOnlySpan<short> src, float[] q, Span<float> ws, Span<byte> dst, int dstRowStride)
    {
        for (int c = 0; c < 8; c++)
        {
            float d0 = src[c] * q[c], d1 = src[8 + c] * q[8 + c], d2 = src[16 + c] * q[16 + c], d3 = src[24 + c] * q[24 + c];
            float d4 = src[32 + c] * q[32 + c], d5 = src[40 + c] * q[40 + c], d6 = src[48 + c] * q[48 + c], d7 = src[56 + c] * q[56 + c];
            float t10 = d0 + d4, t11 = d0 - d4, t13 = d2 + d6, t12 = (d2 - d6) * 1.414213562f - t13;
            float t0 = t10 + t13, t3 = t10 - t13, t1 = t11 + t12, t2 = t11 - t12;
            float z13 = d5 + d3, z10 = d5 - d3, z11 = d1 + d7, z12 = d1 - d7, t7 = z11 + z13;
            float t11b = (z11 - z13) * 1.414213562f, z5 = (z10 + z12) * 1.847759065f;
            float t10b = 1.082392200f * z12 - z5, t12b = -2.613125930f * z10 + z5;
            float t6 = t12b - t7, t5 = t11b - t6, t4 = t10b + t5;
            ws[c] = t0 + t7; ws[56 + c] = t0 - t7; ws[8 + c] = t1 + t6; ws[48 + c] = t1 - t6;
            ws[16 + c] = t2 + t5; ws[40 + c] = t2 - t5; ws[32 + c] = t3 + t4; ws[24 + c] = t3 - t4;
        }
        for (int r = 0; r < 8; r++)
        {
            int o = r * 8, d = r * dstRowStride;
            float d0 = ws[o], d1 = ws[o + 1], d2 = ws[o + 2], d3 = ws[o + 3];
            float d4 = ws[o + 4], d5 = ws[o + 5], d6 = ws[o + 6], d7 = ws[o + 7];
            float t10 = d0 + d4, t11 = d0 - d4, t13 = d2 + d6, t12 = (d2 - d6) * 1.414213562f - t13;
            float t0 = t10 + t13, t3 = t10 - t13, t1 = t11 + t12, t2 = t11 - t12;
            float z13 = d5 + d3, z10 = d5 - d3, z11 = d1 + d7, z12 = d1 - d7, t7 = z11 + z13;
            float t11b = (z11 - z13) * 1.414213562f, z5 = (z10 + z12) * 1.847759065f;
            float t10b = 1.082392200f * z12 - z5, t12b = -2.613125930f * z10 + z5;
            float t6 = t12b - t7, t5 = t11b - t6, t4 = t10b + t5;
            dst[d] = ClampByte(t0 + t7 + 128.5f); dst[d + 7] = ClampByte(t0 - t7 + 128.5f);
            dst[d + 1] = ClampByte(t1 + t6 + 128.5f); dst[d + 6] = ClampByte(t1 - t6 + 128.5f);
            dst[d + 2] = ClampByte(t2 + t5 + 128.5f); dst[d + 5] = ClampByte(t2 - t5 + 128.5f);
            dst[d + 4] = ClampByte(t3 + t4 + 128.5f); dst[d + 3] = ClampByte(t3 - t4 + 128.5f);
        }
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static byte ClampByte(float v) => (int)v is var i && i <= 0 ? (byte)0 : i >= 255 ? (byte)255 : (byte)i;

    private static void EncodeMagnitude(int value, out int category, out uint bits)
    {
        if (value == 0) { category = 0; bits = 0; return; }
        category = 32 - BitOperations.LeadingZeroCount((uint)Math.Abs(value));
        bits = value > 0 ? (uint)value : (uint)(value + (1 << category) - 1);
    }

    private sealed class HuffTable
    {
        public const int FastBits = 10, FastSize = 1 << FastBits, FastMask = FastSize - 1;
        public readonly short[] Fast = new short[FastSize];
        public readonly int[] MaxCode = new int[17], ValOffset = new int[17];
        public byte[] Vals = [];
    }

    private ref struct JpegBitReader(ReadOnlySpan<byte> jpeg, int start)
    {
        private readonly ReadOnlySpan<byte> _jpeg = jpeg;
        public int Pos = start;
        private uint _buf;
        private int _bits;
        private bool _hitMarker;

        public void ResetAtRestart()
        {
            _bits = 0; _buf = 0; _hitMarker = false;
            while (Pos < _jpeg.Length && _jpeg[Pos] == 0xFF)
            {
                int ffStart = Pos;
                while (Pos < _jpeg.Length && _jpeg[Pos] == 0xFF) Pos++;
                if (Pos < _jpeg.Length && _jpeg[Pos] is >= 0xD0 and <= 0xD7) { Pos++; break; }
                Pos = ffStart;
                break;
            }
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void Fill()
        {
            while (_bits <= 24 && !_hitMarker && Pos < _jpeg.Length)
            {
                byte b = _jpeg[Pos++];
                if (b == 0xFF)
                {
                    while (Pos < _jpeg.Length && _jpeg[Pos] == 0xFF) Pos++;
                    if (Pos >= _jpeg.Length) { _hitMarker = true; break; }
                    byte next = _jpeg[Pos++];
                    if (next != 0x00) { if (next is >= 0xD0 and <= 0xD7) continue; _hitMarker = true; break; }
                }
                _buf = (_buf << 8) | b;
                _bits += 8;
            }
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public byte DecodeHuff(HuffTable ht)
        {
            if (_bits < 16) Fill();
            if (_bits >= HuffTable.FastBits)
            {
                short entry = ht.Fast[(int)((_buf >> (_bits - HuffTable.FastBits)) & HuffTable.FastMask)];
                if (entry != 0) { _bits -= entry >> 8; return (byte)(entry & 0xFF); }
            }
            for (int len = 1, code = 0; len <= 16; len++)
            {
                if (_bits == 0) Fill();
                code = (code << 1) | (_bits > 0 ? (int)((_buf >> --_bits) & 1u) : 0);
                if (code <= ht.MaxCode[len])
                {
                    int valIdx = ht.ValOffset[len] + code;
                    return (uint)valIdx < (uint)ht.Vals.Length ? ht.Vals[valIdx] : throw new InvalidDataException("BLP JPEG 霍夫曼編碼損壞。");
                }
            }
            throw new InvalidDataException("BLP JPEG 霍夫曼編碼損壞。");
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public int ReceiveExtend(int cat)
        {
            if (cat == 0) return 0;
            if (_bits < cat) Fill();
            int v;
            if (_bits >= cat) { _bits -= cat; v = (int)((_buf >> _bits) & ((1u << cat) - 1u)); }
            else { int avail = _bits; v = avail > 0 ? (int)((_buf & ((1u << avail) - 1u)) << (cat - avail)) : 0; _bits = 0; }
            return v < (1 << (cat - 1)) ? v + (-1 << cat) + 1 : v;
        }
    }

    private struct ComponentSpec { public byte Id; public int H, V, Tq, Td, Ta, DcPred; }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static byte DecodeHuffmanBlock(ref JpegBitReader br, HuffTable dcH, HuffTable acH, ref int dcPred, scoped Span<short> dst, byte[] zzMap)
    {
        dst.Clear();
        byte dcCat = br.DecodeHuff(dcH);
        if (dcCat > 11) throw new InvalidDataException("BLP JPEG DC 類別無效。");
        dcPred += br.ReceiveExtend(dcCat);
        dst[0] = (short)dcPred;
        byte maxK = 0;
        for (int k = 1; k < 64;)
        {
            byte rs = br.DecodeHuff(acH);
            int r = rs >> 4, s = rs & 0x0F;
            if (s == 0) { if (r == 15) { k += 16; continue; } break; }
            if ((k += r) >= 64) break;
            dst[zzMap[k]] = (short)br.ReceiveExtend(s);
            maxK = (byte)k++;
        }
        return maxK;
    }

    private static void ParseDqt(byte[] jpeg, int p, int segEnd, float[]?[] quantTables)
    {
        while (p < segEnd)
        {
            byte info = jpeg[p++];
            int precision = info >> 4, id = info & 0x0F;
            if (id >= 4 || p + (precision == 0 ? 64 : 128) > segEnd) throw new InvalidDataException("BLP JPEG DQT 損壞。");
            var qt = new float[64];
            for (int i = 0; i < 64; i++)
            {
                int v = precision == 0 ? jpeg[p++] : Be16(jpeg, p);
                if (precision != 0) p += 2;
                int zi = ZigZag[i];
                qt[zi] = v * AanScale[zi >> 3] * AanScale[zi & 7] * 0.125f;
            }
            quantTables[id] = qt;
        }
    }

    private static void ParseDht(byte[] jpeg, int p, int segEnd, HuffTable?[] dcTables, HuffTable?[] acTables)
    {
        Span<int> counts = stackalloc int[17];
        while (p < segEnd)
        {
            if (p + 17 > segEnd) throw new InvalidDataException("BLP JPEG DHT 損壞。");
            byte info = jpeg[p++];
            int tc = info >> 4, th = info & 0x0F, total = 0;
            if (tc > 1 || th >= 4) throw new InvalidDataException("BLP JPEG DHT 索引無效。");
            for (int len = 1; len <= 16; len++) total += counts[len] = jpeg[p++];
            if (p + total > segEnd) throw new InvalidDataException("BLP JPEG DHT 符號表超出範圍。");
            var ht = new HuffTable { Vals = new byte[total] };
            Buffer.BlockCopy(jpeg, p, ht.Vals, 0, total);
            p += total;
            for (int len = 1, code = 0, idx = 0; len <= 16; len++, code <<= 1)
            {
                int cnt = counts[len];
                ht.ValOffset[len] = idx - code;
                if (cnt == 0) { ht.MaxCode[len] = -1; continue; }
                ht.MaxCode[len] = code + cnt - 1;
                if (len <= HuffTable.FastBits)
                {
                    int shift = HuffTable.FastBits - len, fill = 1 << shift;
                    for (int k = 0; k < cnt; k++) ht.Fast.AsSpan((code + k) << shift, fill).Fill((short)((len << 8) | ht.Vals[idx + k]));
                }
                idx += cnt; code += cnt;
                if (code > (1 << len)) throw new InvalidDataException("BLP JPEG DHT 編碼樹溢位。");
            }
            (tc == 0 ? dcTables : acTables)[th] = ht;
        }
    }

    private static byte[] DecodeBlpJpeg(byte[] jpeg, int expectedWidth, int expectedHeight, bool hasAlpha = true)
    {
        var quantTables = new float[4][];
        var dcTables = new HuffTable?[4];
        var acTables = new HuffTable?[4];
        ComponentSpec[] comps = [];
        int[] scanOrder = [];
        int frameW = expectedWidth, frameH = expectedHeight, restartInterval = 0, pos = 0, sosScanStart = -1;

        while (pos + 1 < jpeg.Length)
        {
            if (jpeg[pos] != 0xFF) { pos++; continue; }
            while (pos < jpeg.Length && jpeg[pos] == 0xFF) pos++;
            if (pos >= jpeg.Length) break;
            byte marker = jpeg[pos++];
            if (marker is 0x00 or 0xD8 or (>= 0xD0 and <= 0xD7)) continue;
            if (marker == 0xD9) break;
            if (pos + 2 > jpeg.Length) throw new InvalidDataException("BLP JPEG 區段不完整。");
            int segLen = Be16(jpeg, pos);
            if (segLen < 2 || pos + segLen > jpeg.Length) throw new InvalidDataException("BLP JPEG 區段長度超出範圍。");
            int segEnd = pos + segLen, p = pos + 2;

            if (marker == 0xDB) ParseDqt(jpeg, p, segEnd, quantTables);
            else if (marker == 0xC4) ParseDht(jpeg, p, segEnd, dcTables, acTables);
            else if (marker == 0xDD && p + 2 <= segEnd) restartInterval = Be16(jpeg, p);
            else if (marker is 0xC0 or 0xC1)
            {
                if (p + 6 > segEnd) throw new InvalidDataException("BLP JPEG SOF 損壞。");
                frameH = Be16(jpeg, p + 1); frameW = Be16(jpeg, p + 3);
                MapImageTools.ValidateDimensions(frameW, frameH);
                int nf = jpeg[p + 5]; p += 6;
                if (nf is < 1 or > 4 || p + nf * 3 > segEnd) throw new InvalidDataException("BLP JPEG 通道數不支援。");
                comps = new ComponentSpec[nf];
                for (int i = 0; i < nf; i++)
                {
                    byte cid = jpeg[p++], hv = jpeg[p++], tq = jpeg[p++];
                    int h = hv >> 4, v = hv & 0x0F;
                    if (h is < 1 or > 4 || v is < 1 or > 4 || tq >= 4) throw new InvalidDataException("BLP JPEG 取樣參數無效。");
                    for (int prev = 0; prev < i; prev++) if (comps[prev].Id == cid) throw new InvalidDataException("BLP JPEG SOF 通道識別碼重複。");
                    comps[i] = new ComponentSpec { Id = cid, H = h, V = v, Tq = tq };
                }
            }
            else if (marker == 0xDA)
            {
                if (comps.Length == 0 || p + 1 > segEnd) throw new InvalidDataException("BLP JPEG SOS 順序無效。");
                int ns = jpeg[p++];
                if (ns != comps.Length || p + ns * 2 + 3 > segEnd) throw new InvalidDataException("BLP JPEG SOS 通道不符。");
                scanOrder = new int[ns];
                var seenComp = new bool[comps.Length];
                for (int i = 0; i < ns; i++)
                {
                    byte cs = jpeg[p++], tdta = jpeg[p++];
                    int td = tdta >> 4, ta = tdta & 0x0F;
                    if (td >= 4 || ta >= 4) throw new InvalidDataException("BLP JPEG SOS 霍夫曼表索引無效。");
                    int compIdx = Array.FindIndex(comps, x => x.Id == cs);
                    if (compIdx < 0 || seenComp[compIdx]) throw new InvalidDataException("BLP JPEG SOS 通道不符。");
                    seenComp[compIdx] = true; scanOrder[i] = compIdx; comps[compIdx].Td = td; comps[compIdx].Ta = ta;
                }
                sosScanStart = segEnd;
                break;
            }
            pos = segEnd;
        }

        if (sosScanStart < 0 || comps.Length == 0) throw new InvalidDataException("BLP JPEG 缺少壓縮掃描區段。");
        int maxH = 1, maxV = 1;
        for (int i = 0; i < comps.Length; i++)
        {
            maxH = Math.Max(maxH, comps[i].H); maxV = Math.Max(maxV, comps[i].V);
            if (quantTables[comps[i].Tq] == null || dcTables[comps[i].Td] == null || acTables[comps[i].Ta] == null)
                throw new InvalidDataException("BLP JPEG 缺少量化表或霍夫曼表。");
        }

        int mcuW = maxH * 8, mcuH = maxV * 8, outW = expectedWidth, outH = expectedHeight;
        byte[] output = new byte[checked(outW * outH * 4)];
        int mcusX = (frameW + mcuW - 1) / mcuW, visibleMcusY = Math.Min((frameH + mcuH - 1) / mcuH, (outH + mcuH - 1) / mcuH);
        var br = new JpegBitReader(jpeg, sosScanStart);
        var zzMap = ZigZag;

        // Fast two-phase parallel path for standard non-subsampled BLP1 JPEG (H=1, V=1, no restart markers)
        if (maxH == 1 && maxV == 1 && restartInterval == 0)
        {
            int nComps = comps.Length, totalBlocks = mcusX * visibleMcusY * nComps;
            short[] coeffs = ArrayPool<short>.Shared.Rent(totalBlocks * 64);
            byte[] lastNz = ArrayPool<byte>.Shared.Rent(totalBlocks);
            try
            {
                for (int my = 0; my < visibleMcusY; my++)
                    for (int mx = 0; mx < mcusX; mx++)
                        for (int sc = 0; sc < scanOrder.Length; sc++)
                        {
                            int c = scanOrder[sc], slot = (my * mcusX + mx) * nComps + c;
                            lastNz[slot] = DecodeHuffmanBlock(ref br, dcTables[comps[c].Td]!, acTables[comps[c].Ta]!,
                                ref comps[c].DcPred, coeffs.AsSpan(slot * 64, 64), zzMap);
                        }

                void DecodeRow(int my)
                {
                    Span<float> ws = stackalloc float[64];
                    Span<byte> chBuf = stackalloc byte[4 * 64];
                    int y0 = my * 8, yMax = Math.Min(8, outH - y0);
                    for (int mx = 0; mx < mcusX; mx++)
                    {
                        int x0 = mx * 8;
                        if (x0 >= outW) break;
                        int xMax = Math.Min(8, outW - x0), mcuBase = (my * mcusX + mx) * nComps;
                        for (int c = 0; c < nComps; c++)
                        {
                            int slot = mcuBase + c, bOff = slot * 64;
                            float[] q = quantTables[comps[c].Tq]!;
                            var dstCh = chBuf.Slice(c * 64, 64);
                            if (lastNz[slot] == 0) dstCh.Fill(ClampByte(coeffs[bOff] * q[0] + 128.5f));
                            else AanIdct8x8(coeffs.AsSpan(bOff, 64), q, ws, dstCh, 8);
                        }
                        for (int py = 0; py < yMax; py++)
                        {
                            int rowOff = ((y0 + py) * outW + x0) * 4, bRow = py * 8;
                            if (nComps >= 3)
                            {
                                bool useA = nComps >= 4 && hasAlpha;
                                for (int px = 0; px < xMax; px++)
                                {
                                    int o = rowOff + px * 4, bi = bRow + px;
                                    output[o] = chBuf[bi]; output[o + 1] = chBuf[64 + bi]; output[o + 2] = chBuf[128 + bi];
                                    output[o + 3] = useA ? chBuf[192 + bi] : (byte)255;
                                }
                            }
                            else
                            {
                                bool useA = nComps == 2 && hasAlpha;
                                for (int px = 0; px < xMax; px++)
                                {
                                    int o = rowOff + px * 4, bi = bRow + px;
                                    byte v = chBuf[bi];
                                    output[o] = v; output[o + 1] = v; output[o + 2] = v;
                                    output[o + 3] = useA ? chBuf[64 + bi] : (byte)255;
                                }
                            }
                        }
                    }
                }

                if (visibleMcusY >= 8) Parallel.For(0, visibleMcusY, DecodeRow);
                else for (int my = 0; my < visibleMcusY; my++) DecodeRow(my);
                return output;
            }
            finally { ArrayPool<short>.Shared.Return(coeffs); ArrayPool<byte>.Shared.Return(lastNz); }
        }

        // General path for subsampled or restart-marker JPEGs
        for (int i = 3; i < output.Length; i += 4) output[i] = 255;
        int mcuCounter = 0;
        var compBuffers = new byte[4][];
        for (int c = 0; c < comps.Length; c++) compBuffers[c] = new byte[comps[c].H * 8 * comps[c].V * 8];
        Span<short> coefs = stackalloc short[64];
        Span<float> work = stackalloc float[64];

        for (int my = 0; my < visibleMcusY; my++)
            for (int mx = 0; mx < mcusX; mx++)
            {
                if (restartInterval > 0 && mcuCounter > 0 && mcuCounter % restartInterval == 0)
                {
                    br.ResetAtRestart();
                    for (int c = 0; c < comps.Length; c++) comps[c].DcPred = 0;
                }
                mcuCounter++;

                for (int sc = 0; sc < scanOrder.Length; sc++)
                {
                    int c = scanOrder[sc], chW = comps[c].H * 8;
                    var qt = quantTables[comps[c].Tq]!;
                    byte[] cBuf = compBuffers[c];
                    for (int bv = 0; bv < comps[c].V; bv++)
                        for (int bh = 0; bh < comps[c].H; bh++)
                        {
                            byte maxK = DecodeHuffmanBlock(ref br, dcTables[comps[c].Td]!, acTables[comps[c].Ta]!, ref comps[c].DcPred, coefs, zzMap);
                            int dstBase = bv * 8 * chW + bh * 8;
                            if (maxK == 0)
                            {
                                byte dcByte = ClampByte(coefs[0] * qt[0] + 128.5f);
                                for (int y = 0; y < 8; y++) cBuf.AsSpan(dstBase + y * chW, 8).Fill(dcByte);
                            }
                            else AanIdct8x8(coefs, qt, work, cBuf.AsSpan(dstBase), chW);
                        }
                }

                for (int py = 0; py < mcuH; py++)
                {
                    int y = my * mcuH + py;
                    if (y >= outH) continue;
                    for (int px = 0; px < mcuW; px++)
                    {
                        int x = mx * mcuW + px;
                        if (x >= outW) continue;
                        int dst = (y * outW + x) * 4;
                        byte Sample(int ci) => compBuffers[ci][(py * comps[ci].V / maxV) * (comps[ci].H * 8) + (px * comps[ci].H / maxH)];
                        if (comps.Length >= 3)
                        {
                            output[dst] = Sample(0); output[dst + 1] = Sample(1); output[dst + 2] = Sample(2);
                            output[dst + 3] = hasAlpha && comps.Length >= 4 ? Sample(3) : (byte)255;
                        }
                        else
                        {
                            byte v = Sample(0);
                            output[dst] = v; output[dst + 1] = v; output[dst + 2] = v;
                            output[dst + 3] = comps.Length == 2 && hasAlpha ? Sample(1) : (byte)255;
                        }
                    }
                }
            }
        return output;
    }
}
