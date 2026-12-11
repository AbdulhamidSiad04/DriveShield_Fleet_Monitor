using System.Globalization;
using System.IO.Ports;

namespace DriveShield;

// GPS sim controls. Separate partial, same idea as Form1.Cornering.cs.
public partial class Form1
{
    private GpsSimulator? gps;
    private readonly ComboBox gpsPort = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 100 };
    private readonly Button gpsStart = new() { Text = "Start GPS", AutoSize = true };
    private readonly CheckBox gpsNoFix = new() { Text = "Lose fix", AutoSize = true, Margin = new Padding(8, 7, 8, 0) };
    private readonly Label gpsStatus = new() { AutoSize = true };

    private readonly TextBox boardCommand = new() { Width = 35, MaxLength = 1 };
    private readonly Button sendBoardCommand = new() { Text = "Send", AutoSize = true };

    private void InitializeGpsControls()
    {
        var sim = new GpsSimulator(ecu.CurrentTrueSpeedKmh); // GPS drives at the ECU's speed
        gps = sim;
        sim.Log += Enqueue;

        var refreshPorts = new Button { Text = "Refresh", AutoSize = true };
        var reset = new Button { Text = "Back to route start", AutoSize = true };

        var toolbar = new FlowLayoutPanel
        {
            Location = new Point(12, rtbLog.Top),
            Height = 42,
            Width = ClientSize.Width - 24,
            Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right,
            WrapContents = false,
            AutoScroll = true
        };
        toolbar.Controls.AddRange(new Control[]
        {
            new Label { Text = "GPS sim (UBX, STLink port):", AutoSize = true, Margin = new Padding(0, 7, 8, 0) },
            gpsPort, refreshPorts, gpsStart, gpsNoFix, reset,
            new Label { Text = "STM32 (S status, E eject, R restart)", AutoSize = true,
                        Margin = new Padding(12, 7, 4, 0) },
            boardCommand, sendBoardCommand
        });
        Controls.Add(toolbar);
        gpsStatus.Location = new Point(12, toolbar.Bottom + 2);
        Controls.Add(gpsStatus);

        int bottom = rtbLog.Bottom;
        rtbLog.Top = toolbar.Bottom + 28;
        rtbLog.Height = Math.Max(100, bottom - rtbLog.Top);
        MinimumSize = new Size(MinimumSize.Width, Math.Max(MinimumSize.Height, rtbLog.Top + 180));

        void SubmitCommand()
        {
            string input = boardCommand.Text.Trim().ToUpperInvariant();
            if (input is not ("S" or "E" or "R"))
            {
                Enqueue("Enter S for status, E for SD eject, or R for restart.");
                return;
            }
            if (!sim.TrySendCommand(input[0]))
            {
                Enqueue("STM32 command unavailable. Check the GPS serial connection and try again.");
                return;
            }
            boardCommand.Clear();
        }
        sendBoardCommand.Click += (_, _) => SubmitCommand();
        boardCommand.KeyDown += (_, e) =>
        {
            if (e.KeyCode != Keys.Enter) return;
            e.SuppressKeyPress = true;
            SubmitCommand();
        };

        RefreshGpsPorts();
        refreshPorts.Click += (_, _) => RefreshGpsPorts();
        gpsNoFix.CheckedChanged += (_, _) =>
        {
            sim.NoFix = gpsNoFix.Checked;
            Enqueue(gpsNoFix.Checked ? "GPS: fix lost (sending fixType 0, no position)." : "GPS: fix restored.");
        };
        reset.Click += (_, _) => { sim.ResetToStart(); Enqueue("GPS: moved back to the start of the route."); };
        gpsStart.Click += async (_, _) =>
        {
            if (sim.IsRunning)
            {
                gpsStart.Enabled = false;
                await sim.StopAsync();
                gpsStart.Enabled = true;
                return;
            }
            if (gpsPort.SelectedItem is not string name) { Enqueue("GPS: select the STLink COM port."); return; }
            if (activeTransport != null && Equals(cmbPort.SelectedItem, name))
            { Enqueue("GPS: that's the CAN adapter's port. Pick the STLink port instead."); return; }
            sim.Start(name);
        };
        UpdateGpsControls();
    }

    private void RefreshGpsPorts()
    {
        string? previous = gpsPort.SelectedItem as string;
        string[] ports = SerialPort.GetPortNames().OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray();
        gpsPort.Items.Clear(); gpsPort.Items.AddRange(ports);
        if (previous != null && ports.Contains(previous)) gpsPort.SelectedItem = previous;
        else if (ports.Length > 0) gpsPort.SelectedIndex = ports.Length - 1; // usually the newest adapter
    }

    // Called from the 100 ms refresh timer.
    private void UpdateGpsControls()
    {
        if (gps == null) return;
        sendBoardCommand.Enabled = gps.CanSendCommand;
        GpsView v = gps.View();
        boardCommand.Enabled = v.Running;
        gpsStart.Text = v.Running ? "Stop GPS" : "Start GPS";
        gpsPort.Enabled = !v.Running;
        string pos = string.Create(CultureInfo.InvariantCulture,
            $"{v.Lat:F5}, {v.Lon:F5} | {v.SpeedKmh:F1} km/h | heading {v.CourseDeg:F0}°");
        gpsStatus.Text = !v.Running
            ? $"GPS stopped | next start: {pos}"
            : $"GPS {(v.HasFix ? "FIX" : "NO FIX")} | {pos} | NAV-PVT sent {v.MessagesSent}";
        gpsStatus.ForeColor = v.Running && v.HasFix ? Color.SeaGreen : Color.Firebrick;
    }
}