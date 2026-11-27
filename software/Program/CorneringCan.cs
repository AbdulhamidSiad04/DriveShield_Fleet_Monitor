namespace DriveShield;

// Immutable received status can safely cross from the serial worker to the UI.
public sealed record CornerStatus(ushort SweepId, byte Phase, byte ImuState, byte EventCount, bool Stopped);

public static class CorneringCan
{
    public const int CommandId = 0x600, StatusId = 0x601;

    // Same CRC-8 polynomial and seven-byte coverage as servo_rig.c.
    public static byte Check(ReadOnlySpan<byte> bytes)
    {
        byte crc = 0;
        foreach (byte value in bytes)
        {
            crc ^= value;
            for (int bit = 0; bit < 8; bit++)
                crc = unchecked((byte)((crc & 128) != 0 ? (crc << 1) ^ 7 : crc << 1));
        }
        return crc;
    }

    // 0 returns gently to centre; 1/2 sharp and 3/4 gentle, opposite directions.
    public static CanFrame Build(byte command, ushort id)
    {
        if (command > 4) throw new ArgumentOutOfRangeException(nameof(command));
        byte[] data = [0xD5, 1, command, (byte)id, (byte)(id >> 8), 0, 0, 0];
        data[7] = Check(data.AsSpan(0, 7));
        return new(CommandId, data);
    }

    // Reject malformed/extended input before it can enable the Start controls.
    public static bool TryStatus(CanFrame frame, out CornerStatus? status)
    {
        status = null;
        byte[] p = frame.Data;
        if (frame.Extended || frame.Id != StatusId || p.Length != 8 || p[0] != 1 ||
            p[3] > 5 || p[4] > 3 || p[6] > 1 || Check(p.AsSpan(0, 7)) != p[7]) return false;
        status = new((ushort)(p[1] | p[2] << 8), p[3], p[4], p[5], p[6] == 1);
        return true;
    }
}
