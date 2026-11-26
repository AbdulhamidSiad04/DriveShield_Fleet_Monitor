#include "ds_store_sd.h"
#include "backlog_port.h"
#include "system_time.h"
#include "spi.h"
#include <stddef.h>

/* A mismatched layout would address the wrong slots, so fail at build time. */
#if DS_STORE_SLOTS != BACKLOG_SLOT_COUNT || DS_SLOT_SECTORS != BACKLOG_SLOT_SECTORS || DS_STORE_SECTORS != BACKLOG_DATA_SECTORS
#error Record-store geometry does not match the provisioned backlog file.
#endif

/** @brief Explicitly translates SD results without relying on enum values. */
static DS_IOResult Translate(SD_IOResult_t result)
{
    if (result == SD_IO_OK) return DS_IO_OK;
    if (result == SD_IO_BUSY) return DS_IO_BUSY;
    return DS_IO_ERROR;
}

/** @brief Reads only the mapped record area; logical zero is NOT card sector zero. */
static DS_IOResult Read(void *context, uint32_t sector, uint8_t *buffer)
{
    (void)context;
    return Translate(BacklogPort_Read(sector, buffer, SystemTime_GetMs()));
}

/** @brief Writes a record-area sector, retaining the same buffer while BUSY. */
static DS_IOResult Write(void *context, uint32_t sector, const uint8_t *buffer)
{
    (void)context;
    // The SD write path reads this buffer; it does not modify its contents.
    return Translate(BacklogPort_Write(sector, (uint8_t *)buffer, SystemTime_GetMs()));
}

/**
 * @brief Confirms preceding writes have completed at the SD protocol level.
 * SD_AsyncBlock reports write OK only after busy release and CMD13 checking.
 * There is no additional software write cache in this adapter to flush.
 */
static DS_IOResult Sync(void *context)
{
    (void)context;
    if (!backlogPortDebug.Ready || backlogPortDebug.Fault != BACKLOG_PORT_FAULT_NONE ||
        spiDebug.Fault != SPI_FAULT_NONE || sdAsyncDebug.Fault != SD_ASYNC_FAULT_NONE)
        return DS_IO_ERROR;
    return sdAsyncDebug.State == SD_ASYNC_IDLE ? DS_IO_OK : DS_IO_BUSY;
}

/** @brief Supplies the static adapter without allocating or performing I/O. */
const DS_BlockIO *DS_StoreSD_GetIO(void)
{
    static const DS_BlockIO io = { NULL, Read, Write, Sync };
    return &io;
}
