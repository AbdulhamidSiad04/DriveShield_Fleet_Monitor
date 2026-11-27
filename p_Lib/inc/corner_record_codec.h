#ifndef CORNER_RECORD_CODEC_H
#define CORNER_RECORD_CODEC_H
#include "record_types.h"
#include <stddef.h>
/* New type=2, frame version=2. Old telemetry/event formats remain version=1. */
size_t CornerRecord_Encode(const OutgoingRecord_t *, uint8_t *, size_t);
int CornerRecord_Decode(const uint8_t *, size_t, OutgoingRecord_t *);
#endif
