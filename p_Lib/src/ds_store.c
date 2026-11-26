#include "ds_store.h"
#include <stddef.h>
#include <string.h>
#include <limits.h>

volatile DS_StoreDebug dsStoreDebug;

/** @brief Reads a little-endian integer without requiring aligned addresses. */
static uint32_t Get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
/** @brief Encodes a 32-bit integer in the portable on-card format. */
static void Put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(value >> (8U * i));
}
/** @brief Decodes the 64-bit slot generation, independent of MCU alignment. */
static uint64_t Get64(const uint8_t *p)
{
    return Get32(p) | ((uint64_t)Get32(p + 4) << 32);
}
/** @brief Stores the 64-bit slot generation as two little-endian words. */
static void Put64(uint8_t *p, uint64_t value)
{
    Put32(p, (uint32_t)value);
    Put32(p + 4, (uint32_t)(value >> 32));
}
/** @brief Computes CRC-32 to detect damaged metadata and payloads. */
uint32_t DS_Crc32(const void *bytes, uint32_t length)
{
    const uint8_t *p = bytes;
    uint32_t crc = 0xFFFFFFFFUL;
    while (length--)
    {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
    }
    return crc ^ 0xFFFFFFFFUL;
}
/** @brief Validates key syntax and bounded payload framing without changing it. */
int DS_PacketValid(const DS_Packet *p)
{
    unsigned i = 0;
    if (!p || !p->length || p->length >= DS_JSON_CAP || p->kind > 1U ||
        p->json[p->length] != '\0' || memchr(p->json, 0, p->length)) return 0;
    // Installation ID is exactly 32 lowercase hexadecimal characters.
    for (; i < 32; i++)
        if (!((p->key[i] >= '0' && p->key[i] <= '9') ||
              (p->key[i] >= 'a' && p->key[i] <= 'f'))) return 0;
    // Boot and sequence are nonzero uint32 values, with no leading zeros.
    for (unsigned part = 0; part < 2; part++)
    {
        uint32_t number = 0;
        unsigned digits = 0;
        if (i >= DS_KEY_CAP || p->key[i++] != '#') return 0;
        if (i >= DS_KEY_CAP || p->key[i] < '1' || p->key[i] > '9') return 0;
        while (i < DS_KEY_CAP && p->key[i] >= '0' && p->key[i] <= '9')
        {
            unsigned digit = (unsigned)(p->key[i++] - '0');
            if (++digits > 10 || number > (UINT32_MAX - digit) / 10U) return 0;
            number = number * 10U + digit;
        }
    }
    return i < DS_KEY_CAP && p->key[i] == '\0';
}
/** @brief Counts occupied slots; never infers delivery from an MQTT publish. */
uint32_t DS_StorePending(const DS_Store *s)
{
    uint32_t count = 0;
    for (unsigned i = 0; i < DS_STORE_SLOTS; i++) count += s->pending[i] != 0;
    return count;
}
/** @brief Completes an operation; faults disable the store until restart. */
static void Finish(DS_Store *s, int result)
{
    s->op = DS_STORE_IDLE;
    s->result = (int8_t)result;
    if (result < 0) s->ready = 0;
    dsStoreDebug.Pending = DS_StorePending(s);
    dsStoreDebug.State = s->op;
}
/** @brief Handles an I/O result without advancing a BUSY operation. */
static int CheckIo(DS_Store *s, DS_IOResult result)
{
    if (result == DS_IO_BUSY) { dsStoreDebug.BusyPolls++; return 0; }
    if (result != DS_IO_OK) { dsStoreDebug.IoErrors++; Finish(s, -1); return 0; }
    return 1;
}
/** @brief Reads into the same sector buffer on every BUSY retry. */
static int ReadSector(DS_Store *s, uint32_t sector)
{
    if (!CheckIo(s, s->io.read(s->io.context, sector, s->sector))) return 0;
    dsStoreDebug.Reads++;
    return 1;
}
/** @brief Writes the stable sector buffer; counts completed writes only. */
static int WriteSector(DS_Store *s, uint32_t sector)
{
    if (!CheckIo(s, s->io.write(s->io.context, sector, s->sector))) return 0;
    dsStoreDebug.Writes++;
    return 1;
}
/** @brief Waits for the adapter's ordering/completion boundary. */
static int SyncMedia(DS_Store *s)
{
    if (!CheckIo(s, s->io.sync(s->io.context))) return 0;
    dsStoreDebug.Syncs++;
    return 1;
}
/** @brief Accepts metadata only if magic, version, generation and CRC agree. */
static int ValidMeta(const uint8_t *b, const char *magic)
{
    return !memcmp(b, magic, 4) && Get32(b + 4) == 1U &&
           Get64(b + 8) != 0U && Get32(b + 508) == DS_Crc32(b, 508);
}
/** @brief Builds a commit header (DSR1) or delivered checkpoint (DSA1). */
static void Header(DS_Store *s, const char *magic)
{
    memset(s->sector, 0, sizeof(s->sector));
    memcpy(s->sector, magic, 4);
    Put32(s->sector + 4, 1U);
    Put64(s->sector + 8, s->activeGeneration);
    if (!memcmp(magic, "DSR1", 4))
    {
        Put32(s->sector + 16, s->packet.length);
        Put32(s->sector + 20, s->packet.kind);
        memcpy(s->sector + 24, s->packet.key, DS_KEY_CAP);
        Put32(s->sector + 80, DS_Crc32(s->packet.json, s->packet.length));
    }
    Put32(s->sector + 508, DS_Crc32(s->sector, 508));
}
/** @brief Starts boot recovery; does not erase or rewrite any card sector. */
void DS_StoreMount(DS_Store *s, const DS_BlockIO *io)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    memset((void *)&dsStoreDebug, 0, sizeof(dsStoreDebug));
    s->nextGeneration = 1U;
    s->op = DS_STORE_MOUNT;
    if (!io || !io->read || !io->write || !io->sync) { Finish(s, -1); return; }
    s->io = *io;
}
/** @brief Allows a new request only when mounted and no operation is active. */
static int Idle(const DS_Store *s)
{
    return s && s->ready && s->op == DS_STORE_IDLE;
}
/** @brief Reserves a free slot and retains an immutable packet copy for saving. */
int DS_StoreAppend(DS_Store *s, const DS_Packet *p)
{
    unsigned i;
    if (!Idle(s) || !DS_PacketValid(p) || s->nextGeneration == UINT64_MAX) return 0;
    for (i = 0; i < DS_STORE_SLOTS; i++)
    {
        unsigned slot = (s->cursor + i) % DS_STORE_SLOTS;
        if (!s->pending[slot]) { s->slot = (uint16_t)slot; break; }
    }
    if (i == DS_STORE_SLOTS) { dsStoreDebug.Full++; return 0; }
    s->packet = *p;
    // Zero unused tails so unspecified RAM bytes never become on-card padding.
    size_t keyLength = strlen(s->packet.key);
    memset(s->packet.key + keyLength, 0, DS_KEY_CAP - keyLength);
    memset(s->packet.json + s->packet.length, 0, DS_JSON_CAP - s->packet.length);
    s->activeGeneration = s->nextGeneration++;
    // Prepare once; asynchronous retries must only advance the active transfer.
    memcpy(s->sector, s->packet.json, DS_SECTOR_SIZE);
    s->phase = 0; s->block = 0; s->result = 0; s->op = DS_STORE_APPEND;
    return 1;
}
/** @brief Selects the smallest pending generation to preserve saved order. */
int DS_StoreReadOldest(DS_Store *s)
{
    uint64_t oldest = UINT64_MAX;
    unsigned found = DS_STORE_SLOTS;
    if (!Idle(s)) return 0;
    for (unsigned i = 0; i < DS_STORE_SLOTS; i++)
        if (s->pending[i] && s->generation[i] < oldest)
        { oldest = s->generation[i]; found = i; }
    if (found == DS_STORE_SLOTS) return 0;
    s->slot = (uint16_t)found; s->activeGeneration = oldest;
    s->phase = 0; s->block = 0; s->result = 0; s->op = DS_STORE_READ;
    return 1;
}
/** @brief Starts an ACK checkpoint only for the exact still-pending slot version. */
int DS_StoreAck(DS_Store *s, uint16_t slot, uint64_t generation)
{
    if (!Idle(s) || slot >= DS_STORE_SLOTS || !s->pending[slot] ||
        !generation || s->generation[slot] != generation) return 0;
    s->slot = slot; s->activeGeneration = generation;
    // Build the checkpoint and its CRC once, before starting its write.
    Header(s, "DSA1");
    s->phase = 0; s->result = 0; s->op = DS_STORE_ACK;
    return 1;
}
/**
 * @brief Scans commit headers and ACK sectors without changing storage.
 * Invalid/incomplete headers are not committed records. A checkpoint retires
 * a slot only when its generation exactly matches that slot's commit header.
 * Both metadata types advance the next generation to avoid stale ACK reuse.
 */
static void MountStep(DS_Store *s)
{
    if (s->phase == 0)
    {
        if (!ReadSector(s, (uint32_t)s->scan * DS_SLOT_SECTORS)) return;
        if (ValidMeta(s->sector, "DSR1"))
        {
            uint64_t generation = Get64(s->sector + 8);
            if (generation == UINT64_MAX) { Finish(s, -1); return; }
            s->generation[s->scan] = generation; s->pending[s->scan] = 1;
            if (generation >= s->nextGeneration) s->nextGeneration = generation + 1U;
        }
        s->phase = 1;
        return;
    }
    if (!ReadSector(s, (uint32_t)s->scan * DS_SLOT_SECTORS + 5U)) return;
    if (ValidMeta(s->sector, "DSA1"))
    {
        uint64_t generation = Get64(s->sector + 8);
        if (generation == UINT64_MAX) { Finish(s, -1); return; }
        if (generation >= s->nextGeneration) s->nextGeneration = generation + 1U;
        if (generation == s->generation[s->scan]) s->pending[s->scan] = 0;
    }
    s->phase = 0;
    if (++s->scan == DS_STORE_SLOTS)
    {
        s->ready = 1;
        dsStoreDebug.Recovered = DS_StorePending(s);
        Finish(s, 1);
    }
}
/**
 * @brief Saves payload first, commit header last, then reads everything back.
 * Only free/acknowledged slots are reused. A cut during payload writing cannot
 * turn the previous slot's ACK into an ACK for the new generation.
 */
static void AppendStep(DS_Store *s, uint32_t base)
{
    switch (s->phase)
    {
    case 0:
        if (!WriteSector(s, base + 1U + s->block)) return;
        if (++s->block == 4) s->phase = 1;
        else
        {
            // The previous transfer is finished, so prepare the next buffer now.
            memcpy(s->sector, s->packet.json + 512U * s->block, DS_SECTOR_SIZE);
        }
        break;
    case 1:
        if (SyncMedia(s))
        {
            // CRC calculation happens once, before the header transfer begins.
            Header(s, "DSR1");
            s->phase = 2;
        }
        break;
    case 2:
        // BUSY retries reuse the prepared header without recalculating its CRC.
        if (WriteSector(s, base)) s->phase = 3;
        break;
    case 3:
        if (SyncMedia(s)) s->phase = 4;
        break;
    case 4:
        if (!ReadSector(s, base)) return;
        if (!ValidMeta(s->sector, "DSR1") ||
            Get64(s->sector + 8) != s->activeGeneration ||
            Get32(s->sector + 16) != s->packet.length ||
            Get32(s->sector + 20) != s->packet.kind ||
            memcmp(s->sector + 24, s->packet.key, DS_KEY_CAP) ||
            Get32(s->sector + 80) != DS_Crc32(s->packet.json, s->packet.length))
        { dsStoreDebug.CrcErrors++; Finish(s, -1); return; }
        s->block = 0; s->phase = 5;
        break;
    default:
        if (!ReadSector(s, base + 1U + s->block)) return;
        if (memcmp(s->sector, s->packet.json + 512U * s->block, 512))
        { dsStoreDebug.CrcErrors++; Finish(s, -1); return; }
        if (++s->block == 4)
        {
            s->generation[s->slot] = s->activeGeneration;
            s->pending[s->slot] = 1;
            s->cursor = (uint16_t)((s->slot + 1U) % DS_STORE_SLOTS);
            dsStoreDebug.Saved++;
            Finish(s, 1);
        }
        break;
    }
}
/** @brief Loads original metadata and JSON, then validates payload framing/CRC. */
static void ReadStep(DS_Store *s, uint32_t base)
{
    if (s->phase == 0)
    {
        if (!ReadSector(s, base)) return;
        if (!ValidMeta(s->sector, "DSR1") ||
            Get64(s->sector + 8) != s->activeGeneration ||
            Get32(s->sector + 16) >= DS_JSON_CAP || Get32(s->sector + 20) > 1U)
        { dsStoreDebug.CrcErrors++; Finish(s, -1); return; }
        memset(&s->packet, 0, sizeof(s->packet));
        s->packet.length = (uint16_t)Get32(s->sector + 16);
        s->packet.kind = (uint8_t)Get32(s->sector + 20);
        memcpy(s->packet.key, s->sector + 24, DS_KEY_CAP);
        s->payloadCrc = Get32(s->sector + 80);
        s->phase = 1;
        return;
    }
    if (!ReadSector(s, base + 1U + s->block)) return;
    memcpy(s->packet.json + 512U * s->block, s->sector, 512);
    if (++s->block == 4)
    {
        if (!DS_PacketValid(&s->packet) ||
            DS_Crc32(s->packet.json, s->packet.length) != s->payloadCrc)
        { dsStoreDebug.CrcErrors++; Finish(s, -1); }
        else Finish(s, 1);
    }
}
/** @brief Writes and verifies the ACK checkpoint before freeing the slot. */
static void AckStep(DS_Store *s, uint32_t base)
{
    if (s->phase == 0)
    {
        // DS_StoreAck prepared the checkpoint before this operation started.
        if (WriteSector(s, base + 5U)) s->phase = 1;
    }
    else if (s->phase == 1)
    {
        if (SyncMedia(s)) s->phase = 2;
    }
    else if (ReadSector(s, base + 5U))
    {
        if (!ValidMeta(s->sector, "DSA1") ||
            Get64(s->sector + 8) != s->activeGeneration)
        { dsStoreDebug.CrcErrors++; Finish(s, -1); return; }
        s->pending[s->slot] = 0;
        dsStoreDebug.Acknowledged++;
        Finish(s, 1);
    }
}
/** @brief Dispatches one bounded storage step; no loop waits for SD completion. */
void DS_StoreUpdate(DS_Store *s)
{
    if (!s || s->op == DS_STORE_IDLE) return;
    dsStoreDebug.State = s->op;
    dsStoreDebug.Phase = s->phase;
    dsStoreDebug.Slot = (s->op == DS_STORE_MOUNT) ? s->scan : s->slot;
    uint32_t base = (uint32_t)s->slot * DS_SLOT_SECTORS;
    switch (s->op)
    {
    case DS_STORE_MOUNT: MountStep(s); break;
    case DS_STORE_APPEND: AppendStep(s, base); break;
    case DS_STORE_READ: ReadStep(s, base); break;
    case DS_STORE_ACK: AckStep(s, base); break;
    default: Finish(s, -1); break;
    }
}
