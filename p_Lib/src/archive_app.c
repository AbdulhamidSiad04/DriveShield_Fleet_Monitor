#include "archive_app.h"
#include "archive_port.h"
#include "record_queue.h"
#include "record_identity.h"
#include "sd_spi.h"
#include "sd_async.h"
#include "system_time.h"
#include <string.h>

/* Match the prepared archive. Increase file sizes with prepare_archive.py while
 * keeping this count aligned. Test UUID is inherited from your passed tests.
 * One firmware/configuration owns this archive; it is not an authentication key. */
#define ARCHIVE_SEGMENTS 8U
#define ARCHIVE_FLUSH_MS 2000U
#define ARCHIVE_CHECKPOINT_MS 30000U
#define ARCHIVE_CHECKPOINT_ACKS 20U
static const uint8_t archiveId[16] = {
    0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
    0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff
};
volatile ArchiveAppDebug archiveAppDebug;
volatile uint32_t archiveWipeSectors, archiveWipeFailed; // bench wipe results
static AS_Store store;
static OutgoingRecord_t staged[6];
static uint16_t writingCount;
static uint64_t expectedSaved, checkpointAckCount;
static uint32_t checkpointStartedMs;
static uint8_t initialized, uploadActive, ejectRequested;
static uint8_t measuredUpdate;
static uint32_t recoveryStartedMs,lastUpdateMs,writeStartedMs;

/* Observe actual scheduling and recovery. This never changes storage decisions.
 * A debugger halt or requested blocking UART report can inflate the maximum gap;
 * measure uninterrupted runs when evaluating scheduling performance. */
static void Measure(uint32_t nowMs)
{
    if(measuredUpdate) {
        uint32_t gap=nowMs-lastUpdateMs;
        if(gap>archiveAppDebug.MaxServiceGapMs)archiveAppDebug.MaxServiceGapMs=gap;
    }
    measuredUpdate=1;
    lastUpdateMs=nowMs;
    archiveAppDebug.ScannedSectors=store.Debug.ScannedSectors;
    if(!archiveAppDebug.RecoveryComplete && archiveAppDebug.State!=ARCHIVE_STORAGE_FAULT &&
       archiveAppDebug.State!=ARCHIVE_QUEUE_FAULT) {
        archiveAppDebug.RecoveryMs=nowMs-recoveryStartedMs;
        if(store.Debug.Ready)archiveAppDebug.RecoveryComplete=1;
    }
    const OutgoingRecord_t *front=RecordQueue_Peek();
    if(front) {
        uint32_t age=nowMs-front->EnqueuedMs;
        if(age>archiveAppDebug.MaxQueueAgeMs)archiveAppDebug.MaxQueueAgeMs=age;
    }
}

/* Mirror real state once per main-loop pass; no diagnostic state drives the FSM. */
static void Refresh(void)
{
    RecordQueueStats_t q;
    RecordQueue_GetStats(&q);
    archiveAppDebug.QueueDepth=q.Depth;
    archiveAppDebug.WritingRecords=writingCount;
    archiveAppDebug.UploadActive=uploadActive;
    archiveAppDebug.Ready=store.Debug.Ready;
    archiveAppDebug.StoreFault=store.Debug.Fault;
    archiveAppDebug.Saved=store.Debug.SavedRecords;
    archiveAppDebug.Recovered=store.Debug.RecoveredRecords;
    archiveAppDebug.Pending=store.Debug.PendingRecords;
    archiveAppDebug.CloudAcknowledged=store.Debug.AcknowledgedRecords;
    archiveAppDebug.Checkpoints=store.Debug.Checkpoints;
    archiveAppDebug.CheckpointDirty=store.Debug.CheckpointDirty;
    archiveAppDebug.BadSectors=store.Debug.BadSectors;
    archiveAppDebug.BadCheckpoints=store.Debug.BadCheckpoints;
    archiveAppDebug.Full=store.Debug.Full;
    uint32_t total=0,used=0;
    for(uint32_t i=0;i<store.Config.Count;++i) {
        total+=store.Config.Capacity[i]-1U;
        if(i<store.WriteFile) used+=store.Config.Capacity[i]-1U;
        else if(i==store.WriteFile)used+=store.WriteSector-1U;
    }
    archiveAppDebug.TotalSectors=total;
    archiveAppDebug.UsedSectors=used;
    archiveAppDebug.UsagePercent=total?(uint32_t)((uint64_t)used*100U/total):0;
    archiveAppDebug.CapacityWarning=archiveAppDebug.UsagePercent>=90?90:
                                    archiveAppDebug.UsagePercent>=70?70:0;
    archiveAppDebug.EjectBlocked=ejectRequested && q.Depth &&
        (store.Debug.Full || !store.Debug.Ready);
}

/* All hardware/filesystem preparation happens before the cooperative main loop.
 * A missing card leaves the queue intact; no alternate owner publishes it. */
void Archive_App_Init(void)
{
    if(initialized) return;
    initialized=1;
    archiveAppDebug.State=ARCHIVE_STARTING;
    AS_Config config;
    uint32_t prepareStartedMs=SystemTime_GetMs();
    SD_SPI_Hardware_Init();
    if(!AP_Prepare(archiveId,ARCHIVE_SEGMENTS,&config)) {
        archiveAppDebug.PrepareMs=SystemTime_GetMs()-prepareStartedMs;
        archiveAppDebug.PrepareFault=archivePortDebug.Fault;
        archiveAppDebug.State=ARCHIVE_STORAGE_FAULT;
        Refresh();
        return;
    }
#if ARCHIVE_WIPE_ON_BOOT
    // one-shot bench wipe: zero every record and journal sector so the card
    // looks freshly prepared. headers (sector 0) are left alone.
    // flash this ONCE, then set ARCHIVE_WIPE_ON_BOOT back to 0 and reflash.
    {
        static uint8_t zero[512];
        archiveWipeFailed=0;archiveWipeSectors=0;
        for(uint32_t file=0;file<=config.Count&&!archiveWipeFailed;++file) {
            uint32_t sectors=file<config.Count?config.Capacity[file]:AJ_FILE_SECTORS;
            for(uint32_t sector=1;sector<sectors;++sector) {
                uint32_t start=SystemTime_GetMs();int result;
                do {
                    result=config.Transfer(config.Context,file,sector,zero,1,SystemTime_GetMs());
                } while(result==0&&(uint32_t)(SystemTime_GetMs()-start)<2000U);
                if(result!=1){archiveWipeFailed=1;break;}
                ++archiveWipeSectors;
            }
        }
        if(archiveWipeFailed) {
            archiveAppDebug.State=ARCHIVE_STORAGE_FAULT;
            Refresh();
            return;
        }
    }
#endif
    recoveryStartedMs=SystemTime_GetMs();
    archiveAppDebug.PrepareMs=recoveryStartedMs-prepareStartedMs;
    AS_Init(&store,&config);
    Refresh();
}

/* Admit an MQTT transaction only from the independent, already committed SD copy. */
const OutgoingRecord_t *Archive_App_TakeUpload(void)
{
    if(!initialized || ejectRequested || uploadActive ||
       archiveAppDebug.State!=ARCHIVE_RUNNING || !store.Debug.Ready) return NULL;
    const OutgoingRecord_t *record=AS_Pending(&store);
    if(record) uploadActive=1;
    return record;
}

/* A retry reuses AS_Pending's frozen identity. No archive/queue entry is removed. */
void Archive_App_ReleaseUpload(void)
{
    uploadActive=0;
}

/* Verify ownership a second time at the storage boundary. If a card fault occurred
 * after publication, accept the cloud result but retain SD progress for replay on
 * restart. AckNotCheckpointed exposes this case; it cannot retire the RAM queue. */
int Archive_App_Acknowledge(const char *key)
{
    const OutgoingRecord_t *record=AS_Pending(&store);
    char expected[RECORD_IDENTITY_CAPACITY];
    if(!uploadActive || !record || !key ||
       !RecordIdentity_Build(&record->Identity,record->QueueSequence,expected,sizeof(expected)) ||
       strcmp(expected,key)) return 0;
    if(!AS_Acknowledge(&store,&record->Identity,record->QueueSequence)) {
        if(store.Debug.Ready) return 0;
        ++archiveAppDebug.AckNotCheckpointed;
    }
    uploadActive=0;
    return 1;
}

/* Closing admission gives the writer a finite queue to flush. CAN/GPS processing
 * continues, but rejected new telemetry/events remain visible in queue counters. */
void Archive_App_RequestEject(void)
{
    if(!initialized || archiveAppDebug.State==ARCHIVE_SAFE) return;
    ejectRequested=1;
    RecordQueue_SetAccepting(0);
    if(archiveAppDebug.State==ARCHIVE_RUNNING || archiveAppDebug.State==ARCHIVE_STARTING)
        archiveAppDebug.State=ARCHIVE_EJECTING;
}

/* No asynchronous card request may be interrupted by blocking debug UART output. */
int Archive_App_CanReport(void)
{
    return sdAsyncDebug.State==SD_ASYNC_IDLE || sdAsyncDebug.State==SD_ASYNC_FAILED;
}

/* Complete queue ownership transfer only after the whole sector is read back.
 * Every staged entry remains in the RAM ring throughout the asynchronous write. */
static int CommitWritten(uint32_t nowMs)
{
    if(!writingCount || store.Debug.State!=AS_IDLE || store.Debug.SavedRecords<expectedSaved)
        return 1;
    for(uint16_t i=0;i<writingCount;++i) {
        const OutgoingRecord_t *front=RecordQueue_Peek();
        if(!front || front->QueueSequence!=staged[i].QueueSequence ||
           front->Identity.Boot!=staged[i].Identity.Boot ||
           memcmp(front->Identity.Installation,staged[i].Identity.Installation,16) ||
           !RecordQueue_Commit(staged[i].QueueSequence)) {
            archiveAppDebug.State=ARCHIVE_QUEUE_FAULT;
            RecordQueue_SetAccepting(0);
            return 0;
        }
    }
    archiveAppDebug.LastWriteMs=nowMs-writeStartedMs;
    if(archiveAppDebug.LastWriteMs>archiveAppDebug.MaxWriteMs)
        archiveAppDebug.MaxWriteMs=archiveAppDebug.LastWriteMs;
    writingCount=0;
    return 1;
}

/* Pack immutable queue entries into one sector. Events force a prompt flush;
 * telemetry flushes at a 2-second age limit, capacity pressure, or an eject.
 * Returns 1 when a write starts, 0 when nothing is due, -1 on invalid record data. */
static int StartWrite(uint32_t nowMs)
{
    uint16_t count=0;
    size_t used=0;
    uint8_t event=0,full=0;
    const OutgoingRecord_t *front=RecordQueue_Peek();
    if(!front || store.Debug.Full) return 0;
    while(count<6) {
        const OutgoingRecord_t *record=RecordQueue_PeekAt(count);
        if(!record) break;
        size_t size;
        if(record->Type==RECORD_TYPE_TELEMETRY) size=DSA_TELEMETRY_SIZE;
        else if(record->Type==RECORD_TYPE_DRIVING_EVENT) size=DSA_EVENT_SIZE;
        else if(record->Type==RECORD_TYPE_CORNERING) size=DSA_CORNER_SIZE;
        else return -1;
        if(used+size>476U) {full=1;break;}
        staged[count++]=*record;
        used+=size;
        if(record->Type!=RECORD_TYPE_TELEMETRY) event=1;
    }
    if(!ejectRequested && !event && !full && count<6 &&
       (uint32_t)(nowMs-front->EnqueuedMs)<ARCHIVE_FLUSH_MS) return 0;
    expectedSaved=store.Debug.SavedRecords+count;
    if(!AS_Append(&store,staged,count)) return -1;
    writeStartedMs=nowMs;
    writingCount=count;
    return 1;
}

/* Writer/checkpoint scheduling is independent of network latency. Checkpoints get
 * a bounded scheduling opportunity before another write, preventing starvation.
 * Upload reads start only when no write is currently due. */
void Archive_App_Update(uint32_t nowMs)
{
    if(!initialized) return;
    Measure(nowMs);
    if(archiveAppDebug.State==ARCHIVE_SAFE ||
       archiveAppDebug.State==ARCHIVE_STORAGE_FAULT ||
       archiveAppDebug.State==ARCHIVE_QUEUE_FAULT) {Refresh();return;}
    AS_Poll(&store,nowMs);
    Measure(nowMs);
    if(store.Debug.Fault) {
        archiveAppDebug.State=ARCHIVE_STORAGE_FAULT;
        Refresh();return;
    }
    if(!CommitWritten(nowMs)) {Refresh();return;}
    if(!store.Debug.Ready || store.Debug.State!=AS_IDLE) {Refresh();return;}
    archiveAppDebug.State=ejectRequested?ARCHIVE_EJECTING:ARCHIVE_RUNNING;

    /* An in-flight MQTT exchange may still produce a valid ACK during eject.
     * Finish that exchange before the final checkpoint and safe indication. */
    if(store.Debug.CheckpointDirty &&
       ((!uploadActive && ejectRequested) || !store.Debug.PendingRecords ||
        store.Debug.AcknowledgedRecords-checkpointAckCount>=ARCHIVE_CHECKPOINT_ACKS ||
        (uint32_t)(nowMs-checkpointStartedMs)>=ARCHIVE_CHECKPOINT_MS)) {
        if(AS_RequestCheckpoint(&store)) {
            checkpointStartedMs=nowMs;
            checkpointAckCount=store.Debug.AcknowledgedRecords;
            Refresh();return;
        }
        if(store.Debug.Fault) {
            archiveAppDebug.State=ARCHIVE_STORAGE_FAULT;
            Refresh();return;
        }
    }
    int started=StartWrite(nowMs);
    if(started<0) {
        archiveAppDebug.State=ARCHIVE_QUEUE_FAULT;
        RecordQueue_SetAccepting(0);
        Refresh();return;
    }
    if(started) {Refresh();return;}
    if(ejectRequested) {
        if(!RecordQueue_Peek() && !writingCount && !uploadActive &&
           !store.Debug.CheckpointDirty) {
            archiveAppDebug.State=ARCHIVE_SAFE;
            archiveAppDebug.SafeToRemove=1;
        }
    } else if(!AS_Pending(&store) && store.Debug.PendingRecords) {
        (void)AS_RequestPending(&store);
    }
    Refresh();
}