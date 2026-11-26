#ifndef ARCHIVE_STORE_H
#define ARCHIVE_STORE_H
#include "ds_archive_format.h"
#include "archive_journal.h"
#define AS_MAX_SEGMENTS 8U
/* Callback: -1 failure, 0 BUSY, 1 completed; repeat identical arguments on BUSY.
 * file 0..Count-1 are segments; file Count is the journal. */
typedef int (*AS_Transfer)(void *context,uint32_t file,uint32_t sector,
                         uint8_t buffer[512],uint8_t writing,uint32_t nowMs);
typedef struct {
    uint8_t ArchiveId[16];uint32_t Count,Capacity[AS_MAX_SEGMENTS];
    uint64_t Generation[AS_MAX_SEGMENTS];AS_Transfer Transfer;void *Context;
} AS_Config;
typedef enum {AS_BOOT_JOURNAL,AS_BOOT_SCAN,AS_IDLE,AS_APPEND_WRITE,
 AS_APPEND_VERIFY,AS_PEEK_READ,AS_CHECKPOINT_WRITE,AS_CHECKPOINT_VERIFY,AS_FAILED} AS_State;
typedef enum {AS_OK,AS_BAD_CONFIG,AS_IO_ERROR,AS_VERIFY_ERROR,
 AS_BAD_CHECKPOINT,AS_SERIAL_EXHAUSTED,AS_RUNTIME_CORRUPTION,AS_TOO_DAMAGED} AS_Fault;
typedef struct {
    AS_State State;AS_Fault Fault;uint32_t Ready,Full,CheckpointDirty;
    uint32_t ScannedSectors,BadSectors,BadCheckpoints;
    uint64_t RecoveredRecords,PendingRecords,SavedRecords,AcknowledgedRecords,Checkpoints;
} AS_Debug;
/* One instance owns one port. Buffers stay stable until a transfer finishes.
 * PendingRecord is separate from I/O buffers so writers can run during an ACK wait. */
typedef struct {
    AS_Config Config;AS_Debug Debug;AJ_Entry Durable,Snapshot;AJ_Cursor Ack,Next,Lease;
    uint32_t File,Sector,JournalSlot,WriteFile,WriteSector;
    uint16_t AppendCount;uint8_t AckFound,Leased;
    /* Bounded quarantine list; fail closed beyond 32 damaged sectors. */
    uint32_t BadFile[32],BadSector[32];
    uint8_t Buffer[512],Verify[512];OutgoingRecord_t PendingRecord;
} AS_Store;
/* Initialize once with a prepared port, then call Poll until Ready or Fault.
 * Startup scans all data sectors, bounded to one sector operation per Poll call. */
void AS_Init(AS_Store *s,const AS_Config *config);
void AS_Poll(AS_Store *s,uint32_t nowMs);
/* Submit one sector's records (up to six telemetry or two events, or a mixture).
 * Copies immediately into the owned buffer. Acceptance is NOT a durable commit.
 * Wait for SavedRecords to advance before releasing the acquisition queue entries. */
int AS_Append(AS_Store *s,const OutgoingRecord_t *records,uint16_t count);
/* Request the oldest pending record. Poll until AS_Pending returns its stable copy.
 * A read lease does not block AS_Append. The caller must not modify that copy. */
int AS_RequestPending(AS_Store *s);
const OutgoingRecord_t *AS_Pending(const AS_Store *s);
/* Only call after matching application-level cloud ACK; validates frozen identity.
 * RAM progress advances immediately. RequestCheckpoint makes that progress durable.
 * On disconnect just keep the pending lease and retry the SAME record. */
int AS_Acknowledge(AS_Store *s,const BootIdentity_t *identity,uint32_t sequence);
/* Explicit batching: request after N ACKs / time interval / backlog drained.
 * During a checkpoint write, a newer ACK stays dirty for the next checkpoint. */
int AS_RequestCheckpoint(AS_Store *s);
#endif
