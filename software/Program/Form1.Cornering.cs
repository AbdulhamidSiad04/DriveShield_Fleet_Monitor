namespace DriveShield;

// Separate partial keeps the existing diagnostics/speed controls and Designer intact.
public partial class Form1
{
    private readonly Button[] cornerStarts = new Button[4];
    private readonly Button cornerStop = new() { Text = "STOP / return to centre", AutoSize = true };
    private readonly Label cornerStatus = new() { AutoSize = true };
    private readonly Label cornerMessage = new() { AutoSize = true };

    // Match the existing programmatically created toolbars; use horizontal scroll
    // on narrow windows and leave the remaining vertical area for the log.
    private void InitializeCorneringControls()
    {
        var toolbar = new FlowLayoutPanel
        {
            Location = new Point(12, rtbLog.Top), Height = 42, Width = ClientSize.Width - 24,
            Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right,
            WrapContents = false, AutoScroll = true
        };
        string[] names = ["Sharp A → B", "Sharp B → A", "Gentle A → B", "Gentle B → A"];
        toolbar.Controls.Add(new Label { Text = "Cornering bench:", AutoSize = true, Margin = new Padding(0, 7, 8, 0) });
        for (int i = 0; i < cornerStarts.Length; i++)
        {
            byte command = (byte)(i + 1); // Capture a distinct value for each handler.
            var button = new Button { Text = names[i], AutoSize = true, Enabled = false };
            button.Click += (_, _) => SendCornering(command);
            cornerStarts[i] = button; toolbar.Controls.Add(button);
        }
        cornerStop.Enabled = false;
        cornerStop.Click += (_, _) => SendCornering(0);
        toolbar.Controls.Add(cornerStop); Controls.Add(toolbar);
        cornerStatus.Location = new Point(12, toolbar.Bottom + 2);
        cornerMessage.Location = new Point(12, toolbar.Bottom + 24);
        Controls.Add(cornerStatus); Controls.Add(cornerMessage);
        int bottom = rtbLog.Bottom;
        rtbLog.Top = toolbar.Bottom + 50; rtbLog.Height = Math.Max(100, bottom - rtbLog.Top);
        MinimumSize = new Size(MinimumSize.Width, Math.Max(MinimumSize.Height, rtbLog.Top + 180));
        UpdateCorneringControls();
    }

    // Enqueue only; the worker retains exclusive ownership of the adapter port.
    private void SendCornering(byte command)
    {
        if (closing || cancellation?.IsCancellationRequested != false || activeTransport == null)
        { Enqueue("Cornering command unavailable: connect the adapter first."); return; }
        activeTransport.Cornering.Request(command, Environment.TickCount64, out string detail);
        Enqueue(detail); UpdateCorneringControls();
    }

    // Called on the existing UI refresh timer, even when the display log is paused.
    private void UpdateCorneringControls()
    {
        CornerView? view = activeTransport?.Cornering.View(Environment.TickCount64);
        bool connected = !closing && cancellation?.IsCancellationRequested == false && view?.Connected == true;
        bool ready = connected && view!.Fresh && !view.Waiting && view.Status is { Phase: 0, ImuState: 2 };
        foreach (Button button in cornerStarts) button.Enabled = ready;
        cornerStop.Enabled = connected; // Still allow STOP when status is missing/stale.
        if (view?.Status is not CornerStatus s)
            cornerStatus.Text = "STM32: no bench status — requires firmware DRIVESHIELD_BENCH=1.";
        else
        {
            string[] phases = ["Idle", "Positioning", "Settling", "Sweeping", "Holding", "Returning"];
            string[] imu = ["Starting", "Calibrating", "Valid", "Fault"];
            cornerStatus.Text = $"STM32 {(view.Fresh ? "live" : "STALE")} | Sweep {s.SweepId} | {phases[s.Phase]} | IMU {imu[s.ImuState]} | Events {s.EventCount} (mod 256) | Bench TX {view.Submitted}";
        }
        cornerStatus.ForeColor = connected && view?.Fresh == true ? Color.SeaGreen : Color.Firebrick;
        cornerMessage.Text = view?.Message ?? "Connect, then wait for idle rig and valid IMU. A/B are rig directions, not vehicle left/right.";
    }
}
