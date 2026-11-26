#include "backlog_port.h"
#include "ff.h"
#include "spi.h"
#include <stddef.h>
#include <string.h>

/* FIL.sect mapping below is tied to the supplied FatFs R0.16 implementation. */
#if FF_DEFINED != 80386 || FF_MIN_SS != 512 || FF_MAX_SS != 512 || FF_FS_TINY != 0 || FF_LBA64 != 0 || FF_FS_EXFAT != 0
#error This adapter requires supplied FatFs R0.16, 512-byte sectors, non-tiny buffers, 32-bit LBA, and exFAT disabled.
#endif

volatile BacklogPortDebug_t backlogPortDebug = {0};
static uint32_t mapping[BACKLOG_FILE_SECTORS];
static uint8_t attempted;

/** @brief Decodes a little-endian header integer without alignment assumptions. */
static uint32_t Get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/** @brief Computes the standard reflected CRC-32 used by Python zlib.crc32. */
static uint32_t HeaderCrc(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0U; i < length; i++)
    {
        crc ^= data[i];
        for (uint32_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

/** @brief Latches a port failure and prevents any later mapped transfer. */
static void Fail(BacklogPortFault_t reason)
{
    if (backlogPortDebug.Fault == BACKLOG_PORT_FAULT_NONE)
    {
        backlogPortDebug.FailedStage = backlogPortDebug.Stage;
        backlogPortDebug.Fault = reason;
    }
    backlogPortDebug.Ready = 0U;
    backlogPortDebug.Stage = BACKLOG_PORT_FAILED;
}

/**
 * @brief Opens and validates the file, then discovers every physical sector.
 * Fragmentation is supported: never assume adjacent file sectors have adjacent
 * card addresses. Only this fixed file's mapped data sectors are exposed.
 */
uint8_t BacklogPort_Prepare(const char *deviceId)
{
    static FATFS fs;
    static FIL file;
    uint8_t header[512];
    char expectedDevice[64] = {0};
    UINT got;
    FRESULT result;
    uint8_t opened = 0U;

    if (attempted) return (uint8_t)backlogPortDebug.Ready;
    attempted = 1U;
    if ((deviceId == NULL) || (strlen(deviceId) == 0U) ||
        (strlen(deviceId) >= sizeof(expectedDevice)))
    {
        Fail(BACKLOG_PORT_FAULT_ARGUMENT);
        return 0U;
    }
    memcpy(expectedDevice, deviceId, strlen(deviceId));
    backlogPortDebug.Stage = BACKLOG_PORT_MOUNT;
    result = f_mount(&fs, "", 1);
    backlogPortDebug.FatFsResult = result;
    if (result != FR_OK) goto fat_error;

    backlogPortDebug.Stage = BACKLOG_PORT_OPEN;
    result = f_open(&file, "DSOUTBOX.BIN", FA_READ);
    backlogPortDebug.FatFsResult = result;
    if (result != FR_OK) goto fat_error;
    opened = 1U;

    backlogPortDebug.Stage = BACKLOG_PORT_HEADER;
    if ((f_size(&file) != (FSIZE_t)BACKLOG_FILE_SECTORS * 512U) ||
        ((fs.fs_type != FS_FAT16) && (fs.fs_type != FS_FAT32)))
    {
        Fail(BACKLOG_PORT_FAULT_LAYOUT);
        goto cleanup;
    }
    result = f_read(&file, header, sizeof(header), &got);
    backlogPortDebug.FatFsResult = result;
    if (result != FR_OK) goto fat_error;
    if ((got != sizeof(header)) || (memcmp(header, "DSOB2\0\0\0", 8) != 0) ||
        (Get32(header + 8) != BACKLOG_FILE_SECTORS) ||
        (Get32(header + 12) != BACKLOG_SLOT_COUNT) ||
        (memcmp(header + 16, expectedDevice, sizeof(expectedDevice)) != 0) ||
        (Get32(header + 508) != HeaderCrc(header, 508U)))
    {
        Fail(BACKLOG_PORT_FAULT_LAYOUT);
        goto cleanup;
    }

    backlogPortDebug.Stage = BACKLOG_PORT_MAP;
    for (uint32_t i = 0U; i < BACKLOG_FILE_SECTORS; i++)
    {
        result = f_lseek(&file, (FSIZE_t)i * 512U);
        backlogPortDebug.FatFsResult = result;
        if (result != FR_OK) goto fat_error;

        /* R0.16's partial-sector read sets FIL.sect to the buffer's LBA.
         * A full-sector direct read can leave FIL.sect stale: read ONE byte. */
        result = f_read(&file, header, 1U, &got);
        backlogPortDebug.FatFsResult = result;
        if (result != FR_OK) goto fat_error;
        if ((got != 1U) || (file.sect < fs.database) || (file.sect == 0U) ||
            ((uint64_t)file.sect >= (uint64_t)fs.database +
             (uint64_t)(fs.n_fatent - 2U) * fs.csize))
        {
            Fail(BACKLOG_PORT_FAULT_MAPPING);
            goto cleanup;
        }
        mapping[i] = (uint32_t)file.sect;
        // Reject a chain that maps two file sectors onto the same card sector.
        for (uint32_t j = 0U; j < i; j++)
        {
            if (mapping[j] == mapping[i])
            {
                Fail(BACKLOG_PORT_FAULT_MAPPING);
                goto cleanup;
            }
        }
        backlogPortDebug.MappedSectors = i + 1U;
    }
    backlogPortDebug.Stage = BACKLOG_PORT_CLOSE;
    goto cleanup;

fat_error:
    Fail(BACKLOG_PORT_FAULT_FATFS);

cleanup:
    // Always close/unmount before handing the card to the raw-sector driver.
    // Preserve the original failure separately from cleanup failures.
    if (opened)
    {
        result = f_close(&file);
        backlogPortDebug.CleanupResult = result;
        if (result != FR_OK) Fail(BACKLOG_PORT_FAULT_FATFS);
    }
    result = f_mount(NULL, "", 0);
    if (result != FR_OK)
    {
        backlogPortDebug.CleanupResult = result;
        Fail(BACKLOG_PORT_FAULT_FATFS);
    }
    if (spiDebug.Fault != SPI_FAULT_NONE) Fail(BACKLOG_PORT_FAULT_IO);
    if (backlogPortDebug.Fault != BACKLOG_PORT_FAULT_NONE) return 0U;
    backlogPortDebug.Ready = 1U;
    backlogPortDebug.Stage = BACKLOG_PORT_READY;
    return 1U;
}

/** @brief Advances a mapped transfer; file sector zero is never writable. */
static SD_IOResult_t Transfer(uint32_t fileSector, uint8_t *data,
                              uint8_t writing, uint32_t nowMs)
{
    SD_IOResult_t result;
    if (!backlogPortDebug.Ready) return SD_IO_ERROR;
    if ((fileSector == 0U) || (fileSector >= BACKLOG_FILE_SECTORS) ||
        (data == NULL) || (writing > 1U))
    {
        // Also abort a potentially active asynchronous operation on misuse.
        (void)SD_AsyncBlock(0U, NULL, 0U, nowMs);
        Fail(BACKLOG_PORT_FAULT_ARGUMENT);
        return SD_IO_ERROR;
    }
    result = SD_AsyncBlock(mapping[fileSector], data, writing, nowMs);
    if (result == SD_IO_ERROR) Fail(BACKLOG_PORT_FAULT_IO);
    else if (result == SD_IO_OK)
    {
        if (writing) backlogPortDebug.Writes++;
        else backlogPortDebug.Reads++;
    }
    return result;
}

/** @brief Reads a logical record-area sector, skipping header and probe. */
SD_IOResult_t BacklogPort_Read(uint32_t sector, uint8_t *data, uint32_t nowMs)
{
    // Check before adding two, so an invalid large input cannot wrap around.
    if (sector >= BACKLOG_DATA_SECTORS) return Transfer(0U, data, 0U, nowMs);
    return Transfer(sector + 2U, data, 0U, nowMs);
}

/** @brief Writes a logical record-area sector, skipping header and probe. */
SD_IOResult_t BacklogPort_Write(uint32_t sector, uint8_t *data, uint32_t nowMs)
{
    if (sector >= BACKLOG_DATA_SECTORS) return Transfer(0U, data, 1U, nowMs);
    return Transfer(sector + 2U, data, 1U, nowMs);
}

/** @brief Accesses only the dedicated diagnostic sector inside DSOUTBOX.BIN. */
SD_IOResult_t BacklogPort_Probe(uint8_t *data, uint8_t writing, uint32_t nowMs)
{
    return Transfer(1U, data, writing, nowMs);
}
