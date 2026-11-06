using System.Diagnostics;
using System.IO.Ports;
namespace DriveShield;

// The worker alone opens, reads, writes and disposes the port. UI only cancels/awaits.
public sealed class SlcanConnection
{
    public event Action<string>? StatusChanged;
    public event Action<string>? Log;
    public event Action? RequestSeen;
    public event Action? ReplySubmitted;
    private readonly EcuSimulator ecu;
    public SlcanConnection(EcuSimulator ecu) => this.ecu = ecu;

    public Task RunAsync(string portName, CancellationToken token) => Task.Run(() => Run(portName, token));
    private void Run(string portName, CancellationToken token)
    {
        using var port = new SerialPort(portName, 115200) { ReadTimeout = 50, WriteTimeout = 500 };
        var reader = new SlcanLineReader();
        try
        {
            StatusChanged?.Invoke("Connecting");
            token.ThrowIfCancellationRequested();
            port.Open();
            port.DiscardInBuffer();
            Command(port, reader, "C", true, token);
            Command(port, reader, "S6", false, token);
            Command(port, reader, "O", false, token);
            StatusChanged?.Invoke("Connected");
            Log?.Invoke($"CAN open: {portName}, 500 kbit/s. Counters measure frames seen and serial submissions.");
            while (!token.IsCancellationRequested)
            {
                string? line = ReadLine(port, reader);
                if (line == null || line.Length == 0 || line == "z" || line == "Z") continue;
                if (line == "!bell") throw new IOException("Adapter rejected a frame/command (BELL).");
                if (!Slcan.TryParse(line, out var frame) || frame == null)
                { Log?.Invoke($"Rejected serial input: {line}"); continue; }
                if (frame.Extended || (frame.Id != 0x7DF && frame.Id != 0x7E0)) continue;
                RequestSeen?.Invoke();
                Log?.Invoke($"REQ {frame.Id:X3} {Convert.ToHexString(frame.Data)}");
                var reply = ecu.Respond(frame, out string detail);
                if (reply == null) { Log?.Invoke(detail); continue; }
                token.ThrowIfCancellationRequested();
                if (!ecu.Responding) { Log?.Invoke("SILENT: OBD reply suppressed before submission"); continue; }
                port.Write(Slcan.Format(reply) + "\r");
                ReplySubmitted?.Invoke();
                Log?.Invoke($"TX  {reply.Id:X3} {Convert.ToHexString(reply.Data)} | {detail}");
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception ex) { Log?.Invoke($"Connection error: {ex.Message}"); }
        finally
        {
            try { if (port.IsOpen) port.Write("C\r"); }
            catch (Exception ex) { Log?.Invoke($"Close command failed: {ex.Message}"); }
            try { if (port.IsOpen) port.Close(); }
            catch (Exception ex) { Log?.Invoke($"Port close failed: {ex.Message}"); }
            StatusChanged?.Invoke("Disconnected");
        }
    }
    private void Command(SerialPort port, SlcanLineReader reader, string command, bool allowBell, CancellationToken token)
    {
        port.Write(command + "\r");
        var elapsed = Stopwatch.StartNew();
        while (elapsed.ElapsedMilliseconds < 1500)
        {
            token.ThrowIfCancellationRequested();
            string? line = ReadLine(port, reader);
            if (line == null) continue;
            if (line == "") return;
            if (line == "!bell")
            {
                if (allowBell) { Log?.Invoke("Initial C rejected; continuing with bitrate configuration."); return; }
                throw new IOException($"Adapter rejected {command}.");
            }
            // Frames seen during initialization are intentionally not answered.
        }
        if (command == "C" && allowBell)
        {
            Log?.Invoke("Initial C received no acknowledgement; trying bitrate configuration.");
            return;
        }
        throw new TimeoutException($"No acknowledgement for {command}; CAN state unconfirmed.");
    }
    private static string? ReadLine(SerialPort port, SlcanLineReader reader)
    {
        // Bounded work even if a damaged device streams without delimiters.
        for (int i = 0; i < 128; i++)
        {
            try { if (reader.Push((char)port.ReadChar(), out string? line)) return line; }
            catch (TimeoutException) { return null; }
        }
        return null;
    }
}
