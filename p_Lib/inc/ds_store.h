#ifndef DS_STORE_H
#define DS_STORE_H
#include <stdint.h>

#define DS_SECTOR_SIZE 512U
#define DS_STORE_SLOTS 64U
#define DS_SLOT_SECTORS 6U
#define DS_STORE_SECTORS (DS_STORE_SLOTS * DS_SLOT_SECTORS)
#define DS_JSON_CAP 2048U
#define DS_KEY_CAP 55U

/** Original immutable record: key plus exact JSON bytes, never a rebuilt sample. */
typedef struct
{
    char key[DS_KEY_CAP];     // installation#boot#sequence, including terminator.
    uint8_t kind;            // 0: telemetry; 1: event.
    uint16_t length;         // JSON bytes, excluding its terminating NUL.
    char json[DS_JSON_CAP];  // Maximum payload length is 2047 bytes.
} DS_Packet;

/** Portable I/O status; an adapter converts the SD driver's result to this. */
typedef enum { DS_IO_ERROR = -1, DS_IO_BUSY = 0, DS_IO_OK = 1 } DS_IOResult;

/**
 * Storage-region callbacks, NOT arbitrary card-LBA access.
 * BUSY: repeat the same operation and buffer on the next update.
 * OK: operation completed according to the device's completion contract.
 * sync preserves ordering and completes previous writes; it cannot guarantee
 * protection against all internal flash-controller failures on sudden power loss.
 */
typedef struct
{
    void *context;
    DS_IOResult (*read)(void *, uint32_t sector, uint8_t *buffer);
    DS_IOResult (*write)(void *, uint32_t sector, const uint8_t *buffer);
    DS_IOResult (*sync)(void *);
} DS_BlockIO;

/** Current asynchronous store operation. IDLE means result can be inspected. */
typedef enum
{
    DS_STORE_IDLE = 0, DS_STORE_MOUNT, DS_STORE_APPEND,
    DS_STORE_READ, DS_STORE_ACK
} DS_StoreOp;

/** One main-loop-owned store. Allocate statically, not on a small task stack. */
typedef struct
{
    uint64_t generation[DS_STORE_SLOTS]; // Slot versions prevent stale ACK reuse.
    uint8_t pending[DS_STORE_SLOTS];     // Occupied until its ACK is checkpointed.
    DS_BlockIO io;
    DS_Packet packet;                   // Append copy or completed read result.
    uint8_t sector[DS_SECTOR_SIZE];     // Stable buffer retained during BUSY.
    uint64_t nextGeneration, activeGeneration;
    uint32_t payloadCrc;
    uint16_t slot, scan, cursor;
    uint8_t phase, block, ready;
    int8_t result;                      // 0: working, 1: success, -1: fault.
    DS_StoreOp op;
} DS_Store;

/** Real operation diagnostics. Recovered counts pending metadata candidates;
 * payload integrity is checked when each candidate is read. */
typedef struct
{
    uint32_t Reads, Writes, Syncs, BusyPolls, IoErrors, CrcErrors;
    uint32_t Recovered, Saved, Acknowledged, Full, Pending;
    uint32_t State, Phase, Slot;
} DS_StoreDebug;
extern volatile DS_StoreDebug dsStoreDebug;

/** @brief Standard reflected CRC-32 over length bytes (same as zlib.crc32). */
uint32_t DS_Crc32(const void *bytes, uint32_t length);
/** @brief Checks bounded key/length/kind/string framing; not a JSON parser. */
int DS_PacketValid(const DS_Packet *packet);
/** @brief Starts a boot-time scan. Call once, with no I/O already active. */
void DS_StoreMount(DS_Store *store, const DS_BlockIO *io);
/** @brief Advances at most one block-I/O callback; call from each main-loop pass. */
void DS_StoreUpdate(DS_Store *store);
/** @brief Copies a packet and starts saving. Returns 1 if accepted, 0 otherwise.
 * After acceptance, wait for op==IDLE and result==1 before releasing its source.
 * Full storage rejects new records rather than overwriting pending ones. */
int DS_StoreAppend(DS_Store *store, const DS_Packet *packet);
/** @brief Starts reading the oldest pending record. Returns 1 if accepted.
 * On successful completion, packet, slot and activeGeneration identify it. */
int DS_StoreReadOldest(DS_Store *store);
/** @brief Starts a delivered checkpoint for an exact slot version.
 * Production callers must invoke this only AFTER a matching AWS storage ACK.
 * Wait for successful completion before considering the slot reusable. */
int DS_StoreAck(DS_Store *store, uint16_t slot, uint64_t generation);
/** @brief Counts pending slots, including any whose payload has not yet been read. */
uint32_t DS_StorePending(const DS_Store *store);
#endif
