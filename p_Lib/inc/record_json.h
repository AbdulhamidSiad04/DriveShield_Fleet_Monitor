#ifndef RECORD_JSON_H
#define RECORD_JSON_H
#include <stddef.h>
#include "record_types.h"

/* Returns payload length, excluding NUL; zero means rejected/too large. */
size_t RecordJson_Encode(const OutgoingRecord_t *record, char *out, size_t size);
#endif
