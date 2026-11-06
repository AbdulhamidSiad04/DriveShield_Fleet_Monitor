using System.Globalization;
using System.Text;
namespace DriveShield;

public sealed record CanFrame(int Id, byte[] Data, bool Extended = false);
public readonly record struct VehicleSnapshot(int SpeedKmh, int Rpm, int LoadPct, int CoolantC);

public static class Slcan
{
    public static bool TryParse(string line, out CanFrame? frame)
    {
        frame = null;
        if (line.Length < 5 || (line[0] != 't' && line[0] != 'T')) return false;
        bool extended = line[0] == 'T';
        int digits = extended ? 8 : 3;
        int pos = 1 + digits;
        if (line.Length <= pos || !Hex(line.AsSpan(1, digits), out uint id)
            || id > (extended ? 0x1FFFFFFFU : 0x7FFU)) return false;
        int length = line[pos] - '0';
        if (length < 0 || length > 8) return false;
        int end = pos + 1 + length * 2;
        if (line.Length != end && line.Length != end + 4) return false;
        if (line.Length == end + 4 && !Hex(line.AsSpan(end, 4), out _)) return false;
        byte[] data = new byte[length];
        for (int i = 0; i < length; i++)
        {
            if (!Hex(line.AsSpan(pos + 1 + i * 2, 2), out uint value)) return false;
            data[i] = (byte)value;
        }
        frame = new CanFrame((int)id, data, extended);
        return true;
    }
    private static bool Hex(ReadOnlySpan<char> value, out uint number)
    {
        number = 0;
        foreach (char c in value)
            if (!Uri.IsHexDigit(c)) return false;
        return uint.TryParse(value, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out number);
    }
    public static string Format(CanFrame frame)
    {
        if (frame.Id < 0 || frame.Id > (frame.Extended ? 0x1FFFFFFF : 0x7FF)
            || frame.Data.Length > 8) throw new ArgumentOutOfRangeException(nameof(frame));
        string id = frame.Id.ToString(frame.Extended ? "X8" : "X3");
        return $"{(frame.Extended ? 'T' : 't')}{id}{frame.Data.Length:X1}{Convert.ToHexString(frame.Data)}";
    }
}

// One instance per serial session. Overlong input is discarded through its delimiter.
public sealed class SlcanLineReader
{
    private readonly StringBuilder buffer = new();
    private bool discarding;
    public bool Push(char c, out string? line)
    {
        line = null;
        if (c == '\n') return false;
        if (c == '\r' || c == '\a')
        {
            line = discarding ? "!overflow" : c == '\a' ? "!bell" : buffer.ToString();
            buffer.Clear(); discarding = false;
            return true;
        }
        if (!discarding)
        {
            if (buffer.Length >= 64) { buffer.Clear(); discarding = true; }
            else buffer.Append(c);
        }
        return false;
    }
}
