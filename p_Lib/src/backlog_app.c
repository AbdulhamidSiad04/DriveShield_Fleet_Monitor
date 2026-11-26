#include "backlog_app.h"
#include "backlog_port.h"
#include "ds_store.h"
#include "ds_store_sd.h"
#include "sd_spi.h"
#include "record_json.h"
#include "record_identity.h"
#include <string.h>

/* Static buffers survive cooperative updates and avoid a large stack allocation. */
static DS_Store store;
static DS_Packet packet;
static uint8_t initialized;
static uint8_t ownsFront;
static uint32_t reservedSequence;
static BacklogReplayState_t replayState;
static uint8_t discardReplayRead;
volatile BacklogAppDebug_t backlogAppDebug;

/** @brief Publishes current state without altering queue or storage ownership. */
static void Snapshot(void)
{
    backlogAppDebug.Ready = store.ready &&
        backlogAppDebug.Fault == BACKLOG_APP_FAULT_NONE;
    backlogAppDebug.Saving = ownsFront;
    /* The store refreshes this count on completion; do not rescan 64 slots
     * for every SPI byte while an asynchronous operation is still BUSY. */
    backlogAppDebug.Pending = dsStoreDebug.Pending;
    backlogAppDebug.Full = backlogAppDebug.Pending >= DS_STORE_SLOTS;
    backlogAppDebug.ActiveSequence = ownsFront ? reservedSequence : 0U;
    backlogAppDebug.ReplayState = replayState;
}

/** @brief Maps the existing file once; never formats or erases pending records. */
void Backlog_App_Init(const char *deviceId)
{
    /* A second initialization could discard in-flight ownership; ignore it. */
    if (initialized) return;
    initialized = 1U;
    SD_SPI_Hardware_Init();
    if (!BacklogPort_Prepare(deviceId))
    {
        backlogAppDebug.Fault = BACKLOG_APP_FAULT_PREPARE;
        Snapshot();
        return;
    }
    DS_StoreMount(&store, DS_StoreSD_GetIO());
    Snapshot();
}

/** @brief Keeps MQTT off the reserved front, including a queue-ownership fault. */
uint8_t Backlog_App_OwnsFront(void)
{
    return ownsFront;
}

/** @brief Freezes original identity/bytes before starting an asynchronous save. */
uint8_t Backlog_App_SaveFront(const OutgoingRecord_t *record,
                             const char *publishedJson, size_t length,
                             const char *publishedKey)
{
    if (!initialized || backlogAppDebug.Fault != BACKLOG_APP_FAULT_NONE ||
        !store.ready || store.op != DS_STORE_IDLE || ownsFront)
        return 0U;

    /* A packet already handed to MQTT pins the slot until ACK or release.
     * An unused READY packet may be discarded so offline RAM saves can proceed. */
    if (replayState == BACKLOG_REPLAY_PUBLISHING ||
        replayState == BACKLOG_REPLAY_CHECKPOINT) return 0U;

    /* Only the queue's current front can be reserved by this consumer. */
    if (!record || record != RecordQueue_Peek()) return 0U;
    Snapshot();
    if (backlogAppDebug.Full) return 0U;
    replayState = BACKLOG_REPLAY_IDLE;

    /* Never serialize current sensors here: use the immutable queued snapshot. */
    memset(&packet, 0, sizeof packet);
    if (!RecordIdentity_Build(&record->Identity, record->QueueSequence,
                              packet.key, sizeof packet.key))
        goto invalid_packet;

    if (record->Type == RECORD_TYPE_TELEMETRY) packet.kind = 0U;
    else if (record->Type == RECORD_TYPE_DRIVING_EVENT) packet.kind = 1U;
    else goto invalid_packet;

    if (publishedJson != NULL)
    {
        /* Reuse the exact attempted publication, even if its AWS ACK was lost. */
        if (!publishedKey || strcmp(publishedKey, packet.key) != 0 ||
            length == 0U || length >= sizeof packet.json)
            goto invalid_packet;
        memcpy(packet.json, publishedJson, length);
        packet.json[length] = '\0';
    }
    else
    {
        /* A partial publication argument set would silently rebuild old bytes. */
        if (publishedKey != NULL || length != 0U) goto invalid_packet;
        length = RecordJson_Encode(record, packet.json, sizeof packet.json);
    }

    if (length == 0U || length >= sizeof packet.json) goto invalid_packet;
    packet.length = (uint16_t)length;
    if (!DS_PacketValid(&packet)) goto invalid_packet;

    /* Accepted means STARTED, not saved. Keep the RAM front until readback ends. */
    if (!DS_StoreAppend(&store, &packet))
    {
        backlogAppDebug.SaveFailures++;
        backlogAppDebug.Fault = BACKLOG_APP_FAULT_STORE;
        Snapshot();
        return 0U;
    }
    reservedSequence = record->QueueSequence;
    ownsFront = 1U;
    Snapshot();
    return 1U;

invalid_packet:
    /* Stop repeating an invalid encoding every loop; leave the original in RAM. */
    backlogAppDebug.SaveFailures++;
    backlogAppDebug.Fault = BACKLOG_APP_FAULT_PACKET;
    Snapshot();
    return 0U;
}

/** @brief Reads oldest-first and hands MQTT the unchanged, validated SD packet. */
const DS_Packet *Backlog_App_TakeReplay(void)
{
    if (!initialized || backlogAppDebug.Fault != BACKLOG_APP_FAULT_NONE ||
        !store.ready || ownsFront || store.op != DS_STORE_IDLE) return NULL;

    if (replayState == BACKLOG_REPLAY_READY)
    {
        replayState = BACKLOG_REPLAY_PUBLISHING;
        backlogAppDebug.ReplayAttempts++;
        Snapshot();
        return &store.packet;
    }
    if (replayState != BACKLOG_REPLAY_IDLE || dsStoreDebug.Pending == 0U)
        return NULL;

    /* Starting a read is not a successful replay; Update must verify its CRC. */
    if (!DS_StoreReadOldest(&store))
    {
        backlogAppDebug.Fault = BACKLOG_APP_FAULT_STORE;
        backlogAppDebug.ReplayFailures++;
    }
    else
    {
        discardReplayRead = 0U;
        replayState = BACKLOG_REPLAY_READING;
    }
    Snapshot();
    return NULL;
}

/** @brief Cancels MQTT ownership without cancelling SPI or deleting SD data. */
void Backlog_App_ReleaseReplay(void)
{
    if (replayState == BACKLOG_REPLAY_CHECKPOINT) return;
    if (replayState == BACKLOG_REPLAY_READING)
    {
        /* Finish the active block transaction; do not change buffers mid-read. */
        discardReplayRead = 1U;
    }
    else
    {
        replayState = BACKLOG_REPLAY_IDLE;
    }
    Snapshot();
}

/** @brief Binds the accepted AWS ACK to the reserved slot and its generation. */
uint8_t Backlog_App_AcknowledgeReplay(const char *key)
{
    if (!key || backlogAppDebug.Fault != BACKLOG_APP_FAULT_NONE ||
        replayState != BACKLOG_REPLAY_PUBLISHING || !store.ready ||
        store.op != DS_STORE_IDLE || strcmp(key, store.packet.key) != 0)
        return 0U;

    /* Only this module can mutate this store; the reserved generation is stable. */
    if (!DS_StoreAck(&store, store.slot, store.activeGeneration))
    {
        backlogAppDebug.Fault = BACKLOG_APP_FAULT_STORE;
        backlogAppDebug.ReplayFailures++;
        Snapshot();
        return 0U;
    }
    replayState = BACKLOG_REPLAY_CHECKPOINT;
    Snapshot();
    return 1U;
}

/** @brief Advances recovery/saving once and handles each completion exactly once. */
void Backlog_App_Update(void)
{
    if (!initialized || backlogAppDebug.Fault != BACKLOG_APP_FAULT_NONE ||
        store.op == DS_STORE_IDLE) return;

    DS_StoreOp previous = store.op;
    DS_StoreUpdate(&store);
    if (previous != DS_STORE_IDLE && store.op == DS_STORE_IDLE)
    {
        if (store.result != 1)
        {
            if (previous == DS_STORE_APPEND) backlogAppDebug.SaveFailures++;
            if (previous == DS_STORE_READ || previous == DS_STORE_ACK)
                backlogAppDebug.ReplayFailures++;
            backlogAppDebug.Fault = BACKLOG_APP_FAULT_STORE;
            /* A failed/uncertain save never removes RAM. Online MQTT may retry;
             * a possible surviving SD copy keeps the same key for deduplication. */
            ownsFront = 0U;
            replayState = BACKLOG_REPLAY_IDLE;
        }
        else if (previous == DS_STORE_APPEND)
        {
            /* Readback succeeded. Remove only the exact entry reserved for SD. */
            if (!ownsFront || !RecordQueue_Commit(reservedSequence))
            {
                /* Unexpected second consumer: keep the ownership lock for review. */
                backlogAppDebug.Fault = BACKLOG_APP_FAULT_QUEUE;
            }
            else
            {
                backlogAppDebug.SavedFromRam++;
                ownsFront = 0U;
            }
        }
        else if (previous == DS_STORE_READ)
        {
            /* CRC/framing passed. Expose bytes only if MQTT still wants them. */
            replayState = discardReplayRead ? BACKLOG_REPLAY_IDLE :
                                             BACKLOG_REPLAY_READY;
            discardReplayRead = 0U;
        }
        else if (previous == DS_STORE_ACK)
        {
            /* Only verified persistent completion frees the slot for reuse. */
            backlogAppDebug.ReplayCommitted++;
            replayState = BACKLOG_REPLAY_IDLE;
        }
    }
    Snapshot();
}
