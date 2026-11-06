namespace DriveShield;

// Only display messages are discarded. Connection state and CAN counters are separate.
public sealed class DisplayLogBuffer
{
    private readonly object sync = new();
    private readonly Queue<string> entries = new();
    private bool paused;
    private long skipped, overflow;
    public bool IsPaused { get { lock (sync) return paused; } }
    public long Skipped { get { lock (sync) return skipped; } }
    public void Add(string entry)
    {
        lock (sync)
        {
            if (paused) { skipped++; return; }
            if (entries.Count >= 1000) { overflow++; return; }
            entries.Enqueue(entry);
        }
    }
    public void SetPaused(bool value)
    {
        lock (sync)
        {
            if (paused == value) return;
            paused = value;
            if (paused)
            {
                skipped = entries.Count;
                entries.Clear();
            }
            else
            {
                entries.Enqueue($"Log resumed: {skipped} display entries skipped while paused; no backlog replayed.");
                skipped = 0;
            }
        }
    }
    public List<string> Drain(int maximum)
    {
        lock (sync)
        {
            List<string> batch = new();
            if (paused || maximum <= 0) return batch;
            if (overflow > 0)
            {
                batch.Add($"UI log overflow: {overflow} entries omitted; CAN counters unaffected.");
                overflow = 0;
            }
            while (batch.Count < maximum && entries.Count > 0) batch.Add(entries.Dequeue());
            return batch;
        }
    }
    public void Clear()
    {
        lock (sync) { entries.Clear(); overflow = 0; }
        // Preserve pause state and its skipped total; Clear only clears displayed/pending text.
    }
}
