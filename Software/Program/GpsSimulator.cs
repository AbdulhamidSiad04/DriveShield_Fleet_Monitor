using System.Diagnostics;
using System.Globalization;
using System.IO.Ports;

namespace DriveShield;

public readonly record struct GpsPoint(double Lat, double Lon);

// What the UI shows. Copied out under the lock so the UI never touches live state.
public sealed record GpsView(bool Running, bool HasFix, double Lat, double Lon,
                             double SpeedKmh, double CourseDeg, long SentencesSent, string LastRmc);

/// <summary>
/// Pretends to be the NEO-M8N. Walks a fixed route at whatever speed the ECU sim
/// is currently reporting and writes NMEA RMC + GGA sentences to a USB-UART adapter
/// wired into the STM32's GPS RX pin. 9600 8N1, 1 Hz, same as the real module's defaults.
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

    private const int BaudRate = 9600;
    private const int IntegrateMs = 100;      // position updated 10x per second internally
    private const int SentenceMs = 1000;      // sentences sent once per second like the real module
    private const double AltitudeM = 668.0;   // Edmonton is roughly 668 m above sea level
    private const double GeoidSepM = -17.0;

    private readonly object sync = new();
    private readonly GpsPoint[] route;
    private readonly Func<double> speedKmh;
    private int segment;                 // index of the route point we're driving away from
    private double metresIntoSegment;
    private double currentSpeed;
    private long sent;
    private string lastRmc = "";
    private int noFix;                   // 1 = pretend we lost the satellites
    private CancellationTokenSource? cts;
    private Task? worker;

    public event Action<string>? Log;
    public string Talker { get; set; } = "GN"; // NEO-M8N default (GPS+GLONASS) is GN. Use GP if your parser wants $GPRMC.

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
        cts?.Cancel();
        if (worker != null) { try { await worker; } catch { /* already logged */ } }
        cts?.Dispose(); cts = null; worker = null;
    }

    public GpsView View()
    {
        lock (sync)
        {
            GpsPoint p = PositionLocked();
            return new GpsView(IsRunning, !NoFix, p.Lat, p.Lon, currentSpeed, CourseLocked(), sent, lastRmc);
        }
    }

    private async Task RunAsync(string portName, CancellationToken token)
    {
        try
        {
            using var port = new SerialPort(portName, BaudRate, Parity.None, 8, StopBits.One) { WriteTimeout = 500 };
            port.Open();
            Log?.Invoke($"GPS sim started on {portName} at {BaudRate} baud.");

            var clock = Stopwatch.StartNew();
            long lastTick = 0, lastSentence = -SentenceMs; // send the first pair straight away
            while (!token.IsCancellationRequested)
            {
                long now = clock.ElapsedMilliseconds;
                Advance((now - lastTick) / 1000.0);
                lastTick = now;

                if (now - lastSentence >= SentenceMs)
                {
                    lastSentence = now;
                    var (rmc, gga) = BuildSentences(DateTime.UtcNow);
                    port.Write(rmc + gga);
                    lock (sync) { sent += 2; lastRmc = rmc.TrimEnd(); }
                }
                await Task.Delay(IntegrateMs, token);
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { Log?.Invoke($"GPS sim stopped: {ex.Message}"); return; }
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

    private (string rmc, string gga) BuildSentences(DateTime utc)
    {
        GpsView v = View();
        string time = utc.ToString("HHmmss.ff", CultureInfo.InvariantCulture);
        string date = utc.ToString("ddMMyy", CultureInfo.InvariantCulture);

        if (!v.HasFix)
        {
            // What a real u-blox sends with no satellites: status V, quality 0, empty position.
            return (Nmea($"{Talker}RMC,{time},V,,,,,,,{date},,,N"),
                    Nmea($"{Talker}GGA,{time},,,,,0,00,99.99,,,,,,"));
        }

        string lat = ToNmea(v.Lat, isLat: true), lon = ToNmea(v.Lon, isLat: false);
        string knots = (v.SpeedKmh / 1.852).ToString("0.000", CultureInfo.InvariantCulture);
        string course = v.CourseDeg.ToString("0.00", CultureInfo.InvariantCulture);
        string alt = AltitudeM.ToString("0.0", CultureInfo.InvariantCulture);
        string sep = GeoidSepM.ToString("0.0", CultureInfo.InvariantCulture);

        return (Nmea($"{Talker}RMC,{time},A,{lat},{lon},{knots},{course},{date},,,A"),
                Nmea($"{Talker}GGA,{time},{lat},{lon},1,08,1.00,{alt},M,{sep},M,,"));
    }

    /// <summary>Wraps a body in $...*CS\r\n. Checksum = XOR of every char between $ and *.</summary>
    public static string Nmea(string body)
    {
        byte cs = 0;
        foreach (char c in body) cs ^= (byte)c;
        return $"${body}*{cs:X2}\r\n";
    }

    /// <summary>
    /// Decimal degrees to NMEA "ddmm.mmmmm,N" / "dddmm.mmmmm,W".
    /// 53.5700 becomes 5334.20000,N (53 degrees + 0.57 x 60 = 34.2 minutes).
    /// </summary>
    public static string ToNmea(double degrees, bool isLat)
    {
        double abs = Math.Abs(degrees);
        int deg = (int)abs;
        double min = Math.Round((abs - deg) * 60.0, 5);
        if (min >= 60.0) { deg++; min -= 60.0; } // rounding edge case
        string d = deg.ToString(isLat ? "00" : "000", CultureInfo.InvariantCulture);
        string m = min.ToString("00.00000", CultureInfo.InvariantCulture);
        char hemi = isLat ? (degrees >= 0 ? 'N' : 'S') : (degrees >= 0 ? 'E' : 'W');
        return $"{d}{m},{hemi}";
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
