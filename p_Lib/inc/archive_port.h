#ifndef ARCHIVE_PORT_H
#define ARCHIVE_PORT_H
#include "archive_store.h"
#include "sd_async.h"
typedef enum {AP_NONE,AP_FATFS,AP_LAYOUT,AP_FRAGMENTED,AP_OVERLAP,AP_IO,AP_ARGUMENT} AP_Fault;
typedef struct {
    AP_Fault Fault;uint32_t Ready,File,ClusterChecks,FatFsResult,CleanupResult,Reads,Writes;
} AP_Debug;
extern volatile AP_Debug archivePortDebug;
/* Startup-only synchronous validation; never creates/formats/deletes anything.
 * Validates DSARCH/SEG00000.BIN.. and DSARCH/ACKS.BIN against expected UUID.
 * Requires SD_SPI_Hardware_Init first and exclusive ownership of the card/SPI1.
 * Returns config for AS_Init. Failure remains latched until reset. */
int AP_Prepare(const uint8_t expectedId[16],uint32_t segments,AS_Config *out);
#endif
