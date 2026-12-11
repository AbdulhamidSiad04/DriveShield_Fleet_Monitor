#ifndef RECORD_QUEUE_H
#define RECORD_QUEUE_H

#include <stdint.h>
#include "record_types.h"

/*
 * Initial prototype capacity.
 *
 * RAM consumption is approximately:
 * RECORD_QUEUE_CAPACITY * sizeof(OutgoingRecord_t)
 *
 * Check the SEGGER memory map after building.
 */
#define RECORD_QUEUE_CAPACITY  160U


/* Statistics visible through RecordQueue_GetStats(). */
typedef struct
{
    uint32_t Accepted;          /* Successfully queued records. */
    uint32_t Committed;         /* Records removed after handoff. */
    uint32_t TelemetryRejected; /* New telemetry rejected when full. */
    uint32_t EventsRejected;    /* New events rejected when full. */
    uint32_t Depth;             /* Current number of queued records. */
    uint32_t Accepting;         /* 0 during requested eject; acquisition still runs. */
    uint32_t HighWater;         /* Highest depth reached this run. */

} RecordQueueStats_t;


/*
 * Startup only, AFTER successful BootCounter_Init().
 * Subsequent calls are ignored to prevent sequence reuse within a boot.
 * Discards queued records and clears statistics.
 */
void RecordQueue_Init(void);


/*
 * Copy a telemetry record into the queue.
 *
 * Returns:
 *   1 = accepted.
 *   0 = queue full, invalid pointer, missing identity, or sequence exhausted.
 *
 * The caller's record may go out of scope after this returns.
 */
uint8_t RecordQueue_PushTelemetry(const TelemetryRecord_t *record,
                                  uint32_t nowMs);


/* Same ownership and return rules as PushTelemetry(). */
uint8_t RecordQueue_PushEvent(const TaggedDrivingEvent_t *record,
                              uint32_t nowMs);


/*
 * Obtain a read-only pointer to the oldest queued record.
 *
 * Returns NULL when empty.
 * Does NOT remove the record.
 *
 * Pointer remains usable until that entry is committed or the queue
 * is reinitialized. Do not retain it after either operation.
 */
/* Same immutable-identity and verified-SD ownership as existing events. */
uint8_t RecordQueue_PushCorner(const TaggedCornerEvent *record,uint32_t nowMs);
const OutgoingRecord_t *RecordQueue_Peek(void);


/*
 * Remove the oldest entry only if its QueueSequence matches.
 *
 * Call only after the selected delivery/storage handoff succeeds.
 * Do not call merely because a send/write operation was started.
 *
 * Returns 1 if removed, otherwise 0.
 */
uint8_t RecordQueue_Commit(uint32_t expectedSequence);


/* Copy current statistics into the caller's destination. */
void RecordQueue_GetStats(RecordQueueStats_t *out);

/* Main-loop only: observe a queued entry without removing any earlier entry.
 * This lets the SD writer pack a sector and retain every entry until verification. */
const OutgoingRecord_t *RecordQueue_PeekAt(uint32_t offset);

/* Gate new submissions during a requested eject. Rejected records remain counted.
 * Existing queued records are preserved and continue draining to SD. */
void RecordQueue_SetAccepting(uint8_t accepting);

#endif /* RECORD_QUEUE_H */