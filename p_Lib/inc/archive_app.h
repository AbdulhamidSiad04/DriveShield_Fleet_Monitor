#ifndef ARCHIVE_APP_H
#define ARCHIVE_APP_H
#include "archive_store.h"

/* Explicit preserve-all policy: never recycle/delete a trip automatically.
 * For reinsertion, request eject, await SafeToRemove, insert and restart.
 * Background remount is intentionally not used with the blocking SD_Init/FatFs. */
typedef enum {
    ARCHIVE_STARTING, ARCHIVE_RUNNING, ARCHIVE_EJECTING,
    ARCHIVE_SAFE, ARCHIVE_STORAGE_FAULT, ARCHIVE_QUEUE_FAULT
} ArchiveAppState;
typedef struct {
    ArchiveAppState State;
    uint32_t Ready,SafeToRemove,UploadActive,EjectBlocked;
    uint32_t UsedSectors,TotalSectors,UsagePercent,CapacityWarning,Full;
    uint32_t QueueDepth,WritingRecords,PrepareFault,StoreFault;
    uint32_t AckNotCheckpointed;
    uint64_t Saved,Recovered,Pending,CloudAcknowledged,Checkpoints;
    uint32_t CheckpointDirty,BadSectors,BadCheckpoints;
    /* Real timings in milliseconds, not injected test state. Recovery excludes
     * synchronous preparation and freezes on completion. Unsigned subtraction
     * handles one 32-bit tick wrap; intervals must remain below 2^32 ms. */
    uint32_t PrepareMs,RecoveryMs,RecoveryComplete,ScannedSectors;
    uint32_t LastWriteMs,MaxWriteMs,MaxQueueAgeMs,MaxServiceGapMs;
} ArchiveAppDebug;
extern volatile ArchiveAppDebug archiveAppDebug;

/* Call once after BootCounter_Init and RecordQueue_Init, before normal operation.
 * Preparation is startup-only synchronous; recovery runs cooperatively afterward.
 * Uses the existing Batch 2/3 archive geometry read from the validated files. */
/* bench: 1 = zero the whole archive at boot (flash once, then set back to 0) */
#ifndef ARCHIVE_WIPE_ON_BOOT
#define ARCHIVE_WIPE_ON_BOOT 1
#endif
extern volatile uint32_t archiveWipeSectors, archiveWipeFailed;
void Archive_App_Init(void);
/* Main-loop only, before MQTT_App_Update. Never blocks on SD or networking. */
void Archive_App_Update(uint32_t nowMs);
/* Return one stable archived record for MQTT; never returns the RAM queue front.
 * New transactions are refused after an eject request or storage failure. */
const OutgoingRecord_t *Archive_App_TakeUpload(void);
/* End transport ownership after disconnect/timeout; keep the SD record pending. */
void Archive_App_ReleaseUpload(void);
/* Called only after the existing ACK parser matches DSACK1:<key>.
 * Updates RAM progress; automatic batched checkpoints make it durable later. */
int Archive_App_Acknowledge(const char *key);
/* Stop accepting new records, flush queued records and progress, then declare safe.
 * Full/faulted storage may block flushing; never falsely declares SafeToRemove. */
void Archive_App_RequestEject(void);
/* For short requested UART reports only; never print during an active SD request. */
int Archive_App_CanReport(void);
#endif