using System;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

namespace DriveShield;

/// <summary>
/// Displays STM32 messages forwarded by the main form.
/// This window never opens or reads a serial port.
/// </summary>
public sealed class Stm32DebugForm : Form
{
    // Reuse the existing thread-safe, bounded display queue.
    private readonly DisplayLogBuffer pending = new();

    private readonly RichTextBox output = new()
    {
        Dock = DockStyle.Fill,
        ReadOnly = true,
        WordWrap = false,
        Font = new Font("Consolas", 10),
        BackColor = Color.FromArgb(25, 25, 25),
        ForeColor = Color.Gainsboro
    };

    private readonly Button pause = new()
    {
        Text = "Pause",
        AutoSize = true
    };

    private readonly CheckBox follow = new()
    {
        Text = "Auto-scroll",
        Checked = true,
        AutoSize = true
    };

    private readonly Label status = new()
    {
        Text = "Live",
        AutoSize = true
    };

    /// <summary>
    /// Builds the display controls. Main-form refresh ticks drain the queue,
    /// so background serial callbacks never access these controls directly.
    /// </summary>
    public Stm32DebugForm()
    {
        Text = "DriveShield — STM32 Debug";
        Size = new Size(1050, 650);
        MinimumSize = new Size(600, 300);

        var clear = new Button { Text = "Clear", AutoSize = true };
        var save = new Button { Text = "Save log", AutoSize = true };

        var toolbar = new FlowLayoutPanel
        {
            Dock = DockStyle.Top,
            Height = 42,
            Padding = new Padding(6),
            AutoScroll = true,
            WrapContents = false
        };

        toolbar.Controls.AddRange(
            new Control[] { pause, clear, save, follow, status });

        Controls.Add(output);
        Controls.Add(toolbar);

        // Pausing affects display only. Serial reception continues.
        // Existing DisplayLogBuffer counts and discards paused entries.
        pause.Click += (_, _) =>
        {
            pending.SetPaused(!pending.IsPaused);
            pause.Text = pending.IsPaused ? "Resume" : "Pause";
        };

        clear.Click += (_, _) =>
        {
            pending.Clear();
            output.Clear();
        };

        save.Click += (_, _) =>
        {
            using var dialog = new SaveFileDialog
            {
                Filter = "Text log (*.txt)|*.txt",
                FileName = $"DriveShield_STM32_{DateTime.Now:yyyyMMdd_HHmmss}.txt"
            };

            if (dialog.ShowDialog(this) != DialogResult.OK)
                return;

            try
            {
                // Export the currently displayed, retained log.
                File.WriteAllText(dialog.FileName, output.Text);
            }
            catch (Exception ex)
            {
                MessageBox.Show(this, ex.Message, "Could not save log",
                    MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        };
    }

    /// <summary>
    /// Accepts messages from any thread without touching UI controls.
    /// </summary>
    public void Enqueue(string message)
    {
        pending.Add($"{DateTime.Now:HH:mm:ss.fff} {message}");
    }

    /// <summary>
    /// Called by Form1's existing UI timer. Work is limited to 100 entries
    /// per tick, and old displayed lines are trimmed to bound memory use.
    /// </summary>
    public void RefreshLog()
    {
        var batch = pending.Drain(100);

        if (batch.Count > 0)
        {
            output.AppendText(
                string.Join(Environment.NewLine, batch) +
                Environment.NewLine);

            if (output.Lines.Length > 3000)
            {
                int removeLines = output.Lines.Length - 2000;
                int removeChars =
                    output.GetFirstCharIndexFromLine(removeLines);

                if (removeChars > 0)
                {
                    output.Select(0, removeChars);
                    output.SelectedText = "";
                }
            }

            if (follow.Checked)
            {
                output.Select(output.TextLength, 0);
                output.ScrollToCaret();
            }
        }

        status.Text = pending.IsPaused
            ? $"Paused — {pending.Skipped} entries skipped"
            : "Live";
    }

    /// <summary>
    /// Hide on X so logging can continue and the same window can reopen.
    /// Closing the owner application is allowed to close this window.
    /// </summary>
    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (e.CloseReason == CloseReason.UserClosing)
        {
            e.Cancel = true;
            Hide();
        }

        base.OnFormClosing(e);
    }
}