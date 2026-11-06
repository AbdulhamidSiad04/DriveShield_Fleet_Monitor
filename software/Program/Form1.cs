using System.IO.Ports;
using System.Runtime.InteropServices;
namespace DriveShield;

public partial class Form1 : Form
{
    private readonly EcuSimulator ecu = new();
    private readonly DisplayLogBuffer displayLog = new();
    private readonly Button pauseLog = new() { Text = "Pause log", AutoSize = true };
    private readonly CheckBox silentEcu = new() { Text = "ECU silent (no OBD replies)", AutoSize = true };
    private readonly CheckBox autoScroll = new() { Text = "Auto-scroll", Checked = true, AutoSize = true };
    private readonly Label logStatus = new() { AutoSize = true, Text = "Log live" };
    private readonly ComboBox faultSelector = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 350 };
    private readonly Label diagnosticStatus = new() { AutoSize = true };
    private readonly System.Windows.Forms.Timer refresh = new() { Interval = 100 };
    private CancellationTokenSource? cancellation;
    private Task? session;
    private string connectionState = "Disconnected";
    private long requests, submissions;
    private bool closing, allowClose;

    public Form1()
    {
        InitializeComponent();
        InitializeLogControls();
        InitializeDiagnosticControls();
        // The UI values are the source of truth, including immediately after startup.
        nudCoolant.Minimum = -40; nudCoolant.Maximum = 215; nudCoolant.Value = 90;
        nudLoad.Value = 20; nudLoad.Maximum = 100;
        lblCoolant.Text = "Coolant (°C):";
        nudCoolant.ValueChanged += VehicleChanged;
        nudLoad.ValueChanged += VehicleChanged;
        UpdateVehicle();
        refresh.Tick += (_, _) => RefreshView();
        refresh.Start();
        Disposed += (_, _) => { cancellation?.Cancel(); refresh.Dispose(); };
    }
    private void VehicleChanged(object? sender, EventArgs e) => UpdateVehicle();
    private void nudSpeed_ValueChanged(object? sender, EventArgs e) => UpdateVehicle();
    private void nudRpm_ValueChanged(object? sender, EventArgs e) => UpdateVehicle();
    private void UpdateVehicle()
    {
        // Designer events may fire before all controls have been configured.
        if (nudLoad == null || nudCoolant == null || nudRpm == null) return;
        ecu.SetVehicle(new((int)nudSpeed.Value, (int)nudRpm.Value, (int)nudLoad.Value, (int)nudCoolant.Value));
    }
    private void Form1_Load(object? sender, EventArgs e) => RefreshPorts();
    private void btnRefresh_Click(object? sender, EventArgs e) => RefreshPorts();
    private void RefreshPorts()
    {
        try
        {
            string? previous = cmbPort.SelectedItem as string;
            string[] ports = SerialPort.GetPortNames().OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray();
            cmbPort.Items.Clear(); cmbPort.Items.AddRange(ports);
            if (previous != null && ports.Contains(previous)) cmbPort.SelectedItem = previous;
            else if (ports.Length > 0) cmbPort.SelectedIndex = 0;
            if (ports.Length == 0) Enqueue("No serial ports detected.");
        }
        catch (Exception ex) { Enqueue($"Port discovery failed: {ex.Message}"); }
    }
    private async void btnConnect_Click(object? sender, EventArgs e)
    {
        if (session != null && !session.IsCompleted)
        {
            cancellation?.Cancel();
            btnConnect.Enabled = false;
            return;
        }
        if (cmbPort.SelectedItem is not string name) { Enqueue("Select a serial port."); return; }
        cancellation?.Dispose();
        cancellation = new();
        requests = submissions = 0;
        var transport = new SlcanConnection(ecu);
        transport.Log += Enqueue;
        transport.StatusChanged += state => Volatile.Write(ref connectionState, state);
        transport.RequestSeen += () => Interlocked.Increment(ref requests);
        transport.ReplySubmitted += () => Interlocked.Increment(ref submissions);
        cmbPort.Enabled = btnRefresh.Enabled = false;
        btnConnect.Text = "Disconnect";
        session = transport.RunAsync(name, cancellation.Token);
        try { await session; }
        catch (Exception ex) { Enqueue($"Session failed: {ex.Message}"); }
        finally
        {
            if (!IsDisposed)
            {
                btnConnect.Text = "Connect"; btnConnect.Enabled = !closing;
                cmbPort.Enabled = btnRefresh.Enabled = !closing;
            }
        }
    }
    private async void Form1_FormClosing(object? sender, FormClosingEventArgs e)
    {
        if (allowClose) return;
        e.Cancel = true;
        if (closing) return;
        closing = true; btnConnect.Enabled = false;
        cancellation?.Cancel();
        if (session != null) { try { await session; } catch { /* reported by connect handler */ } }
        cancellation?.Dispose(); cancellation = null;
        allowClose = true; Close();
    }
    private void InitializeLogControls()
    {
        var toolbar = new FlowLayoutPanel
        {
            Location = new Point(12, 120), Height = 38,
            Width = ClientSize.Width - 24,
            Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right,
            WrapContents = false, AutoScroll = true
        };
        pauseLog.Margin = new Padding(0, 0, 16, 0);
        silentEcu.Margin = new Padding(0, 7, 16, 0);
        autoScroll.Margin = new Padding(0, 7, 16, 0);
        logStatus.Margin = new Padding(0, 7, 0, 0);
        toolbar.Controls.AddRange(new Control[] { pauseLog, silentEcu, autoScroll, logStatus });
        Controls.Add(toolbar);
        int bottom = rtbLog.Bottom;
        rtbLog.Top = toolbar.Bottom + 6;
        rtbLog.Height = Math.Max(100, bottom - rtbLog.Top);
        pauseLog.Click += (_, _) =>
        {
            displayLog.SetPaused(!displayLog.IsPaused);
            pauseLog.Text = displayLog.IsPaused ? "Resume log" : "Pause log";
            UpdateLogStatus();
        };
        silentEcu.CheckedChanged += (_, _) =>
        {
            ecu.Responding = !silentEcu.Checked;
            silentEcu.ForeColor = silentEcu.Checked ? Color.Firebrick : SystemColors.ControlText;
            Enqueue(silentEcu.Checked ? "ECU silent enabled: adapter stays connected." : "ECU responses enabled.");
        };
        autoScroll.CheckedChanged += (_, _) =>
        {
            if (autoScroll.Checked)
            {
                rtbLog.Select(rtbLog.TextLength, 0);
                rtbLog.ScrollToCaret();
            }
        };
    }
    private void InitializeDiagnosticControls()
    {
        faultSelector.Items.AddRange(new object[] { "P0300 — Random/multiple cylinder misfire", "P0118 — Coolant temperature circuit high" });
        faultSelector.SelectedIndex = 0;
        var inject = new Button { Text = "Inject confirmed fault", AutoSize = true };
        var repair = new Button { Text = "Mark repaired", AutoSize = true };
        var check = new Button { Text = "Run fault check", AutoSize = true };
        var toolbar = new FlowLayoutPanel
        {
            Location = new Point(12, 164), Height = 42, Width = ClientSize.Width - 24,
            Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right,
            WrapContents = false, AutoScroll = true
        };
        toolbar.Controls.AddRange(new Control[] { faultSelector, inject, repair, check });
        Controls.Add(toolbar);
        diagnosticStatus.Location = new Point(12, toolbar.Bottom + 4);
        Controls.Add(diagnosticStatus);
        int bottom = rtbLog.Bottom;
        rtbLog.Top = toolbar.Bottom + 34;
        rtbLog.Height = Math.Max(100, bottom - rtbLog.Top);
        ushort SelectedFault() => faultSelector.SelectedIndex == 0 ? EcuSimulator.Misfire : EcuSimulator.CoolantCircuitHigh;
        inject.Click += (_, _) =>
        {
            ushort code = SelectedFault(); ecu.InjectFault(code);
            Enqueue($"Injected confirmed {Obd.FormatDtc(code)}; underlying condition active.");
            UpdateDiagnosticStatus();
        };
        repair.Click += (_, _) =>
        {
            ushort code = SelectedFault(); ecu.MarkRepaired(code);
            Enqueue($"Marked {Obd.FormatDtc(code)} repaired; stored history retained until Mode 04.");
            UpdateDiagnosticStatus();
        };
        check.Click += (_, _) =>
        {
            ecu.RunFaultCheck();
            Enqueue("Manual fault check complete: active faults stored again; readiness complete (does not imply passed).");
            UpdateDiagnosticStatus();
        };
        UpdateDiagnosticStatus();
    }
    private void UpdateDiagnosticStatus()
    {
        DiagnosticSnapshot d = ecu.GetDiagnostics();
        string Codes(ushort[] codes) => codes.Length == 0 ? "none" : string.Join(", ", codes.Select(Obd.FormatDtc));
        diagnosticStatus.Text = $"MIL: {(d.MilOn ? "ON" : "OFF")} | Active: {Codes(d.Active)} | Stored: {Codes(d.Stored)} | Readiness: {(d.MonitorsComplete ? "complete" : "incomplete")}";
        diagnosticStatus.ForeColor = d.MilOn ? Color.Firebrick : SystemColors.ControlText;
    }
    private void Enqueue(string message) => displayLog.Add($"{DateTime.Now:HH:mm:ss.fff} {message}");
    private void UpdateLogStatus() => logStatus.Text = displayLog.IsPaused
        ? $"Log paused — {displayLog.Skipped} entries skipped" : "Log live";

    // Restore the first visible line after appending when follow mode is off.
    [DllImport("user32.dll", EntryPoint = "SendMessageW")]
    private static extern IntPtr SendMessage(IntPtr handle, int message, IntPtr wParam, IntPtr lParam);
    private const int EmGetFirstVisibleLine = 0x00CE;
    private const int EmLineScroll = 0x00B6;

    private void AppendLogBatch(List<string> batch)
    {
        int firstLine = (int)SendMessage(rtbLog.Handle, EmGetFirstVisibleLine, IntPtr.Zero, IntPtr.Zero);
        int selectionStart = rtbLog.SelectionStart;
        int selectionEnd = selectionStart + rtbLog.SelectionLength;
        rtbLog.AppendText(string.Join(Environment.NewLine, batch) + Environment.NewLine);

        int removedChars = 0, removedLines = 0;
        int lineCount = rtbLog.Lines.Length;
        if (lineCount > 3000)
        {
            removedLines = lineCount - 2000;
            removedChars = rtbLog.GetFirstCharIndexFromLine(removedLines);
            if (removedChars > 0)
                rtbLog.Text = rtbLog.Text[removedChars..];
            else { removedChars = 0; removedLines = 0; }
        }
        if (autoScroll.Checked)
        {
            rtbLog.Select(rtbLog.TextLength, 0);
            rtbLog.ScrollToCaret();
        }
        else
        {
            int start = Math.Clamp(selectionStart - removedChars, 0, rtbLog.TextLength);
            int end = Math.Clamp(selectionEnd - removedChars, start, rtbLog.TextLength);
            rtbLog.Select(start, end - start);
            int current = (int)SendMessage(rtbLog.Handle, EmGetFirstVisibleLine, IntPtr.Zero, IntPtr.Zero);
            int target = Math.Max(0, firstLine - removedLines);
            SendMessage(rtbLog.Handle, EmLineScroll, IntPtr.Zero, (IntPtr)(target - current));
        }
    }
    private void RefreshView()
    {
        List<string> batch = displayLog.Drain(100);
        if (batch.Count > 0) AppendLogBatch(batch);
        UpdateLogStatus();
        UpdateDiagnosticStatus();
        string state = Volatile.Read(ref connectionState);
        lblStatus.Text = state;
        lblStatus.ForeColor = state == "Connected" ? Color.SeaGreen : Color.Firebrick;
        lblReqCount.Text = $"Requests: {Interlocked.Read(ref requests)}";
        lblRespCount.Text = $"TX submitted: {Interlocked.Read(ref submissions)}";
    }
    private void btnClear_Click(object? sender, EventArgs e)
    {
        displayLog.Clear();
        rtbLog.Clear();
    }
}
