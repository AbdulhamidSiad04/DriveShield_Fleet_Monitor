#ifndef ARCHIVE_JOURNAL_H
#define ARCHIVE_JOURNAL_H
#include <stdint.h>
#define AJ_SLOTS 32U
#define AJ_FILE_SECTORS (AJ_SLOTS+1U)
/* A watermark names the LAST acknowledged record, not the next record.
 * Sector zero means no acknowledgement. Frame CRC binds the position to content. */
typedef struct {
    uint32_t Segment, Sector;
    uint16_t Record;
    uint32_t FrameCrc;
    uint64_t Generation;
} AJ_Cursor;
typedef struct { uint64_t Serial; AJ_Cursor Ack; } AJ_Entry;
/* Explicit little-endian field helpers shared with the adapter and store. */
uint64_t AJ_Get(const uint8_t *p, unsigned n);
void AJ_Put(uint8_t *p, uint64_t value, unsigned n);
/* Construct/verify the immutable journal descriptor. No filesystem I/O. */
void AJ_Header(uint8_t s[512], const uint8_t id[16]);
int AJ_CheckHeader(const uint8_t s[512], const uint8_t id[16]);
/* Encode or decode one checkpoint. Slot is zero-based, excluding descriptor.
 * A CRC-valid entry in the wrong rotation slot is rejected. */
void AJ_Encode(uint8_t s[512], const uint8_t id[16], const AJ_Entry *entry);
int AJ_Decode(const uint8_t s[512], const uint8_t id[16], unsigned slot, AJ_Entry *entry);
/* Compare only position; content/generation are validated separately. */
int AJ_Compare(const AJ_Cursor *a, const AJ_Cursor *b);
#endif
