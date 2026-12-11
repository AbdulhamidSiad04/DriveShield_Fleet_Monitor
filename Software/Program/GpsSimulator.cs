using System;
using System.Diagnostics;
using System.IO.Ports;
using System.Text;

namespace DriveShield;

public readonly record struct GpsPoint(double Lat, double Lon);

// What the UI shows. Copied out under the lock so the UI never touches live state.
public sealed record GpsView(bool Running, bool HasFix, double Lat, double Lon,
                             double SpeedKmh, double CourseDeg, long MessagesSent);

/// <summary>
/// Pretends to be the NEO-M8N the way the DriveShield firmware has it configured:
/// binary UBX NAV-PVT messages at 115200 8N1, once per second. neo_m8_ubx.c only
/// accepts B5 62 01 07 frames with a 92-byte payload, so no NMEA is sent.
/// Walks a fixed route at whatever speed the ECU sim is reporting, so the GPS
/// position and the CAN speed always agree.
/// </summary>
public sealed class GpsSimulator
{
    // Rough loop around NAIT on 118 Ave / 101 St / 111 Ave / 109 St.
    // Coordinates are approximate. To use your own route: right-click a spot in
    // Google Maps, click the coordinates to copy them, and paste them here in order.
    public static readonly GpsPoint[] NaitLoop =
    [
        new(53.5700, -113.5115),
        new(53.5700, -113.4940),
        new(53.5590, -113.4940),
        new(53.5590, -113.5115),
    ];

    private const int BaudRate = 115200;      // neo_m8_ubx.c sets the USART for 115200
    private const int IntegrateMs = 100;      // position updated 10x per second internally
    private const int MessageMs = 1000;       // one NAV-PVT per second; firmware treats >2.5 s as stale
    private const double AltitudeM = 668.0;  // Edmonton is roughly 668 m above sea level
    private const double GeoidSepM = -17.0;   // ellipsoid height = MSL height + geoid separation

    private readonly object sync = new();
    private readonly GpsPoint[] route;
    private readonly Func<double> speedKmh;
    private int segment;                 // index of the route point we're driving away from
    private double metresIntoSegment;
    private double currentSpeed;
    private long sent;
    private int noFix;                   // 1 = pretend we lost the satellites
    private CancellationTokenSource? cts;
    private Task? worker;

    // Only the GPS worker writes to the port. One pending user command is enough.
    private bool portReady;
    private char? pendingCommand;
    public bool CanSendCommand { get { lock (sync) return portReady && pendingCommand == null; } }

    public bool TrySendCommand(char command)
    {
        command = char.ToUpperInvariant(command);
        if (command is not ('E' or 'S' or 'R')) return false;
        lock (sync)
        {
            if (!portReady || pendingCommand != null) return false;
            pendingCommand = command;
            return true;
        }
    }

    private static byte[] BuildCommand(char command)
    {
        byte[] packet = [0xB5, 0x62, 0xF0, 0x01, 5, 0, (byte)'D', (byte)'S',
                         (byte)'C', (byte)'1', (byte)command, 0, 0];
        SetChecksum(packet);
        return packet;
    }

    public event Action<string>? Log;

    public GpsSimulator(Func<double> speedSourceKmh, GpsPoint[]? routePoints = null)
    {
        speedKmh = speedSourceKmh;
        route = routePoints ?? NaitLoop;
        if (route.Length < 2) throw new ArgumentException("Route needs at least two points.");
    }

    public bool IsRunning => worker is { IsCompleted: false };

    public bool NoFix
    {
        get => Volatile.Read(ref noFix) != 0;
        set => Volatile.Write(ref noFix, value ? 1 : 0);
    }

    public void ResetToStart()
    {
        lock (sync) { segment = 0; metresIntoSegment = 0; }
    }

    public void Start(string portName)
    {
        if (IsRunning) return;
        cts = new CancellationTokenSource();
        worker = Task.Run(() => RunAsync(portName, cts.Token));
    }

    public async Task StopAsync()
    {
        lock (sync) { portReady = false; pendingCommand = null; }
        cts?.Cancel();
        if (worker != null) { try { await worker; } catch { /* already logged */ } }
        cts?.Dispose(); cts = null; worker = null;
    }

    public GpsView View()
    {
        lock (sync)
        {
            GpsPoint p = PositionLocked();
            return new GpsView(IsRunning, !NoFix, p.Lat, p.Lon, currentSpeed, CourseLocked(), sent);
        }
    }

    private async Task RunAsync(string portName, CancellationToken token)
    {
        try
        {
            using var port = new SerialPort(portName, BaudRate, Parity.None, 8, StopBits.One) { WriteTimeout = 500 };
            port.Open();
            lock (sync) portReady = !token.IsCancellationRequested;
            Log?.Invoke($"GPS sim started on {portName}: UBX NAV-PVT, {BaudRate} baud, 1 Hz.");
            
            // The ST-LINK return channel carries USART2 text from the board.
            var debugLine = new StringBuilder(192);
            bool discardLine = false;
            var debugBytes = new byte[2048];
            var clock = Stopwatch.StartNew();
            long lastTick = 0, lastMessage = -MessageMs; // send the first one straight away
            while (!token.IsCancellationRequested)
            {
                long now = clock.ElapsedMilliseconds;
                Advance((now - lastTick) / 1000.0);
                lastTick = now;

                if (now - lastMessage >= MessageMs)
                {
                    lastMessage = now;
                    byte[] frame = BuildNavPvt(DateTime.UtcNow);
                    port.Write(frame, 0, frame.Length);
                    lock (sync) { sent++; }
                }

                char? command;
                lock (sync) { command = pendingCommand; pendingCommand = null; }
                if (command is char key && !token.IsCancellationRequested)
                {
                    byte[] packet = BuildCommand(key);
                    port.Write(packet, 0, packet.Length);
                    Log?.Invoke($"[PC] Sent {key} to the STM32.");
                }

                int available = Math.Min(port.BytesToRead, debugBytes.Length);
                if (available > 0)
                {
                    int count = port.Read(debugBytes, 0, available);
                    for (int i = 0; i < count; ++i)
                    {
                        byte ch = debugBytes[i];
                        if (ch == '\n')
                        {
                            if (!discardLine && debugLine.Length > 0)
                                Log?.Invoke($"[STM32] {debugLine}");
                            debugLine.Clear();
                            discardLine = false;
                        }
                        else if (ch != '\r' && !discardLine)
                        {
                            if (ch < 32 || ch > 126 || debugLine.Length >= 256)
                                discardLine = true;
                            else
                                debugLine.Append((char)ch);
                        }
                    }
                }
                await Task.Delay(IntegrateMs, token);
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { Log?.Invoke($"GPS sim stopped: {ex.Message}"); return; }
        finally
        {
            lock (sync) { portReady = false; pendingCommand = null; }
        }
        Log?.Invoke("GPS sim stopped.");
    }

    // Move along the route by (speed x time). Wraps back to the first point at the end.
    private void Advance(double seconds)
    {
        double kmh = Math.Max(0, speedKmh());
        lock (sync)
        {
            currentSpeed = kmh;
            double metres = kmh / 3.6 * seconds;
            while (metres > 0)
            {
                double left = SegmentLength(segment) - metresIntoSegment;
                if (metres < left) { metresIntoSegment += metres; break; }
                metres -= left;
                metresIntoSegment = 0;
                segment = (segment + 1) % route.Length;
            }
        }
    }

    /// <summary>
    /// One UBX NAV-PVT frame: B5 62 | 01 07 | 5C 00 | 92-byte payload | CK_A CK_B.
    /// The firmware accepts a position when flags bit0 (gnssFixOK) is set, fixType
    /// is 2..4 and lat/lon are in range; it accepts the time when valid&amp;7 == 7.
    /// </summary>
    public byte[] BuildNavPvt(DateTime utc)
    {
        GpsView v = View();
        byte[] p = new byte[92];
        using var w = new BinaryWriter(new MemoryStream(p)); // little-endian, same as UBX

        // GPS time of week in ms (GPS time runs 18 s ahead of UTC).
        DateTime gps = utc.AddSeconds(18);
        uint iTow = (uint)((((long)gps.DayOfWeek * 86400L + (long)gps.TimeOfDay.TotalSeconds) * 1000L
                            + gps.Millisecond) % 604800000L);
        w.Write(iTow);                            // 0  iTOW (ms)
        w.Write((ushort)utc.Year);                // 4  year
        w.Write((byte)utc.Month);                 // 6  month
        w.Write((byte)utc.Day);                   // 7  day
        w.Write((byte)utc.Hour);                  // 8  hour
        w.Write((byte)utc.Minute);                // 9  min
        w.Write((byte)utc.Second);                // 10 sec
        w.Write((byte)(v.HasFix ? 0x07 : 0x00));  // 11 valid: date + time + fully resolved
        w.Write(20U);                             // 12 tAcc (ns)
        w.Write(utc.Millisecond * 1_000_000);     // 16 nano (ns)

        if (v.HasFix)
        {
            double speedMs = v.SpeedKmh / 3.6;
            double rad = v.CourseDeg * Math.PI / 180;
            w.Write((byte)3);                     // 20 fixType: 3D
            w.Write((byte)0x01);                  // 21 flags: gnssFixOK
            w.Write((byte)0xE0);                  // 22 flags2: date/time confirmed
            w.Write((byte)8);                     // 23 numSV
            w.Write((int)Math.Round(v.Lon * 1e7));                    // 24 lon (1e-7 deg)
            w.Write((int)Math.Round(v.Lat * 1e7));                    // 28 lat (1e-7 deg)
            w.Write((int)((AltitudeM + GeoidSepM) * 1000));           // 32 height (mm)
            w.Write((int)(AltitudeM * 1000));                         // 36 hMSL (mm)
            w.Write(2500U);                                           // 40 hAcc (mm)
            w.Write(4000U);                                           // 44 vAcc (mm)
            w.Write((int)Math.Round(speedMs * Math.Cos(rad) * 1000)); // 48 velN (mm/s)
            w.Write((int)Math.Round(speedMs * Math.Sin(rad) * 1000)); // 52 velE (mm/s)
            w.Write(0);                                               // 56 velD (mm/s)
            w.Write((int)Math.Round(speedMs * 1000));                 // 60 gSpeed (mm/s)
            w.Write((int)Math.Round(v.CourseDeg * 1e5));              // 64 headMot (1e-5 deg)
            w.Write(300U);                                            // 68 sAcc (mm/s)
            w.Write(50000U);                                          // 72 headAcc (1e-5 deg)
            w.Write((ushort)150);                                     // 76 pDOP (0.01)
        }
        else
        {
            // What a real u-blox reports with no satellites: no fix, no position.
            w.Write((byte)0);                     // 20 fixType: none
            w.Write((byte)0);                     // 21 flags
            w.Write((byte)0);                     // 22 flags2
            w.Write((byte)0);                     // 23 numSV
            for (int i = 0; i < 4; i++) w.Write(0);      // 24..39 lon, lat, height, hMSL
            w.Write(uint.MaxValue);               // 40 hAcc (unknown)
            w.Write(uint.MaxValue);               // 44 vAcc
            for (int i = 0; i < 5; i++) w.Write(0);      // 48..67 velN, velE, velD, gSpeed, headMot
            w.Write(uint.MaxValue);               // 68 sAcc
            w.Write(uint.MaxValue);               // 72 headAcc
            w.Write((ushort)9999);                // 76 pDOP
        }
        // 78..91: flags3, reserved, headVeh, magDec, magAcc stay zero.

        byte[] frame = new byte[100];
        frame[0] = 0xB5; frame[1] = 0x62;         // sync
        frame[2] = 0x01; frame[3] = 0x07;         // class NAV, id PVT
        frame[4] = 92; frame[5] = 0;            // payload length
        Array.Copy(p, 0, frame, 6, 92);
        SetChecksum(frame);
        return frame;
    }

    private static void SetChecksum(byte[] packet)
    {
        byte a = 0, b = 0;
        for (int i = 2; i < packet.Length - 2; i++)
        {
            a = unchecked((byte)(a + packet[i]));
            b = unchecked((byte)(b + a));
        }
        packet[^2] = a;
        packet[^1] = b;
    }

    private GpsPoint PositionLocked()
    {
        GpsPoint a = route[segment], b = route[(segment + 1) % route.Length];
        double len = SegmentLength(segment);
        double t = len <= 0 ? 0 : metresIntoSegment / len;
        // Straight-line interpolation is fine over a few hundred metres.
        return new(a.Lat + (b.Lat - a.Lat) * t, a.Lon + (b.Lon - a.Lon) * t);
    }

    private double CourseLocked()
    {
        GpsPoint a = route[segment], b = route[(segment + 1) % route.Length];
        double lat1 = a.Lat * Math.PI / 180, lat2 = b.Lat * Math.PI / 180;
        double dLon = (b.Lon - a.Lon) * Math.PI / 180;
        double y = Math.Sin(dLon) * Math.Cos(lat2);
        double x = Math.Cos(lat1) * Math.Sin(lat2) - Math.Sin(lat1) * Math.Cos(lat2) * Math.Cos(dLon);
        return (Math.Atan2(y, x) * 180 / Math.PI + 360) % 360; // 0 = north, 90 = east
    }

    private double SegmentLength(int i) => Haversine(route[i], route[(i + 1) % route.Length]);

    private static double Haversine(GpsPoint a, GpsPoint b)
    {
        const double R = 6371000;
        double dLat = (b.Lat - a.Lat) * Math.PI / 180, dLon = (b.Lon - a.Lon) * Math.PI / 180;
        double h = Math.Sin(dLat / 2) * Math.Sin(dLat / 2) +
                   Math.Cos(a.Lat * Math.PI / 180) * Math.Cos(b.Lat * Math.PI / 180) *
                   Math.Sin(dLon / 2) * Math.Sin(dLon / 2);
        return 2 * R * Math.Asin(Math.Sqrt(h));
    }
}