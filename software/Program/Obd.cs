namespace DriveShield
{
    public static class Obd
    {
        public const int RequestId = 0x7DF;
        public const int ResponseId = 0x7E8;
        public const byte PadByte = 0x55;

        public const byte PidLoad = 0x04;
        public const byte PidCoolant = 0x05;
        public const byte PidRpm = 0x0C;
        public const byte PidSpeed = 0x0D;

        public static string PidName(byte pid) => pid switch
        {
            0x00 => "supported PIDs",
            PidLoad => "load",
            PidCoolant => "coolant",
            PidRpm => "rpm",
            PidSpeed => "speed",
            _ => "unknown",
        };

        public static string FormatDtc(ushort code) => $"P{code:X4}";

        public static byte[] SingleFrame(params byte[] payload)
        {
            if (payload.Length < 1 || payload.Length > 7)
                throw new ArgumentOutOfRangeException(nameof(payload));
            byte[] frame = new byte[8];
            Array.Fill(frame, PadByte);
            frame[0] = (byte)payload.Length;
            Array.Copy(payload, 0, frame, 1, payload.Length);
            return frame;
        }

        public static byte[] BuildMonitorStatus(int count, bool complete)
        {
            if (count < 0 || count > 2) throw new ArgumentOutOfRangeException(nameof(count));
            // Spark ignition; misfire and comprehensive components supported.
            // B bits 0/2 = supported; bits 4/6 = incomplete. No other monitors advertised.
            byte a = (byte)(count | (count > 0 ? 0x80 : 0));
            return SingleFrame(0x41, 0x01, a, complete ? (byte)0x05 : (byte)0x55, 0, 0);
        }

        public static byte[] BuildStoredCodes(ushort[] codes)
        {
            if (codes.Length > 2) throw new ArgumentOutOfRangeException(nameof(codes), "ISO-TP multi-frame is not implemented.");
            // ISO 15765-4 Mode 03 includes a DTC count after service 43.
            var payload = new List<byte> { 0x43, (byte)codes.Length };
            foreach (ushort code in codes) { payload.Add((byte)(code >> 8)); payload.Add((byte)code); }
            return SingleFrame(payload.ToArray());
        }

        public static byte[]? BuildReply(byte pid, VehicleSnapshot car, out string text)
        {
            byte[] reply;

            switch (pid)
            {
                case 0x00:
                    reply = new byte[] { 0x06, 0x41, 0x00, 0x98, 0x18, 0x00, 0x00 };
                    text = "supported PIDs: 01, 04, 05, 0C, 0D";
                    break;
                case PidSpeed:
                    {
                        int speed = Math.Clamp(car.SpeedKmh, 0, 255);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)speed };
                        text = $"speed = {speed} km/h";
                        break;
                    }
                case PidRpm:
                    {
                        int rpm = Math.Clamp(car.Rpm, 0, 16383);
                        int raw = rpm * 4;
                        reply = new byte[] { 0x04, 0x41, pid, (byte)(raw >> 8), (byte)(raw & 0xFF) };
                        text = $"rpm = {rpm}";
                        break;
                    }
                case PidLoad:
                    {
                        int load = Math.Clamp(car.LoadPct, 0, 100);
                        int a = (int)Math.Round(load * 255 / 100.0);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)a };
                        text = $"load = {load} %";
                        break;
                    }
                case PidCoolant:
                    {
                        int temp = Math.Clamp(car.CoolantC, -40, 215);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)(temp + 40) };
                        text = $"coolant = {temp} C";
                        break;
                    }
                default:
                    text = "";
                    return null;
            }

            byte[] full = new byte[8];
            Array.Fill(full, PadByte);
            Array.Copy(reply, full, reply.Length);
            return full;
        }
    }
}