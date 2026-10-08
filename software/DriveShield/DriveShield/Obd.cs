// Obd.cs  -  the "protocol" part of the ECU simulator.
//
//   Slcan  : turns slcan text lines into CAN frames and back
//            "t7DF802010D0000000000"  becomes ID 0x7DF, data 02 01 0D 00 00 00 00 00
//
//   Obd    : decides what a real engine ECU would answer for each PID
//            (encoding math as the research table)
//
// Keeping this separate from Form1 means the form only deals with buttons,
// boxes and the serial port, and this file only deals with bytes.

using System.Globalization;

namespace DriveShield
{
    /// <summary>
    ///One CAN frame: an ID and up to 8 data bytes.
    ///Recond C# verison of string in C just a short cut way for a small
    ///class that holds data. and does all the constructor work for free
    ///Ex Id= 0x7DF the STM32's request ID and Data = [02 01 0D 00 00 00 00 00] it's mode 01 asking for 
    ///speed. req.Data[2] the 0x0D which is the PID
    /// </summary>
    /// <param name="Id"></param>
    /// <param name="Data"></param>
    public record CanFrame(int Id, byte[] Data);

    /// <summary>
    /// A frozen copy of the car's numbers at one moment.
    /// The serial thread takes one of these, so it never reads half-updated values.
    /// ex SpeedKmh: 27, Rpm: 1300, LoadPct: 20, CoolantC: 90 use case car.SpeedKmh =27 and car.Rpm =1300
    /// Readonly once made nothing can change it.
    /// just like CanFrame its reconrd but this time it's calue type it gets copied when passed around.
    /// The purpose for it is since there are two threads touching the car numbers, 
    /// the UI thread where I change the speed,rpm.., and the serial thread which builds a reply. 
    /// so the serial thread takes a snapshot under a lock then works from the copy the snapped shot. 
    /// If I move the speed halfway while it's building tge reply it doesnt matter becuase the reply 
    /// is build from the frozen copy that's the idea of it.
    /// </summary>
    public readonly record struct VehicleSnapshot(int SpeedKmh, int Rpm, int LoadPct, int CoolantC);

    /// <summary>
    /// Translates the text
    /// </summary>
    public static class Slcan
    {
        // Standard frame:  t III L DD DD DD ...
        //                  │  │  │  └─ data, 2 hex chars per byte
        //                  │  │  └─ length, ONE hex digit (0-8)
        //                  │  └─ 11-bit ID, 3 hex chars
        //                  └─ 't' = standard frame
        //
        // Extended frame:  T IIIIIIII L DD ...   (29-bit ID, 8 hex chars)
        // We don't use extended frames, but we parse them so they show up in the log.

        /// <summary>
        /// Try to turn one slcan line into a CanFrame.
        /// Returns false if the line isn't a frame (e.g. a command reply).
        /// </summary>
        public static bool TryParse(string line, out CanFrame? frame)
        {
            //assumes failure first, and out value must always be set before returning so will set it to null first
            //empty line -- not a frame returns false
            frame = null;
            if (line.Length == 0)
                return false;

            int idChars;
            if (line[0] == 't')
                idChars = 3;             // standard 11-bit ID what we will use most of the time

            else if (line[0] == 'T')
                idChars = 8;             // extended 29-bit ID just incase it shows it will atleast get logged

            else
                return false;           // anything else like z or some other text then it wisnt frame and returns false too

            //works out where the length digit sits for t frames. 1
            int dlcPos = 1 + idChars;               // where the length digit sits
            if (line.Length < dlcPos + 1)
                return false;

            // ID: hex text --- number
            //looks at the 3 chars starting at position 1
            //AsSpan is the fastest way to look at part of a string without
            //copying iyt and read it as a substring
            //NumberStyles.HexNumber, to treat it ad hex so "7DF" becomes 0x7DF
            //and the result lands in the new variable id and if didn't work its bad id so it returns false
            if (!int.TryParse(line.AsSpan(1, idChars), NumberStyles.HexNumber,
                              CultureInfo.InvariantCulture, out int id))
                return false;

            // Length: one hex digit, must be 0..8 for classic CAN
            //Reads the length character the '8' anything else is garbage
            int dlc = HexDigit(line[dlcPos]);
            if (dlc < 0 || dlc > 8)
                return false;

            // Make sure the line is long enough to hold all the data bytes.
            // (Anything after that, like an optional timestamp, is ignored.)
            //Data starts rightr after the length digit at position 5.
            //each byte is 2 hex characters so 8 bytes = 16 characters.
            //so the line must be atleastr 5+16=21 and my original
            //line is t7DF802010D0000000000 = 21 characters
            int dataPos = dlcPos + 1;
            if (line.Length < dataPos + dlc * 2) 
                return false;

            //makes arry of 8 bytes iterates and then takes 2 charcaters at a time
            //and turn each pair into a byte. like: 02 chacrters tokem = 0x02 length
            //of requests. 01=0x01mode 01,0D = 0x)D PID speed,00.... padding
            var data = new byte[dlc];
            for (int i = 0; i < dlc; i++)
            {
                if (!byte.TryParse(line.AsSpan(dataPos + i * 2, 2), NumberStyles.HexNumber,
                                   CultureInfo.InvariantCulture, out data[i]))
                    return false;
            }

            frame = new CanFrame(id, data);
            return true;
        }

        /// <summary>
        /// Turn a standard-ID frame into slcan text, WITHOUT the trailing \r.
        /// ID 0x7E8, data 03 41 0D 2A 55 55 55 55  ->  "t7E8803410D2A55555555"
        /// </summary>
        public static string Format(CanFrame frame)
        {
            return $"t{frame.Id:X3}{frame.Data.Length:X1}{Convert.ToHexString(frame.Data)}";
        }

        /// <summary>'0'-'9','A'-'F','a'-'f' -> 0..15, anything else -> -1</summary>
        private static int HexDigit(char c)
        {
            if (c >= '0' && c <= '9') 
                return c - '0';
            if (c >= 'A' && c <= 'F') 
                return c - 'A' + 10;
            if (c >= 'a' && c <= 'f') 
                return c - 'a' + 10;
            return -1;
        }
    }

    // OBD-II MODE 01 ANSWERS
    public static class Obd
    {
        public const int RequestId = 0x7DF;   // STM32 asks on this (broadcast request)
        public const int ResponseId = 0x7E8;  // we answer on this (ECU #1). STM32 filter only accepts this.
        public const byte PadByte = 0x55;     // unused bytes in an 8-byte frame

        public const byte PidLoad = 0x04;     // engine load %   (firmware still asks for it)
        public const byte PidCoolant = 0x05;  // coolant temp C
        public const byte PidRpm = 0x0C;      // engine RPM
        public const byte PidSpeed = 0x0D;    // vehicle speed km/h

        /// <summary>Human-readable PID name for the log.</summary>
        public static string PidName(byte pid) => pid switch
        {
            PidLoad => "load",
            PidCoolant => "coolant",
            PidRpm => "rpm",
            PidSpeed => "speed",
            _ => "unknown",
        };

        /// <summary>
        /// Build the 8 data bytes a real ECU would send back for this PID.
        ///
        /// Mode 01 reply layout:
        ///   byte 0 : how many meaningful bytes follow (not counting itself)
        ///   byte 1 : 0x41 = "reply to mode 01" (request mode + 0x40)
        ///   byte 2 : the PID being answered
        ///   byte 3+: the value (A, or A and B)
        ///   rest   : padding (0x55)
        ///
        /// Returns null for PIDs we don't support. A real ECU just stays quiet then.
        /// 'text' is a plain-English version for the log, e.g. "speed = 42 km/h".
        /// </summary>
        public static byte[]? BuildReply(byte pid, VehicleSnapshot car, out string text)
        {
            byte[] reply;

            switch (pid)
            {
                case PidSpeed:
                    {
                        // Speed: 1 byte, straight km/h, no scaling. (0-255)
                        int speed = Math.Clamp(car.SpeedKmh, 0, 255);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)speed };
                        text = $"speed = {speed} km/h";
                        break;
                    }
                case PidRpm:
                    {
                        // RPM: 2 bytes. Standard decode is RPM = (256*A + B) / 4,
                        // so to ENCODE we go backwards: raw = rpm * 4, then split into
                        // high byte (A) and low byte (B).
                        // Example: 800 rpm -> 3200 = 0x0C80 -> A = 0x0C, B = 0x80
                        int rpm = Math.Clamp(car.Rpm, 0, 16383);
                        int raw = rpm * 4;
                        reply = new byte[] { 0x04, 0x41, pid, (byte)(raw >> 8), (byte)(raw & 0xFF) };
                        text = $"rpm = {rpm}";
                        break;
                    }
                case PidLoad:
                    {
                        // Load: decode is A * 100 / 255, so encode A = load * 255 / 100.
                        // Example: 20 % -> 51 = 0x33
                        int load = Math.Clamp(car.LoadPct, 0, 100);
                        int a = (int)Math.Round(load * 255 / 100.0);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)a };
                        text = $"load = {load} %";
                        break;
                    }
                case PidCoolant:
                    {
                        // Coolant: decode is A - 40, so encode A = temp + 40.
                        // The +40 offset lets one unsigned byte cover -40 to 215 C.
                        // Example: 90 C -> 130 = 0x82
                        int temp = Math.Clamp(car.CoolantC, -40, 215);
                        reply = new byte[] { 0x03, 0x41, pid, (byte)(temp + 40) };
                        text = $"coolant = {temp} C";
                        break;
                    }
                default:
                    text = "";
                    return null;
            }

            // Pad out to 8 bytes with 0x55.
            byte[] full = new byte[8];
            Array.Fill(full, PadByte);
            Array.Copy(reply, full, reply.Length);
            return full;
        }
    }
}