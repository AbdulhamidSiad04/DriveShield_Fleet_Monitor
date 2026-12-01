using System.Diagnostics;

namespace DriveShield;

public readonly record struct DiagnosticSnapshot(ushort[] Active, ushort[] Stored, bool MonitorsComplete)
{
    public bool MilOn => Stored.Length != 0;
}

// Deterministic bench model: injection represents an already-confirmed failure.
// Two supported faults keep every response within a classical CAN single frame.
public sealed class EcuSimulator
{
    public const ushort Misfire = 0x0300;
    public const ushort CoolantCircuitHigh = 0x0118;
    private readonly object sync = new();
    private readonly SortedSet<ushort> active = new();
    private readonly SortedSet<ushort> stored = new();
    private bool monitorsComplete;
    private int responding = 1;

    private SpeedScenario? speedScenario;
    private readonly Stopwatch scenarioClock = new();

    public void StartSpeedScenario(SpeedScenario scenario)
    {
        ArgumentNullException.ThrowIfNull(scenario);

        lock (sync)
        {
            speedScenario = scenario;
            scenarioClock.Restart();
        }
    }

    public void StopSpeedScenario()
    {
        lock (sync)
        {
            speedScenario = null;
            scenarioClock.Reset();
        }
    }

    /// <summary>
    /// The speed the simulated car is "really" doing right now: the scenario's speed if one is
    /// running, otherwise the manual speed box. The GPS sim drives along its route at this speed
    /// so the map position always agrees with the CAN speed the STM32 sees.
    /// </summary>
    public double CurrentTrueSpeedKmh()
    {
        lock (sync)
        {
            return speedScenario != null
                ? speedScenario.TrueSpeedAt(scenarioClock.ElapsedMilliseconds)
                : vehicle.SpeedKmh;
        }
    }

    public bool Responding
    {
        get => Volatile.Read(ref responding) != 0;
        set => Volatile.Write(ref responding, value ? 1 : 0);
    }
    private VehicleSnapshot vehicle = new(0, 800, 20, 90);
    public void SetVehicle(VehicleSnapshot value) { lock (sync) vehicle = value; }
    public DiagnosticSnapshot GetDiagnostics()
    {
        lock (sync) return new(active.ToArray(), stored.ToArray(), monitorsComplete);
    }
    private static void ValidateFault(ushort code)
    {
        if (code != Misfire && code != CoolantCircuitHigh)
            throw new ArgumentOutOfRangeException(nameof(code), "Only P0300 and P0118 are supported in this milestone.");
    }
    public void InjectFault(ushort code)
    {
        ValidateFault(code);
        lock (sync) { active.Add(code); stored.Add(code); }
    }
    public void MarkRepaired(ushort code)
    {
        ValidateFault(code);
        lock (sync) active.Remove(code); // History and MIL are retained until Mode 04.
    }
    public void RunFaultCheck()
    {
        lock (sync)
        {
            stored.UnionWith(active);
            monitorsComplete = true; // Complete means executed, not necessarily passed.
        }
    }
    public CanFrame? Respond(CanFrame request, out string detail)
    {
        if (!Responding) { detail = "SILENT: OBD reply suppressed"; return null; }
        detail = "ignored: malformed or unsupported single-frame OBD request";
        if (request.Extended || (request.Id != 0x7DF && request.Id != 0x7E0)
            || request.Data.Length < 2 || request.Data.Length > 8) return null;
        byte length = request.Data[0];
        if (length < 1 || length > 7 || length + 1 > request.Data.Length) return null;
        lock (sync)
        {
            // A silent ECU must not execute a clear request either.
            if (!Responding) { detail = "SILENT: OBD request suppressed"; return null; }
            byte[]? bytes;
            switch (request.Data[1])
            {
                case 0x01 when length == 2:
                    if (request.Data[2] == 0x01)
                    {
                        bytes = Obd.BuildMonitorStatus(stored.Count, monitorsComplete);
                        detail = $"MIL {(stored.Count > 0 ? "ON" : "OFF")}, stored DTCs: {stored.Count}, monitors {(monitorsComplete ? "complete" : "incomplete")}";
                    }
                    else
                    {
                        VehicleSnapshot responseVehicle = vehicle;

                        //Scenario timing is read only for a speed request.
                        bool scenarioSpeedReply = request.Data[2] == Obd.PidSpeed &&
                                                  speedScenario != null;

                        long elapsedMs = 0;
                        long measuredAtMs = 0;
                        double trueSpeed = 0;

                        if (scenarioSpeedReply)
                        {
                            SpeedScenario scenario = speedScenario!; //This overrides the compiler's safety check.

                            elapsedMs = scenarioClock.ElapsedMilliseconds;
                            measuredAtMs = scenario.MeasurementTimeAt(elapsedMs);
                            trueSpeed = scenario.TrueSpeedAt(elapsedMs);

                            responseVehicle = vehicle with
                            {
                                SpeedKmh = scenario.ReportedSpeedAt(elapsedMs)
                            };
                        }

                        bytes = Obd.BuildReply(request.Data[2], responseVehicle, out detail);

                        if (scenarioSpeedReply)
                        {
                            detail +=
                                $" | scenario={speedScenario!.Name}" +
                                $" t={elapsedMs}ms" +
                                $" true={trueSpeed:F2}km/h" +
                                $" measuredAt={measuredAtMs}ms";
                        }
                    }
                    break;
                case 0x03 when length == 1:
                    bytes = Obd.BuildStoredCodes(stored.ToArray());
                    detail = "stored DTCs: " + (stored.Count == 0 ? "none" : string.Join(", ", stored.Select(Obd.FormatDtc)));
                    break;
                case 0x04 when length == 1:
                    stored.Clear();
                    monitorsComplete = false;
                    bytes = Obd.SingleFrame(0x44);
                    detail = $"diagnostics cleared; {active.Count} underlying fault(s) remain. Run fault check to re-evaluate.";
                    break;
                default: return null;
            }
            if (bytes == null) { detail = "ignored: unsupported PID"; return null; }
            return new CanFrame(Obd.ResponseId, bytes);
        }
    }
}
