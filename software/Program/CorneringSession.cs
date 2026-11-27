namespace DriveShield;

public sealed record CornerView(bool Connected, bool Fresh, CornerStatus? Status,
    bool Waiting, long Submitted, string Message);

// Small synchronized mailbox: UI submits intentions; only the serial worker writes.
// Times are monotonic milliseconds supplied by Environment.TickCount64 (or tests).
public sealed class CorneringSession
{
    private readonly object gate = new();
    private bool connected;
    private CornerStatus? status;
    private long receivedAt, queuedAt, sentAt, submitted;
    private CanFrame? queued, waiting;
    private string message = "Connect the adapter; waiting for STM32 bench status.";
    public const int FreshMs = 1500, QueueMs = 1000, ConfirmationMs = 2000;

    // Each connection starts empty. No command is replayed after reconnect.
    public void SetConnected(bool value)
    {
        lock (gate)
        {
            connected = value; status = null; queued = waiting = null; submitted = 0;
            message = value ? "Waiting for STM32 status (0x601)." : "Disconnected; commands discarded.";
        }
    }

    // Start requires recent idle/calibrated status. STOP remains available when
    // status is stale and replaces a queued start, but cannot undo an already sent frame.
    public bool Request(byte command, long now, out string detail)
    {
        lock (gate)
        {
            Expire(now);
            if (!connected) { detail = "Connect the adapter first."; return false; }
            if (command > 4) { detail = "Unknown cornering command."; return false; }
            if (command != 0 && (status == null || now - receivedAt > FreshMs ||
                status.Phase != 0 || status.ImuState != 2 || queued != null || waiting != null))
            { detail = "Start needs fresh STM32 status, idle rig and calibrated IMU; no pending command."; return false; }
            // Derive the next ID from the board, so reconnecting the PC does not
            // restart numbering at one while the STM32 retains a later ID.
            ushort id = command == 0 ? status?.SweepId ?? 0 : unchecked((ushort)(status!.SweepId + 1));
            queued = CorneringCan.Build(command, id); waiting = null; queuedAt = now;
            detail = message = command == 0 ? "STOP queued: gentle return to centre."
                : $"Sweep {id} queued; awaiting serial submission and STM32 status.";
            return true;
        }
    }

    // One dequeue per worker iteration. Expiring work prevents delayed motion
    // after a blocked serial read; it is never automatically retried.
    public CanFrame? Take(long now)
    {
        lock (gate)
        {
            Expire(now);
            if (!connected || queued == null) return null;
            CanFrame result = queued; queued = null; waiting = result; sentAt = now;
            return result;
        }
    }

    // A serial write is only submission, not proof that CAN or firmware accepted it.
    public void Submitted()
    {
        lock (gate) { submitted++; }
    }

    // Called by the serial worker before OBD request filtering. No WinForms access.
    public void Receive(CornerStatus update, long now)
    {
        lock (gate)
        {
            if (!connected) return;
            Expire(now); status = update; receivedAt = now;
            if (waiting == null) return;
            ushort id = (ushort)(waiting.Data[3] | waiting.Data[4] << 8);
            if (waiting.Data[2] == 0 && update.Stopped && (update.Phase == 0 || update.Phase == 5))
            {
                // Status has no STOP transaction ID; report the observed state,
                // not a stronger acknowledgement the wire protocol cannot prove.
                waiting = null; message = "STM32 reports stopped/returning to centre.";
            }
            else if (waiting.Data[2] != 0 && update.SweepId == id)
            { waiting = null; message = $"STM32 reports sweep {id}; detection is shown separately by event count."; }
        }
    }

    // UI timer reads a coherent snapshot; controls use the same readiness policy.
    public CornerView View(long now)
    {
        lock (gate)
        {
            Expire(now);
            return new(connected, status != null && now - receivedAt <= FreshMs,
                status, queued != null || waiting != null, submitted, message);
        }
    }

    // These timeouts release UI state without inventing a rejection or resending.
    private void Expire(long now)
    {
        if (queued != null && now - queuedAt > QueueMs)
        { queued = null; message = "Queued command expired before submission; no automatic retry."; }
        if (waiting != null && now - sentAt > ConfirmationMs)
        { waiting = null; message = "No matching status in 2 s; command outcome unknown. Check rig before retrying."; }
    }
}
