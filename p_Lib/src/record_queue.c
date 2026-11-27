#include "record_queue.h"


/* Fixed storage for outgoing records. */
static OutgoingRecord_t records[RECORD_QUEUE_CAPACITY];

/* Index of the oldest occupied slot. */
static uint32_t readIndex;

/* Index where the next accepted record will be written. */
static uint32_t writeIndex;

/* Sequence assigned to the next accepted record. */
static uint32_t nextSequence;

/* Queue occupancy and lifetime counters. */
static RecordQueueStats_t stats;
static BootIdentity_t identity;
static uint8_t identityReady;
static uint8_t initialized;


/*
 * Finish publishing a slot after its header and payload are written.
 *
 * Private helper: only this .c file can call it.
 * Main-loop-only access means an interrupt cannot observe a partial entry.
 */
static void PublishSlot(void)
{
    /* Advance to the next slot, wrapping at the end of the array. */
    writeIndex = (writeIndex + 1U) % RECORD_QUEUE_CAPACITY;

    /* The queue now contains one more record. */
    stats.Depth++;

    /* Count the successful submission. */
    stats.Accepted++;

    /* Track maximum occupancy for sizing and debugging. */
    if (stats.Depth > stats.HighWater)
    {
        stats.HighWater = stats.Depth;
    }

    /* Reserve the next sequence for the following accepted record. */
    nextSequence++; /* Wrap to zero disables further submissions; never reuse IDs. */
}


void RecordQueue_Init(void)
{
    if (initialized) return;
    initialized = 1U;
    /* Start reading and writing at the beginning of the array. */
    identityReady = BootCounter_GetIdentity(&identity);
    readIndex = 0U;
    writeIndex = 0U;

    /* Start outgoing sequence numbers at one. */
    nextSequence = 1U;

    /* Reset all counters and occupancy. */
    stats.Accepting = 1U;
    stats.Accepted = 0U;
    stats.Committed = 0U;
    stats.TelemetryRejected = 0U;
    stats.EventsRejected = 0U;
    stats.Depth = 0U;
    stats.HighWater = 0U;

    /*
     * No array clearing is required.
     * With Depth == 0, no old slot is accessible through Peek().
     */
}


uint8_t RecordQueue_PushTelemetry(const TelemetryRecord_t *record,
                                  uint32_t nowMs)
{
    /* Reject a missing source pointer. */
    if (record == 0)
    {
        return 0U;
    }

    /* Preserve existing queued records when the queue is full. */
    if (!stats.Accepting || !identityReady || nextSequence == 0U ||
        stats.Depth >= RECORD_QUEUE_CAPACITY)
    {
        /* Record that this new telemetry submission was lost. */
        stats.TelemetryRejected++;
        return 0U;
    }

    /* Select the next free slot. */
    OutgoingRecord_t *slot = &records[writeIndex];

    /* Fill the common record header. */
    slot->QueueSequence = nextSequence;
    slot->Identity = identity;
    slot->EnqueuedMs = nowMs;
    slot->Type = RECORD_TYPE_TELEMETRY;

    /* Copy the telemetry payload into queue-owned memory. */
    slot->Payload.Telemetry = *record;

    /* Make the completed slot part of the occupied queue. */
    PublishSlot();

    /* Tell the caller that the copy was accepted. */
    return 1U;
}


uint8_t RecordQueue_PushEvent(const TaggedDrivingEvent_t *record,
                              uint32_t nowMs)
{
    /* Reject a missing source pointer. */
    if (record == 0)
    {
        return 0U;
    }

    /* Preserve existing queued records if no free slot remains. */
    if (!stats.Accepting || !identityReady || nextSequence == 0U ||
        stats.Depth >= RECORD_QUEUE_CAPACITY)
    {
        /* Track event rejection separately from telemetry rejection. */
        stats.EventsRejected++;
        return 0U;
    }

    /* Select the next free slot. */
    OutgoingRecord_t *slot = &records[writeIndex];

    /* Fill the common record header. */
    slot->QueueSequence = nextSequence;
    slot->Identity = identity;
    slot->EnqueuedMs = nowMs;
    slot->Type = RECORD_TYPE_DRIVING_EVENT;

    /* Copy the event and all three historical tags into queue storage. */
    slot->Payload.DrivingEvent = *record;

    /* Publish the completed slot and update occupancy. */
    PublishSlot();

    /* The caller can now reuse its original local record. */
    return 1U;
}


const OutgoingRecord_t *RecordQueue_Peek(void)
{
    /* An empty queue has no oldest record. */
    if (stats.Depth == 0U)
    {
        return 0;
    }

    /*
     * Return a pointer to the oldest entry without removing it.
     * 'const' prevents modification through this returned pointer.
     */
    return &records[readIndex];
}


uint8_t RecordQueue_Commit(uint32_t expectedSequence)
{
    /* There is nothing to remove from an empty queue. */
    if (stats.Depth == 0U)
    {
        return 0U;
    }

    /*
     * Reject a completion that does not match the current front entry.
     * This helps prevent an outdated completion from removing another entry.
     */
    if (records[readIndex].QueueSequence != expectedSequence)
    {
        return 0U;
    }

    /* Advance past the successfully handed-off record. */
    readIndex = (readIndex + 1U) % RECORD_QUEUE_CAPACITY;

    /* One fewer entry is now occupied. */
    stats.Depth--;

    /* Count the successful removal. */
    stats.Committed++;

    /*
     * The removed slot can now be reused.
     * Any previous pointer to that entry must no longer be used.
     */
    return 1U;
}


void RecordQueue_GetStats(RecordQueueStats_t *out)
{
    /* Only copy when the caller supplied a destination. */
    if (out != 0)
    {
        /* Main-loop-only access makes this a consistent snapshot. */
        *out = stats;
    }
}
/* Queue producer and SD consumer both run in main, so this snapshot cannot race
 * an interrupt producer. Do not change this assumption without synchronization. */
const OutgoingRecord_t *RecordQueue_PeekAt(uint32_t offset)
{
    if (offset >= stats.Depth) return 0;
    return &records[(readIndex + offset) % RECORD_QUEUE_CAPACITY];
}

/* Stop admission, not sensor processing. Existing entries keep their identities. */
void RecordQueue_SetAccepting(uint8_t accepting)
{
    stats.Accepting = accepting ? 1U : 0U;
}

/* Main-loop-only submission. Full/closed queues reject explicitly and count loss;
 * event callers may retain one pending record and retry without changing identity. */
uint8_t RecordQueue_PushCorner(const TaggedCornerEvent *record,uint32_t nowMs)
{
 if(!record||!stats.Accepting||!identityReady||!nextSequence||stats.Depth>=RECORD_QUEUE_CAPACITY){++stats.EventsRejected;return 0;}
 OutgoingRecord_t *slot=&records[writeIndex];slot->QueueSequence=nextSequence;
 slot->Identity=identity;slot->EnqueuedMs=nowMs;slot->Type=RECORD_TYPE_CORNERING;
 slot->Payload.Cornering=*record;PublishSlot();return 1;
}
