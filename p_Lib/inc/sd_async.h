#ifndef SD_ASYNC_H
#define SD_ASYNC_H

#include <stdint.h>


/** Result of advancing one sector operation; BUSY means call again later. */
typedef enum
{
    SD_IO_ERROR = -1,
    SD_IO_BUSY = 0,
    SD_IO_OK = 1
} SD_IOResult_t;


/** Protocol phases, exposed so the debugger can identify a stalled operation. */
typedef enum
{
    SD_ASYNC_IDLE = 0, SD_ASYNC_READY, SD_ASYNC_COMMAND,
    SD_ASYNC_R1, SD_ASYNC_WRITE_GAP, SD_ASYNC_TOKEN,
    SD_ASYNC_DATA, SD_ASYNC_CRC1, SD_ASYNC_CRC2,
    SD_ASYNC_RESPONSE, SD_ASYNC_PROGRAM, SD_ASYNC_STATUS_COMMAND,
    SD_ASYNC_STATUS_R1, SD_ASYNC_STATUS_BYTE,
    SD_ASYNC_RELEASE, SD_ASYNC_TRAILER, SD_ASYNC_FAILED
} SD_AsyncState_t;

/** First failure is retained until MCU reset; no automatic retry in this layer. */
typedef enum
{
    SD_ASYNC_FAULT_NONE = 0,
    SD_ASYNC_FAULT_ARGUMENT,
    SD_ASYNC_FAULT_TIMEOUT,
    SD_ASYNC_FAULT_SPI,
    SD_ASYNC_FAULT_RESPONSE
} SD_AsyncFault_t;


/** Counters describe real card operations, not simulated startup scenarios. */
typedef struct
{
    SD_AsyncState_t State;
    SD_AsyncState_t FailedState;
    SD_AsyncFault_t Fault;
    uint32_t Errors;
    uint32_t Timeouts;
    uint32_t Bytes;
    uint32_t Reads;
    uint32_t Writes;
    uint32_t LastLba;
    uint32_t LastResponse;
    uint32_t SpiStatus;
} SD_AsyncDebug_t;
extern volatile SD_AsyncDebug_t sdAsyncDebug;

/**
 * @brief Starts or advances a single 512-byte SDHC/SDXC sector operation.
 * @param lba Sector address, NOT a byte address.
 * @param data Stable 512-byte buffer; must remain alive until OK or ERROR.
 * @param writing 0 = read; 1 = write. Do not modify a write buffer while BUSY.
 * @param nowMs Current monotonic millisecond tick, including on repeat calls.
 * @return BUSY, OK, or ERROR. Stop calling for this operation after OK.
 *
 * Call only from the main loop, after successful SD_Init. While BUSY, repeat
 * the same lba, data pointer and writing value. No FatFs, SD_ReadBlock,
 * SD_WriteBlock, SPI_Init or other SPI1 user may run during the operation.
 * A new call after OK starts a NEW operation. ERROR is latched until reset.
 * Initialization and FatFs operations are not made asynchronous by this API.
 */
SD_IOResult_t SD_AsyncBlock(uint32_t lba, uint8_t *data,
                          uint8_t writing, uint32_t nowMs);

#endif