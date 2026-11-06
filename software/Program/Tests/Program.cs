using DriveShield;
int count = 0;
void Check(bool value, string name) { if (!value) throw new Exception(name); count++; }
var ecu = new EcuSimulator();
CanFrame Req(byte pid) => new(0x7DF, new byte[] { 2, 1, pid, 0, 0, 0, 0, 0 });
byte[] Reply(byte pid) => ecu.Respond(Req(pid), out _)!.Data;
ecu.SetVehicle(new(40, 800, 20, -10));
Check(Convert.ToHexString(Reply(0x0D)) == "03410D2855555555", "speed");
Check(Convert.ToHexString(Reply(0x0C)) == "04410C0C80555555", "rpm");
Check(Reply(4)[3] == 51, "load");
Check(Reply(5)[3] == 30, "negative coolant");
Check(Convert.ToHexString(Reply(0)) == "0641009818000055", "PID bitmap");
foreach (int speed in new[] { 0, 60, 255 }) { ecu.SetVehicle(new(speed, 0, 0, -40)); Check(Reply(13)[3] == speed, "speed boundary"); }
ecu.SetVehicle(new(0, 16383, 100, 215));
Check(Reply(5)[3] == 255 && Reply(4)[3] == 255, "upper limits");
Check(Reply(12)[3] == 255 && Reply(12)[4] == 252, "rpm upper limit");
Check(ecu.Respond(new(0x7DF, new byte[] { 2, 1 }), out _) == null, "short request");
Check(ecu.Respond(new(0x7DF, new byte[] { 3, 1, 13 }), out _) == null, "bad PCI");
Check(ecu.Respond(Req(13) with { Extended = true }, out _) == null, "extended request");
Check(ecu.Respond(Req(13) with { Id = 0x7E0 }, out _) != null, "physical address");
Check(ecu.Respond(Req(0xFF), out _) == null, "unsupported PID");
Check(ecu.Respond(new(0x7DF, new byte[] { 2, 3, 13 }), out _) == null, "Mode 03 with extra application byte rejected");
foreach (string bad in new[] { "", "tFFF0", "t7DF9", "t7DF80201", "t7DF1GG", "TFFFFFFFF0", "t7DF0garbage", "r7DF0" })
    Check(!Slcan.TryParse(bad, out _), "malformed SLCAN: " + bad);
Check(Slcan.TryParse(Slcan.Format(Req(13)), out var parsed) && parsed!.Data.SequenceEqual(Req(13).Data), "round trip");
Check(Slcan.TryParse("t7DF0ABCD", out _), "timestamp suffix");
var reader = new SlcanLineReader(); string? complete = null;
foreach (char c in "t7DF0\r") if (reader.Push(c, out string? line)) complete = line;
Check(complete == "t7DF0", "fragmented stream");
foreach (char c in new string('x', 100) + "\r") if (reader.Push(c, out string? line)) complete = line;
Check(complete == "!overflow", "bounded stream");
foreach (char c in "t7DF0\r") if (reader.Push(c, out string? line)) complete = line;
Check(complete == "t7DF0", "overflow recovery");
Check(reader.Push('\a', out complete) && complete == "!bell", "BELL");
ecu.Responding = false;
Check(ecu.Respond(Req(13), out _) == null, "silent ECU suppresses reply");
ecu.Responding = true;
Check(ecu.Respond(Req(13), out _) != null, "ECU resumes replies");
var log = new DisplayLogBuffer();
log.Add("queued before pause"); log.SetPaused(true);
log.Add("during pause");
Check(log.Drain(100).Count == 0 && log.Skipped == 2, "pause freezes and discards queued/new entries");
log.Clear();
Check(log.IsPaused && log.Skipped == 2, "clear preserves paused state/count");
log.SetPaused(false);
var resumed = log.Drain(100);
Check(resumed.Count == 1 && resumed[0].Contains("2 display entries skipped"), "resume summary only");
log.Add("new live entry");
Check(log.Drain(100).Single() == "new live entry", "new entries after resume");
for (int n = 0; n < 1500; n++) log.Add("entry");
var limited = log.Drain(100);
Check(limited.Count == 100 && limited[0].Contains("500 entries omitted"), "bounded overflow/drain");
log.Clear(); Check(log.Drain(100).Count == 0, "clear pending log");
// Diagnostic state transitions and exact CAN payloads.
CanFrame Service(byte mode) => new(0x7DF, new byte[] { 1, mode, 0, 0, 0, 0, 0, 0 });
string ServiceReply(byte mode) => Convert.ToHexString(ecu.Respond(Service(mode), out _)!.Data);
Check(ServiceReply(3) == "0243005555555555", "no stored codes");
Check(Convert.ToHexString(Reply(1)) == "0641010055000055", "initial MIL off and supported monitors incomplete");
ecu.InjectFault(EcuSimulator.Misfire);
ecu.InjectFault(EcuSimulator.Misfire);
Check(ServiceReply(3) == "0443010300555555", "one CAN DTC with count; duplicate injection idempotent");
Check(Reply(1)[3] == 0x81, "MIL on plus one stored code");
ecu.MarkRepaired(EcuSimulator.Misfire);
Check(ecu.GetDiagnostics().Active.Length == 0 && ecu.GetDiagnostics().Stored.Length == 1, "repair retains history");
Check(Reply(1)[3] == 0x81, "repair retains MIL in this bench model");
ecu.RunFaultCheck();
Check(Reply(1)[4] == 0x05, "manual check completes supported monitors");
Check(ServiceReply(4) == "0144555555555555", "Mode 04 positive response");
Check(ServiceReply(3) == "0243005555555555" && Reply(1)[3] == 0 && Reply(1)[4] == 0x55, "clear resets codes MIL and readiness");
ecu.RunFaultCheck();
Check(ServiceReply(3) == "0243005555555555", "repaired fault does not return");
ecu.InjectFault(EcuSimulator.CoolantCircuitHigh);
ecu.InjectFault(EcuSimulator.Misfire);
Check(ServiceReply(3) == "0643020118030055", "two sorted DTCs fit single frame");
Check(Reply(1)[3] == 0x82, "MIL/count consistent with Mode 03");
ServiceReply(4);
Check(ecu.GetDiagnostics().Active.Length == 2 && ecu.GetDiagnostics().Stored.Length == 0, "clear does not repair conditions");
Check(ServiceReply(3) == "0243005555555555", "polling does not re-inject faults");
ecu.RunFaultCheck();
Check(ServiceReply(3) == "0643020118030055" && Reply(1)[4] == 0x05, "manual check restores active faults and completes monitors");
ecu.Responding = false;
Check(ecu.Respond(Service(4), out _) == null && ecu.GetDiagnostics().Stored.Length == 2, "silent clear has no side effects");
Check(ecu.Respond(Service(3), out _) == null && ecu.Respond(Req(1), out _) == null, "silent suppresses diagnostic reads");
ecu.Responding = true;
foreach (CanFrame invalid in new[] {
    Service(4) with { Id = 0x123 }, Service(4) with { Extended = true },
    new CanFrame(0x7DF, new byte[] { 1 }),
    new CanFrame(0x7DF, new byte[] { 0, 4 }),
    new CanFrame(0x7DF, new byte[] { 2, 4 }),
    new CanFrame(0x7DF, new byte[] { 2, 4, 0 }),
    new CanFrame(0x7DF, new byte[] { 0x10, 4 }),
    new CanFrame(0x7DF, new byte[] { 1, 4, 0, 0, 0, 0, 0, 0, 0 }) })
    Check(ecu.Respond(invalid, out _) == null && ecu.GetDiagnostics().Stored.Length == 2, "invalid clear cannot mutate state");
Check(ecu.Respond(Service(3) with { Id = 0x7E0 }, out _) != null, "physical diagnostic request");
Check(ecu.Respond(new(0x7DF, new byte[] { 1, 3 }), out _) != null, "unpadded valid request");
var copied = ecu.GetDiagnostics(); copied.Stored[0] = 0;
Check(ecu.GetDiagnostics().Stored[0] == EcuSimulator.CoolantCircuitHigh, "snapshot cannot mutate ECU");
bool rejected = false;
try { ecu.InjectFault(0x1234); } catch (ArgumentOutOfRangeException) { rejected = true; }
Check(rejected && ecu.GetDiagnostics().Stored.Length == 2, "unsupported fault rejected without mutation");
rejected = false;
try { Obd.BuildStoredCodes(new ushort[] { 0x0118, 0x0300, 0x0301 }); } catch (ArgumentOutOfRangeException) { rejected = true; }
Check(rejected, "reject more than two codes rather than truncate");
// Concurrent UI actions and serial queries must return internally consistent responses.
Parallel.For(0, 1000, i =>
{
    if (i % 4 == 0) ecu.InjectFault(EcuSimulator.Misfire);
    else if (i % 4 == 1) ecu.MarkRepaired(EcuSimulator.Misfire);
    else if (i % 4 == 2) ecu.Respond(Service(4), out _);
    else ecu.RunFaultCheck();
    byte[] frame = ecu.Respond(Service(3), out _)!.Data;
    if (frame[0] != 2 + 2 * frame[2] || frame[2] > 2)
        throw new Exception("Concurrent diagnostic response inconsistent");
});
Check(true, "concurrent diagnostic operations");
Console.WriteLine($"PASS: {count} protocol checks");
