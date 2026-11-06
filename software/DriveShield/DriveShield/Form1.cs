// =============================================================================
// Form1.cs  -  the BEHAVIOUR of the window: serial port, ECU replies, logging.
//
// How one request flows through this file:
//
//   1. STM32 sends "speed?" on CAN 0x7DF
//   2. Canable turns it into text "t7DF802010D0000000000\r" on COM11
//   3. Port_DataReceived fires (BACKGROUND thread), collects text into lines
//   4. HandleLine parses the line -> it's 0x7DF, mode 01, PID 0D
//   5. We copy the car's current numbers (TakeSnapshot)
//   6. Obd.BuildReply makes the bytes, Slcan.Format makes the text
//   7. We write "t7E8803410D2A55555555\r" back to COM11
//   8. Canable puts it on the bus, STM32 decodes it, SEGGER prints 42
//   9. Log() hands REQ/RESP lines to the UI thread to show in the log box
//
// THE ONE RULE: the background thread (steps 3-9) must never touch a control
// (label, textbox...) directly. It always goes through BeginInvoke, which asks
// the UI thread to do it. That's what Log() and ShowCounters() are for.
// =============================================================================

using System.IO.Ports;
using System.Security.Cryptography;
using System.Text;

namespace DriveShield
{
    public partial class Form1 : Form
    {
        // ---------------------------------------------------------------------
        // FIELDS
        // ---------------------------------------------------------------------

        // The pipe to the Canable. null when disconnected.
        private SerialPort? port;

        // Serial data arrives in random-sized chunks ("t7DF80", "2010D00...").
        // We collect it here until we have a full line ending in \r.
        private readonly StringBuilder rxBuffer = new();

        // The car's current numbers. Written by the UI thread (when you change a
        // box), read by the serial thread (when it builds a reply). The lock makes
        // sure the serial thread never reads them half-updated.
        private readonly object carLock = new();
        private int speedKmh = 0;
        private int rpm = 800;
        private int LoadPct = 20;    // fixed for now (firmware still asks for it)
        private int CoolantC = -90;   // fixed for now

        // Counters shown on the form. Only the serial thread changes them.
        private int requestCount;
        private int replyCount;

        // The adapter answers some commands with a BELL character (\a) meaning
        // "rejected". Right after connecting that's normal (we send "C" to close a
        // bus that may already be closed), so we ignore bells for a moment.
        private long ignoreBellsUntil;     // Environment.TickCount64 value

        // Log colours
        private static readonly Color ColInfo = Color.SkyBlue;
        private static readonly Color ColReq = Color.Silver;
        private static readonly Color ColResp = Color.MediumSeaGreen;
        private static readonly Color ColOther = Color.Khaki;
        private static readonly Color ColError = Color.Salmon;

        private const int MaxLogLines = 3000;  // trim the log so it doesn't grow forever

        public Form1()
        {
            InitializeComponent();   // builds the controls (Form1.Designer.cs)

            nudCoolant.ValueChanged += NudCoolant_ValueChanged;
            nudLoad.ValueChanged += NudLoad_ValueChanged;
        }

        private void NudLoad_ValueChanged(object? sender, EventArgs e)
        {
            lock (carLock) { LoadPct = (int)nudLoad.Value; }
        }

        private void NudCoolant_ValueChanged(object? sender, EventArgs e)
        {
            lock (carLock) { CoolantC = (int)nudCoolant.Value; }
        }

        // ---------------------------------------------------------------------
        // STARTUP AND SHUTDOWN
        // ---------------------------------------------------------------------

        private void Form1_Load(object? sender, EventArgs e)
        {
            RefreshPorts();
            Log("Pick the Canable's COM port and click Connect.", ColInfo);
        }

        private void Form1_FormClosing(object? sender, FormClosingEventArgs e)
        {
            // Close the CAN bus and release COM11 so other programs can use it.
            Disconnect();
        }

        // ---------------------------------------------------------------------
        // BUTTONS AND BOXES (all run on the UI thread)
        // ---------------------------------------------------------------------

        private void btnRefresh_Click(object? sender, EventArgs e) => RefreshPorts();

        private void btnConnect_Click(object? sender, EventArgs e)
        {
            // Same button does both jobs.
            if (port != null && port.IsOpen)
                Disconnect();
            else
                Connect();
        }

        private void btnClear_Click(object? sender, EventArgs e) => rtbLog.Clear();

        private void nudSpeed_ValueChanged(object? sender, EventArgs e)
        {
            // You changed the speed box -> update the car. The NEXT time the
            // STM32 asks for speed, it gets this number.
            lock (carLock) { speedKmh = (int)nudSpeed.Value; }
        }

        private void nudRpm_ValueChanged(object? sender, EventArgs e)
        {
            lock (carLock) { rpm = (int)nudRpm.Value; }
        }




        /// <summary>Fill the dropdown with the COM ports Windows can see.</summary>
        private void RefreshPorts()
        {
            string[] names = SerialPort.GetPortNames();
            Array.Sort(names);

            cmbPort.Items.Clear();
            cmbPort.Items.AddRange(names);

            // Pre-select COM11 if it's there, otherwise the last port in the list.
            if (names.Contains("COM11"))
                cmbPort.SelectedItem = "COM11";
            else if (names.Length > 0)
                cmbPort.SelectedIndex = names.Length - 1;

            if (names.Length == 0)
                Log("No COM ports found. Is the Canable plugged in (switch UP, not DFU)?", ColError);
        }

        // ---------------------------------------------------------------------
        // CONNECT / DISCONNECT
        // ---------------------------------------------------------------------

        private void Connect()
        {
            if (cmbPort.SelectedItem is not string portName)
            {
                Log("No COM port selected.", ColError);
                return;
            }

            try
            {
                // Baud rate doesn't matter for a USB virtual COM port, but
                // SerialPort needs a number.
                port = new SerialPort(portName, 115200)
                {
                    WriteTimeout = 500,
                };
                port.DataReceived += Port_DataReceived;   // "call this when text arrives"
                port.Open();

                lock (rxBuffer) rxBuffer.Clear();
                ignoreBellsUntil = Environment.TickCount64 + 500;

                // Same three commands you typed in Tera Term:
                //   C  = close the bus (in case it was left open)
                //   S6 = 500 kbit/s
                //   O  = open the bus
                // Short pauses give the adapter time to process each one.
                SendCommand("C");
                Thread.Sleep(50);
                SendCommand("S6");
                Thread.Sleep(50);
                SendCommand("O");

                btnConnect.Text = "Disconnect";
                cmbPort.Enabled = false;
                btnRefresh.Enabled = false;
                lblStatus.Text = $"● Connected {portName}, 500k";
                lblStatus.ForeColor = Color.SeaGreen;
                Log($"Connected to {portName}. CAN bus open at 500 kbit/s. Waiting for 0x7DF requests...", ColInfo);
                Log("Tip: restart the STM32 now if it was running before the bus opened.", ColInfo);
            }
            catch (Exception ex)
            {
                // Most common cause: another program (CANgaroo, Tera Term) has the port.
                Log($"Couldn't open {portName}: {ex.Message}", ColError);
                Log("Is CANgaroo or Tera Term still open? Only one program can use the port.", ColError);
                CleanUpPort();
            }
        }

        private void Disconnect()
        {
            if (port == null) return;

            try
            {
                if (port.IsOpen) SendCommand("C");   // close the CAN bus politely
            }
            catch { /* port may already be gone (unplugged) */ }

            CleanUpPort();

            btnConnect.Text = "Connect";
            cmbPort.Enabled = true;
            btnRefresh.Enabled = true;
            lblStatus.Text = "● Disconnected";
            lblStatus.ForeColor = Color.Firebrick;
            Log("Disconnected.", ColInfo);
        }

        private void CleanUpPort()
        {
            if (port == null) return;
            port.DataReceived -= Port_DataReceived;
            try { if (port.IsOpen) port.Close(); } catch { }
            port.Dispose();
            port = null;
        }

        /// <summary>Send one slcan command. slcan commands end with \r.</summary>
        private void SendCommand(string cmd)
        {
            port?.Write(cmd + "\r");
        }

        // ---------------------------------------------------------------------
        // RECEIVING  (everything below runs on a BACKGROUND thread)
        // ---------------------------------------------------------------------

        /// <summary>
        /// Windows calls this whenever bytes arrive on the COM port.
        /// It does NOT run on the UI thread.
        /// </summary>
        private void Port_DataReceived(object sender, SerialDataReceivedEventArgs e)
        {
            var sp = (SerialPort)sender;

            string chunk;
            try
            {
                chunk = sp.ReadExisting();   // grab whatever has arrived so far
            }
            catch
            {
                return;   // port is closing, ignore
            }

            // The chunk might hold half a line, one line, or several lines.
            // Add it to the buffer, then pull out every complete line.
            lock (rxBuffer)
            {
                rxBuffer.Append(chunk);

                while (true)
                {
                    int end = IndexOfLineEnd(rxBuffer);
                    if (end < 0) break;   // no complete line yet, wait for more data

                    char terminator = rxBuffer[end];
                    string line = rxBuffer.ToString(0, end);
                    rxBuffer.Remove(0, end + 1);

                    if (terminator == '\a')
                        HandleBell();
                    else
                        HandleLine(sp, line);
                }
            }
        }

        /// <summary>Find the first \r (end of line) or \a (BELL = error reply).</summary>
        private static int IndexOfLineEnd(StringBuilder sb)
        {
            for (int i = 0; i < sb.Length; i++)
            {
                if (sb[i] == '\r' || sb[i] == '\a') return i;
            }
            return -1;
        }

        private void HandleBell()
        {
            if (Environment.TickCount64 < ignoreBellsUntil) return;   // normal during connect
            Log($"{Now()}  Adapter rejected a command (BELL)", ColError);
        }

        /// <summary>Deal with one complete line from the adapter.</summary>
        private void HandleLine(SerialPort sp, string line)
        {
            // Empty line = the adapter saying "OK" to one of our commands.
            // "z" / "Z" = the adapter saying "frame sent OK" (some firmware versions).
            if (line.Length == 0 || line == "z" || line == "Z") return;

            string t = Now();

            // 1. Is it a CAN frame at all?
            if (!Slcan.TryParse(line, out CanFrame? frame) || frame == null)
            {
                Log($"{t}  ???   '{line}'  (not a frame)", ColOther);
                return;
            }

            // 2. Not an OBD request? Log it and move on.
            //    (Later, the STM32's own event frames will show up here.)
            if (frame.Id != Obd.RequestId)
            {
                Log($"{t}  OTHER 0x{frame.Id:X3}  [{Hex(frame.Data)}]", ColOther);
                return;
            }

            // 3. Is it a Mode 01 request?  Layout: [02, 01, PID, pad...]
            if (frame.Data.Length < 3 || frame.Data[1] != 0x01)
            {
                Log($"{t}  REQ   0x7DF  [{Hex(frame.Data)}]  not mode 01, ignored", ColOther);
                return;
            }

            byte pid = frame.Data[2];
            requestCount++;
            Log($"{t}  REQ   0x7DF  [{Hex(frame.Data)}]  PID {pid:X2} ({Obd.PidName(pid)})", ColReq);

            // 4. Build the reply from the car's numbers RIGHT NOW.
            byte[]? reply = Obd.BuildReply(pid, TakeSnapshot(), out string text);
            if (reply == null)
            {
                // A real ECU also just stays quiet for PIDs it doesn't support.
                Log($"{t}  ---   no reply, PID {pid:X2} not supported", ColOther);
                ShowCounters();
                return;
            }

            // 5. Send it: frame -> slcan text -> COM port -> Canable -> CAN bus.
            try
            {
                sp.Write(Slcan.Format(new CanFrame(Obd.ResponseId, reply)) + "\r");
            }
            catch (Exception ex)
            {
                Log($"{t}  Send failed: {ex.Message}", ColError);
                return;
            }

            replyCount++;
            Log($"{Now()}  RESP  0x7E8  [{Hex(reply)}]  {text}", ColResp);
            ShowCounters();
        }

        /// <summary>Copy the car's numbers under the lock, as one consistent set.</summary>
        private VehicleSnapshot TakeSnapshot()
        {
            lock (carLock)
            {
                return new VehicleSnapshot(speedKmh, rpm, LoadPct, CoolantC);
            }
        }

        // ---------------------------------------------------------------------
        // UI UPDATES FROM ANY THREAD
        // ---------------------------------------------------------------------

        /// <summary>
        /// Add a coloured line to the log. Safe to call from any thread:
        /// BeginInvoke queues the work for the UI thread and returns immediately.
        /// </summary>
        private void Log(string text, Color color)
        {
            if (IsDisposed || !IsHandleCreated) return;
            try
            {
                BeginInvoke(new Action(() => AppendLog(text, color)));
            }
            catch (InvalidOperationException) { /* window is closing */ }
        }

        /// <summary>Update the counter labels. Safe from any thread.</summary>
        private void ShowCounters()
        {
            int req = requestCount, resp = replyCount;   // copy now, show later
            if (IsDisposed || !IsHandleCreated) return;
            try
            {
                BeginInvoke(new Action(() =>
                {
                    lblReqCount.Text = $"Requests: {req}";
                    lblRespCount.Text = $"Replies: {resp}";
                }));
            }
            catch (InvalidOperationException) { }
        }

        /// <summary>Runs on the UI thread only.</summary>
        private void AppendLog(string text, Color color)
        {
            // Trim the oldest lines once the log gets long.
            if (rtbLog.GetLineFromCharIndex(rtbLog.TextLength) > MaxLogLines)
            {
                int cut = rtbLog.GetFirstCharIndexFromLine(MaxLogLines / 3);
                rtbLog.ReadOnly = false;
                rtbLog.Select(0, cut);
                rtbLog.SelectedText = "";
                rtbLog.ReadOnly = true;
            }

            rtbLog.SelectionStart = rtbLog.TextLength;
            rtbLog.SelectionLength = 0;
            rtbLog.SelectionColor = color;
            rtbLog.AppendText(text + Environment.NewLine);
            rtbLog.ScrollToCaret();
        }

        // ---------------------------------------------------------------------
        // SMALL HELPERS
        // ---------------------------------------------------------------------

        private static string Now() => DateTime.Now.ToString("HH:mm:ss.fff");

        /// <summary>[0x02, 0x01, 0x0D] -> "02 01 0D"</summary>
        private static string Hex(byte[] data) => string.Join(" ", data.Select(b => b.ToString("X2")));

        private void lblLoad_Click(object sender, EventArgs e)
        {

        }
    }
}