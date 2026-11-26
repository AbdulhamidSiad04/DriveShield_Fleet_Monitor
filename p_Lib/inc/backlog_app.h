#ifndef BACKLOG_APP_H
#define BACKLOG_APP_H

#include <stddef.h>
#include <stdint.h>
#include "record_queue.h"
#include "ds_store.h" /* Replay exposes a read-only, original saved packet. */

/* Faults latch until restart; automatic retries must not hide uncertain writes. */
typedef enum
{
    BACKLOG_APP_FAULT_NONE = 0,
    BACKLOG_APP_FAULT_PREPARE,
    BACKLOG_APP_FAULT_STORE,
    BACKLOG_APP_FAULT_PACKET,
    BACKLOG_APP_FAULT_QUEUE
} BacklogAppFault_t;

/* RAM-only replay progress; the on-card pending marker remains authoritative. */
typedef enum
{
    BACKLOG_REPLAY_IDLE = 0,
    BACKLOG_REPLAY_READING,
    BACKLOG_REPLAY_READY,
    BACKLOG_REPLAY_PUBLISHING,
    BACKLOG_REPLAY_CHECKPOINT
} BacklogReplayState_t;

/* Runtime evidence only: no injected scenarios or synthetic records. */
typedef struct
{
    uint32_t Ready;          /* Recovery completed and storage is usable. */
    uint32_t Saving;         /* SD owns the RAM queue front until completion. */
    uint32_t Pending;        /* Saved/recovered records awaiting AWS delivery. */
    uint32_t Full;           /* Level: all 64 slots are occupied. */
    uint32_t SavedFromRam;   /* Verified SD saves followed by RAM removal. */
    uint32_t SaveFailures;   /* Append failures; source stays in RAM. */
    uint32_t ActiveSequence; /* RAM record currently reserved by SD. */
    BacklogAppFault_t Fault;
    BacklogReplayState_t ReplayState; /* Read, MQTT ownership, or ACK checkpoint. */
    uint32_t ReplayAttempts;  /* Packets handed to MQTT; retries count again. */
    uint32_t ReplayCommitted; /* Delivered checkpoints successfully verified. */
    uint32_t ReplayFailures;  /* Replay read/checkpoint errors, not MQTT retries. */
} BacklogAppDebug_t;

extern volatile BacklogAppDebug_t backlogAppDebug;

/**
 * @brief Prepares the existing SD outbox and starts recovery, once per boot.
 * Call after SysTick and BootCounter_Init, before CAN/GPS/ESP startup.
 * File mapping is synchronous startup work; recovery advances in Update.
 * deviceId must match the DSOUTBOX.BIN header and the telemetry topic device.
 * A preparation failure disables SD fallback but does not stop the application.
 */
void Backlog_App_Init(const char *deviceId);

/**
 * @brief Advances one storage step and commits RAM only after verified saving.
 * Call every main-loop pass, including while Wi-Fi connects or MQTT faults.
 * Also advances replay reads and delivered checkpoints without waiting.
 */
void Backlog_App_Update(void);

/** @brief Returns nonzero while SD reserves the RAM front. MQTT must then wait. */
uint8_t Backlog_App_OwnsFront(void);

/**
 * @brief Requests fallback for the current queue front; never removes it here.
 * Call only when MQTT no longer needs this entry for an active transaction.
 * For an already attempted publication, pass its exact JSON, length and key.
 * For a never-published record, pass NULL, 0, NULL to encode its frozen snapshot.
 * Returns 1 when accepted; 0 when unavailable/full/busy/invalid. The caller must
 * retain the record on rejection. All calls and queue consumers are main-only.
 */
uint8_t Backlog_App_SaveFront(const OutgoingRecord_t *record,
                             const char *publishedJson, size_t length,
                             const char *publishedKey);

/**
 * @brief Starts reading the oldest pending packet, or takes it once ready.
 * NULL means unavailable, empty or still reading; keep servicing Update.
 * A returned packet is CRC-checked and reserved for ONE MQTT transaction.
 * Copy it before calling ReleaseReplay or AcknowledgeReplay. Do not re-encode it.
 * While reserved, SaveFront cannot change the store's slot or packet buffer.
 */
const DS_Packet *Backlog_App_TakeReplay(void);

/**
 * @brief Releases a replay attempt WITHOUT marking it delivered.
 * Use on MQTT failure/disconnect/ACK timeout. The next attempt rereads the same
 * oldest pending record. An active SD read finishes safely before being dropped.
 * An ACK checkpoint already started is allowed to finish even if Wi-Fi is lost.
 */
void Backlog_App_ReleaseReplay(void);

/**
 * @brief Starts an exact-slot delivered checkpoint after a matching AWS ACK.
 * key must match the reserved packet. Returns 1 if checkpointing started.
 * Pending decreases and ReplayCommitted increases only after Update verifies it.
 * MQTT success alone must NEVER call this; its caller validates DSACK1 first.
 */
uint8_t Backlog_App_AcknowledgeReplay(const char *key);

#endif
