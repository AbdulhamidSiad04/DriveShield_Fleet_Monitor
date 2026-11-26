#ifndef BACKLOG_PORT_H
#define BACKLOG_PORT_H
#include <stdint.h>
#include "sd_async.h"

/* Prototype capacity; must match make_outbox.py and the file's header. */
#define BACKLOG_SLOT_COUNT 64U
#define BACKLOG_SLOT_SECTORS 6U
#define BACKLOG_DATA_SECTORS (BACKLOG_SLOT_COUNT * BACKLOG_SLOT_SECTORS)
#define BACKLOG_FILE_SECTORS (2U + BACKLOG_DATA_SECTORS)

/** Startup progress visible in the debugger. */
typedef enum
{
    BACKLOG_PORT_IDLE = 0, BACKLOG_PORT_MOUNT, BACKLOG_PORT_OPEN,
    BACKLOG_PORT_HEADER, BACKLOG_PORT_MAP, BACKLOG_PORT_CLOSE,
    BACKLOG_PORT_READY, BACKLOG_PORT_FAILED
} BacklogPortStage_t;

/** Distinguishes filesystem, layout, mapping and runtime I/O failures. */
typedef enum
{
    BACKLOG_PORT_FAULT_NONE = 0, BACKLOG_PORT_FAULT_ARGUMENT,
    BACKLOG_PORT_FAULT_FATFS, BACKLOG_PORT_FAULT_LAYOUT,
    BACKLOG_PORT_FAULT_MAPPING, BACKLOG_PORT_FAULT_IO
} BacklogPortFault_t;

/** Real startup results and runtime transfer counters. */
typedef struct
{
    BacklogPortStage_t Stage;
    BacklogPortStage_t FailedStage;
    BacklogPortFault_t Fault;
    uint32_t FatFsResult;
    uint32_t CleanupResult;
    uint32_t MappedSectors;
    uint32_t Ready;
    uint32_t Reads;
    uint32_t Writes;
} BacklogPortDebug_t;
extern volatile BacklogPortDebug_t backlogPortDebug;

/**
 * @brief Validates and maps DSOUTBOX.BIN once per MCU boot.
 * @param deviceId Expected device ID, for example "driveshield-001".
 * @return 1 on success; 0 on failure. A failed preparation needs a reset.
 * Call after SD_SPI_Hardware_Init, with all previous files closed/unmounted.
 * This startup-only function is synchronous. It opens the existing file
 * read-only, validates it, closes it, and unmounts before reporting Ready.
 * Once Ready, give this port exclusive ownership of SPI1/card access.
 */
uint8_t BacklogPort_Prepare(const char *deviceId);

/** @brief Advances a read of a record-area sector (0..DATA_SECTORS-1). */
SD_IOResult_t BacklogPort_Read(uint32_t sector, uint8_t *data, uint32_t nowMs);

/** @brief Advances a write of a record-area sector; retain buffer while BUSY. */
SD_IOResult_t BacklogPort_Write(uint32_t sector, uint8_t *data, uint32_t nowMs);

/**
 * @brief Advances a read/write of the dedicated 512-byte diagnostic sector.
 * writing=0 reads; writing=1 writes. This cannot address the header or slots.
 * All transfer APIs share one operation: repeat identical arguments while
 * BUSY and stop on OK/ERROR. Do not interleave different requests.
 */
SD_IOResult_t BacklogPort_Probe(uint8_t *data, uint8_t writing, uint32_t nowMs);
#endif
