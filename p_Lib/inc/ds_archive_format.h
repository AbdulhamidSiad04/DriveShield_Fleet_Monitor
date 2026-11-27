#ifndef DS_ARCHIVE_FORMAT_H
#define DS_ARCHIVE_FORMAT_H
#include <stddef.h>
#include <stdint.h>
#include "record_types.h"

/* V1 is an explicit wire layout; never write a C structure directly to SD. */
#define DSA_SECTOR_SIZE 512U
#define DSA_DATA_START 32U
#define DSA_DATA_END 508U
#define DSA_TELEMETRY_SIZE 76U
#define DSA_EVENT_SIZE 204U
#define DSA_CORNER_SIZE 223U
#define DSA_MAX_RECORD_SIZE DSA_CORNER_SIZE

/* All APIs are CPU-only: they do not mount, read, write or erase an SD card.
 * Caller supplies valid buffers of the stated sizes. Buffers must not overlap.
 * Segment ID is a physical ring-slot identifier; generation increases on reuse.
 * Sector index is relative to the segment file; zero is its header, data starts 1.
 */

/* CRC-32/ISO-HDLC: reflected 0xEDB88320, init/xorout FFFFFFFF. */
uint32_t DSA_Crc32(const uint8_t *data, size_t length);

/* Encode one frozen record. Returns byte count, or zero on invalid input/capacity.
 * Requires the identity-bearing record_types.h already used by reliable delivery.
 */
size_t DSA_Encode(const OutgoingRecord_t *record, uint8_t *out, size_t capacity);

/* Decode exactly one frame into a temporary object, then publish it on success.
 * Returns 1 on success; destination is unchanged on failure. */
int DSA_Decode(const uint8_t *frame, size_t length, OutgoingRecord_t *out);

/* Build/validate an immutable segment header. archiveId is a provisioned 16-byte
 * identifier for this card archive, not the installation_id used by cloud keys.
 * capacity includes the segment header; at least two sectors are required. */
int DSA_SegmentHeader(uint8_t sector[512], const uint8_t archiveId[16],
                      uint64_t segmentId, uint64_t generation, uint32_t capacity);
int DSA_CheckSegment(const uint8_t sector[512], const uint8_t archiveId[16],
                     uint64_t segmentId, uint64_t generation, uint32_t capacity);

/* Begin an in-RAM data sector. Add complete frames; seal once before writing.
 * No record crosses a sector. Do not append to or rewrite a committed sector. */
int DSA_Begin(uint8_t sector[512], uint64_t segmentId,
              uint64_t generation, uint32_t sectorIndex);
int DSA_Add(uint8_t sector[512], const OutgoingRecord_t *record);
int DSA_Seal(uint8_t sector[512]);

/* Validate CRC, expected location/generation, framing, payloads and zero padding.
 * Caller must supply expected values from a validated segment; CRC alone cannot
 * distinguish old sectors left by a previous lap of the ring. */
int DSA_CheckData(const uint8_t sector[512], uint64_t segmentId,
                  uint64_t generation, uint32_t sectorIndex);

/* Extract a record by index from a structurally valid CRC-protected sector.
 * First call DSA_CheckData with expected location values to reject stale data. */
int DSA_Get(const uint8_t sector[512], uint16_t recordIndex, OutgoingRecord_t *out);
#endif
