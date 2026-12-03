using System.Text;

namespace Prezent.CoreInterop;

/// <summary>
/// Immutable square boolean QR matrix (<c>true</c> = dark module, <c>false</c> = light module),
/// excluding the quiet zone (callers should render at least a 4-module white border around it).
/// </summary>
public sealed class QrCodeMatrix
{
    private readonly bool[] _modules;

    public int Version { get; }
    public int Size { get; }

    public QrCodeMatrix(int version, int size, bool[] modules)
    {
        Version = version;
        Size = size;
        _modules = modules;
    }

    public bool this[int x, int y] => _modules[y * Size + x];

    /// <summary>
    /// Merges adjacent dark modules on each row into horizontal runs (x, y, length) so vector
    /// renderers (WinUI 3 Canvas) emit far fewer rectangles while remaining pixel-exact.
    /// </summary>
    public IReadOnlyList<(int X, int Y, int Length)> GetHorizontalRuns()
    {
        var runs = new List<(int X, int Y, int Length)>(Size * 4);
        for (int y = 0; y < Size; y++)
        {
            int x = 0;
            while (x < Size)
            {
                if (!this[x, y]) { x++; continue; }
                int start = x;
                while (x < Size && this[x, y]) x++;
                runs.Add((start, y, x - start));
            }
        }
        return runs;
    }
}

/// <summary>
/// Zero-dependency, standards-compliant ISO/IEC 18004 QR Code encoder (Byte mode, Error Correction
/// Level M, Versions 1–10, up to 213 UTF-8 bytes) for local Wi-Fi pairing URLs.
/// </summary>
public static class QrCodeEncoder
{
    private readonly record struct VersionSpec(
        int Version,
        int EcPerBlock,
        int Group1Blocks,
        int Group1DataBytes,
        int Group2Blocks,
        int Group2DataBytes,
        int[] AlignmentCenters)
    {
        public int TotalDataBytes => Group1Blocks * Group1DataBytes + Group2Blocks * Group2DataBytes;
        public int CountIndicatorBits => Version >= 10 ? 16 : 8;
        public int MaxBytePayload => (TotalDataBytes * 8 - 4 - CountIndicatorBits) / 8;
    }

    // ISO/IEC 18004 Table 9 (Error Correction Level M, Versions 1..10) & Annex E alignment centers
    private static readonly VersionSpec[] SpecsM =
    [
        new(1,  10, 1, 16, 0,  0, []),
        new(2,  16, 1, 28, 0,  0, [6, 18]),
        new(3,  26, 1, 44, 0,  0, [6, 22]),
        new(4,  18, 2, 32, 0,  0, [6, 26]),
        new(5,  24, 2, 43, 0,  0, [6, 30]),
        new(6,  16, 4, 27, 0,  0, [6, 34]),
        new(7,  18, 4, 31, 0,  0, [6, 22, 38]),
        new(8,  22, 2, 38, 2, 39, [6, 24, 42]),
        new(9,  22, 3, 36, 2, 37, [6, 26, 46]),
        new(10, 26, 4, 43, 1, 44, [6, 28, 50]),
    ];

    public static QrCodeMatrix Encode(string text)
    {
        if (string.IsNullOrEmpty(text))
            throw new ArgumentException("QR payload cannot be empty.", nameof(text));

        var payload = Encoding.UTF8.GetBytes(text);
        VersionSpec? chosen = null;
        foreach (var s in SpecsM)
        {
            if (payload.Length <= s.MaxBytePayload)
            {
                chosen = s;
                break;
            }
        }
        if (chosen is null)
            throw new ArgumentException($"QR payload ({payload.Length} bytes) exceeds Version 10-M limit (213 bytes).", nameof(text));

        var spec = chosen.Value;
        var dataCodewords = BuildDataCodewords(payload, spec);
        var finalCodewords = InterleaveAndAppendEcc(dataCodewords, spec);

        int size = 17 + 4 * spec.Version;
        var isFunction = new bool[size * size];
        var baseModules = new bool[size * size];

        DrawFunctionPatterns(spec, size, baseModules, isFunction);
        PlaceDataBits(finalCodewords, size, baseModules, isFunction);

        int bestMask = 0;
        int bestPenalty = int.MaxValue;
        bool[] bestModules = new bool[size * size];

        for (int mask = 0; mask < 8; mask++)
        {
            var candidate = (bool[])baseModules.Clone();
            ApplyMask(mask, size, candidate, isFunction);
            DrawFormatBits(mask, size, candidate);
            if (spec.Version >= 7) DrawVersionBits(spec.Version, size, candidate);
            int penalty = ComputePenalty(size, candidate);
            if (penalty < bestPenalty)
            {
                bestPenalty = penalty;
                bestMask = mask;
                bestModules = candidate;
            }
        }

        _ = bestMask;
        return new QrCodeMatrix(spec.Version, size, bestModules);
    }

    private static byte[] BuildDataCodewords(byte[] payload, VersionSpec spec)
    {
        int totalBits = spec.TotalDataBytes * 8;
        var bits = new List<bool>(totalBits);

        void AppendBits(int value, int bitCount)
        {
            for (int i = bitCount - 1; i >= 0; i--)
                bits.Add(((value >> i) & 1) != 0);
        }

        // Byte mode indicator (0100) + character count + raw UTF-8 bytes
        AppendBits(0b0100, 4);
        AppendBits(payload.Length, spec.CountIndicatorBits);
        foreach (byte b in payload) AppendBits(b, 8);

        // Terminator (up to 4 zero bits) + zero-pad to byte boundary
        int terminator = Math.Min(4, totalBits - bits.Count);
        AppendBits(0, terminator);
        while (bits.Count % 8 != 0) bits.Add(false);

        var codewords = new byte[spec.TotalDataBytes];
        int byteCount = bits.Count / 8;
        for (int i = 0; i < byteCount; i++)
        {
            int val = 0;
            for (int b = 0; b < 8; b++)
                val = (val << 1) | (bits[i * 8 + b] ? 1 : 0);
            codewords[i] = (byte)val;
        }

        // Standard alternating pad codewords 0xEC, 0x11
        byte pad = 0xEC;
        for (int i = byteCount; i < codewords.Length; i++)
        {
            codewords[i] = pad;
            pad = pad == 0xEC ? (byte)0x11 : (byte)0xEC;
        }
        return codewords;
    }

    private static byte[] InterleaveAndAppendEcc(byte[] data, VersionSpec spec)
    {
        int totalBlocks = spec.Group1Blocks + spec.Group2Blocks;
        var dataBlocks = new byte[totalBlocks][];
        var eccBlocks = new byte[totalBlocks][];
        var generator = ReedSolomonGenerator(spec.EcPerBlock);

        int offset = 0;
        int blockIdx = 0;
        for (int i = 0; i < spec.Group1Blocks; i++, blockIdx++)
        {
            dataBlocks[blockIdx] = new byte[spec.Group1DataBytes];
            Buffer.BlockCopy(data, offset, dataBlocks[blockIdx], 0, spec.Group1DataBytes);
            offset += spec.Group1DataBytes;
            eccBlocks[blockIdx] = ComputeReedSolomon(dataBlocks[blockIdx], generator);
        }
        for (int i = 0; i < spec.Group2Blocks; i++, blockIdx++)
        {
            dataBlocks[blockIdx] = new byte[spec.Group2DataBytes];
            Buffer.BlockCopy(data, offset, dataBlocks[blockIdx], 0, spec.Group2DataBytes);
            offset += spec.Group2DataBytes;
            eccBlocks[blockIdx] = ComputeReedSolomon(dataBlocks[blockIdx], generator);
        }

        var result = new List<byte>(data.Length + totalBlocks * spec.EcPerBlock);
        int maxDataLen = Math.Max(spec.Group1DataBytes, spec.Group2DataBytes);
        for (int i = 0; i < maxDataLen; i++)
        {
            for (int b = 0; b < totalBlocks; b++)
            {
                if (i < dataBlocks[b].Length) result.Add(dataBlocks[b][i]);
            }
        }
        for (int i = 0; i < spec.EcPerBlock; i++)
        {
            for (int b = 0; b < totalBlocks; b++)
            {
                result.Add(eccBlocks[b][i]);
            }
        }
        return result.ToArray();
    }

    private static byte GfMultiply(byte a, byte b)
    {
        int res = 0;
        int x = a;
        int y = b;
        for (int i = 0; i < 8; i++)
        {
            if ((y & 1) != 0) res ^= x;
            bool carry = (x & 0x80) != 0;
            x = (x << 1) & 0xFF;
            if (carry) x ^= 0x1D; // x^8 + x^4 + x^3 + x^2 + 1 (0x11D)
            y >>= 1;
        }
        return (byte)res;
    }

    private static byte[] ReedSolomonGenerator(int degree)
    {
        var poly = new byte[degree];
        poly[degree - 1] = 1;
        byte root = 1;
        for (int i = 0; i < degree; i++)
        {
            for (int j = 0; j < degree; j++)
            {
                poly[j] = GfMultiply(poly[j], root);
                if (j + 1 < degree) poly[j] ^= poly[j + 1];
            }
            root = GfMultiply(root, 0x02);
        }
        return poly;
    }

    private static byte[] ComputeReedSolomon(byte[] data, byte[] generator)
    {
        var rem = new byte[generator.Length];
        foreach (byte d in data)
        {
            byte factor = (byte)(d ^ rem[0]);
            Buffer.BlockCopy(rem, 1, rem, 0, rem.Length - 1);
            rem[^1] = 0;
            for (int i = 0; i < generator.Length; i++)
            {
                rem[i] ^= GfMultiply(generator[i], factor);
            }
        }
        return rem;
    }

    private static void SetFn(int x, int y, bool dark, int size, bool[] modules, bool[] isFunction)
    {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        int idx = y * size + x;
        modules[idx] = dark;
        isFunction[idx] = true;
    }

    private static void DrawFinderPattern(int cx, int cy, int size, bool[] modules, bool[] isFunction)
    {
        for (int dy = -4; dy <= 4; dy++)
        {
            for (int dx = -4; dx <= 4; dx++)
            {
                int x = cx + dx;
                int y = cy + dy;
                if (x < 0 || y < 0 || x >= size || y >= size) continue;
                int dist = Math.Max(Math.Abs(dx), Math.Abs(dy));
                bool dark = dist != 2 && dist != 4;
                SetFn(x, y, dark, size, modules, isFunction);
            }
        }
    }

    private static void DrawAlignmentPattern(int cx, int cy, int size, bool[] modules, bool[] isFunction)
    {
        for (int dy = -2; dy <= 2; dy++)
        {
            for (int dx = -2; dx <= 2; dx++)
            {
                int dist = Math.Max(Math.Abs(dx), Math.Abs(dy));
                SetFn(cx + dx, cy + dy, dist != 1, size, modules, isFunction);
            }
        }
    }

    private static void DrawFunctionPatterns(VersionSpec spec, int size, bool[] modules, bool[] isFunction)
    {
        // Timing patterns
        for (int i = 0; i < size; i++)
        {
            SetFn(6, i, i % 2 == 0, size, modules, isFunction);
            SetFn(i, 6, i % 2 == 0, size, modules, isFunction);
        }

        // Three 7x7 finder patterns + 1-module separators
        DrawFinderPattern(3, 3, size, modules, isFunction);
        DrawFinderPattern(size - 4, 3, size, modules, isFunction);
        DrawFinderPattern(3, size - 4, size, modules, isFunction);

        // Alignment patterns (skipping corners occupied by finders)
        var centers = spec.AlignmentCenters;
        for (int i = 0; i < centers.Length; i++)
        {
            for (int j = 0; j < centers.Length; j++)
            {
                bool onFinder = (i == 0 && j == 0) ||
                                (i == 0 && j == centers.Length - 1) ||
                                (i == centers.Length - 1 && j == 0);
                if (!onFinder) DrawAlignmentPattern(centers[j], centers[i], size, modules, isFunction);
            }
        }

        // Reserve format information areas (actual bits written per mask)
        for (int i = 0; i <= 8; i++)
        {
            if (i != 6)
            {
                SetFn(8, i, false, size, modules, isFunction);
                SetFn(i, 8, false, size, modules, isFunction);
            }
        }
        for (int i = size - 8; i < size; i++)
        {
            SetFn(8, i, false, size, modules, isFunction);
            SetFn(i, 8, false, size, modules, isFunction);
        }
        // Dark module
        SetFn(8, size - 8, true, size, modules, isFunction);

        // Reserve version info areas for versions >= 7
        if (spec.Version >= 7)
        {
            for (int i = 0; i < 6; i++)
            {
                for (int j = 0; j < 3; j++)
                {
                    SetFn(size - 11 + j, i, false, size, modules, isFunction);
                    SetFn(i, size - 11 + j, false, size, modules, isFunction);
                }
            }
        }
    }

    private static void PlaceDataBits(byte[] codewords, int size, bool[] modules, bool[] isFunction)
    {
        int bitIdx = 0;
        int totalBits = codewords.Length * 8;
        bool upward = true;

        for (int right = size - 1; right >= 1; right -= 2)
        {
            if (right == 6) right = 5; // Skip vertical timing column
            for (int vert = 0; vert < size; vert++)
            {
                int y = upward ? (size - 1 - vert) : vert;
                for (int j = 0; j < 2; j++)
                {
                    int x = right - j;
                    int idx = y * size + x;
                    if (isFunction[idx]) continue;
                    bool dark = false;
                    if (bitIdx < totalBits)
                    {
                        dark = ((codewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1) != 0;
                        bitIdx++;
                    }
                    modules[idx] = dark;
                }
            }
            upward = !upward;
        }
    }

    private static void ApplyMask(int mask, int size, bool[] modules, bool[] isFunction)
    {
        for (int y = 0; y < size; y++)
        {
            for (int x = 0; x < size; x++)
            {
                int idx = y * size + x;
                if (isFunction[idx]) continue;
                bool invert = mask switch
                {
                    0 => (x + y) % 2 == 0,
                    1 => y % 2 == 0,
                    2 => x % 3 == 0,
                    3 => (x + y) % 3 == 0,
                    4 => (x / 3 + y / 2) % 2 == 0,
                    5 => (x * y) % 2 + (x * y) % 3 == 0,
                    6 => ((x * y) % 2 + (x * y) % 3) % 2 == 0,
                    7 => ((x + y) % 2 + (x * y) % 3) % 2 == 0,
                    _ => false
                };
                if (invert) modules[idx] = !modules[idx];
            }
        }
    }

    private static void DrawFormatBits(int mask, int size, bool[] modules)
    {
        // EC Level M = 00, mask = 3 bits
        int data = (0b00 << 3) | (mask & 0b111);
        int rem = data;
        for (int i = 0; i < 10; i++)
            rem = (rem << 1) ^ (((rem >> 9) & 1) * 0x537);
        int bits = ((data << 10) | rem) ^ 0x5412;

        // First copy around top-left finder
        for (int i = 0; i <= 5; i++) modules[i * size + 8] = ((bits >> i) & 1) != 0;
        modules[7 * size + 8] = ((bits >> 6) & 1) != 0;
        modules[8 * size + 8] = ((bits >> 7) & 1) != 0;
        modules[8 * size + 7] = ((bits >> 8) & 1) != 0;
        for (int i = 9; i < 15; i++) modules[8 * size + (14 - i)] = ((bits >> i) & 1) != 0;

        // Second copy split across top-right & bottom-left finders
        for (int i = 0; i < 8; i++) modules[8 * size + (size - 1 - i)] = ((bits >> i) & 1) != 0;
        for (int i = 8; i < 15; i++) modules[(size - 15 + i) * size + 8] = ((bits >> i) & 1) != 0;
        modules[(size - 8) * size + 8] = true; // Fixed dark module
    }

    private static void DrawVersionBits(int version, int size, bool[] modules)
    {
        int rem = version;
        for (int i = 0; i < 12; i++)
            rem = (rem << 1) ^ (((rem >> 11) & 1) * 0x1F25);
        int bits = (version << 12) | rem;

        for (int i = 0; i < 18; i++)
        {
            bool dark = ((bits >> i) & 1) != 0;
            int a = size - 11 + (i % 3);
            int b = i / 3;
            modules[b * size + a] = dark;
            modules[a * size + b] = dark;
        }
    }

    private static int ComputePenalty(int size, bool[] m)
    {
        int penalty = 0;

        // Rule 1: runs of 5+ identical modules in rows and columns
        for (int y = 0; y < size; y++)
        {
            int run = 1;
            for (int x = 1; x < size; x++)
            {
                if (m[y * size + x] == m[y * size + x - 1])
                {
                    run++;
                    if (run == 5) penalty += 3;
                    else if (run > 5) penalty += 1;
                }
                else run = 1;
            }
        }
        for (int x = 0; x < size; x++)
        {
            int run = 1;
            for (int y = 1; y < size; y++)
            {
                if (m[y * size + x] == m[(y - 1) * size + x])
                {
                    run++;
                    if (run == 5) penalty += 3;
                    else if (run > 5) penalty += 1;
                }
                else run = 1;
            }
        }

        // Rule 2: 2x2 blocks of same color
        for (int y = 0; y < size - 1; y++)
        {
            for (int x = 0; x < size - 1; x++)
            {
                bool c = m[y * size + x];
                if (c == m[y * size + x + 1] && c == m[(y + 1) * size + x] && c == m[(y + 1) * size + x + 1])
                    penalty += 3;
            }
        }

        // Rule 3: finder-like 1:1:3:1:1 patterns with 4 light modules on either side
        static bool MatchFinderPattern(bool[] arr, int start, int step, int count)
        {
            if (start < 0 || start + step * 10 >= count) return false;
            bool p0 = arr[start], p1 = arr[start + step], p2 = arr[start + 2 * step], p3 = arr[start + 3 * step],
                 p4 = arr[start + 4 * step], p5 = arr[start + 5 * step], p6 = arr[start + 6 * step],
                 p7 = arr[start + 7 * step], p8 = arr[start + 8 * step], p9 = arr[start + 9 * step],
                 p10 = arr[start + 10 * step];
            bool a = p0 && !p1 && p2 && p3 && p4 && !p5 && p6 && !p7 && !p8 && !p9 && !p10;
            bool b = !p0 && !p1 && !p2 && !p3 && p4 && !p5 && p6 && p7 && p8 && !p9 && p10;
            return a || b;
        }
        for (int y = 0; y < size; y++)
        {
            int rowBase = y * size;
            for (int x = 0; x <= size - 11; x++)
                if (MatchFinderPattern(m, rowBase + x, 1, rowBase + size)) penalty += 40;
        }
        for (int x = 0; x < size; x++)
        {
            for (int y = 0; y <= size - 11; y++)
                if (MatchFinderPattern(m, y * size + x, size, size * size)) penalty += 40;
        }

        // Rule 4: dark/light module balance
        int darkCount = 0;
        for (int i = 0; i < m.Length; i++) if (m[i]) darkCount++;
        int k = Math.Abs(darkCount * 20 - m.Length * 10) / m.Length;
        penalty += k * 10;

        return penalty;
    }
}
