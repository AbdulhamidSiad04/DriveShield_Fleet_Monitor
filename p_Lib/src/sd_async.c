#include "sd_async.h"
#include "stm32g0b1xx.h"
#include "gpio.h"
#include "spi.h"
#include <stddef.h>

/* Whole-operation deadline, including time spent between main-loop calls. */
#define SD_ASYNC_TIMEOUT_MS 1500U
#define SD_ASYNC_WORK_BUDGET 32U

volatile SD_AsyncDebug_t sdAsyncDebug = {0};
static SD_AsyncState_t state = SD_ASYNC_IDLE;
static uint8_t inFlight;
static uint8_t writing;
static uint8_t command[6];
static uint8_t *buffer;
static uint16_t index;
static uint32_t sector;
static uint32_t startedMs;

/** @brief Changes both the operating state and its debugger mirror. */
static void SetState(SD_AsyncState_t next)
{
    state = next;
    sdAsyncDebug.State = next;
}

/**
 * @brief Aborts this session and preserves its first failure until MCU reset.
 * Releasing CS stops the transaction. No further transfers are attempted,
 * because a timed-out write can have an uncertain outcome on the card.
 */
static SD_IOResult_t Fail(SD_AsyncFault_t reason)
{
    sdAsyncDebug.FailedState = state;
    sdAsyncDebug.Fault = reason;
    sdAsyncDebug.SpiStatus = SPI1->SR;
    sdAsyncDebug.Errors++;
    if (reason == SD_ASYNC_FAULT_TIMEOUT)
    {
        sdAsyncDebug.Timeouts++;
    }
    GPIO_Set(GPIOA, 4);
    SetState(SD_ASYNC_FAILED);
    return SD_IO_ERROR;
}

/** @brief Builds a six-byte SD command using a big-endian argument. */
static void BuildCommand(uint8_t number, uint32_t argument)
{
    command[0] = (uint8_t)(0x40U | number);
    command[1] = (uint8_t)(argument >> 24);
    command[2] = (uint8_t)(argument >> 16);
    command[3] = (uint8_t)(argument >> 8);
    command[4] = (uint8_t)argument;
    // CMD17/24/13 use dummy CRC with an end bit, with SPI CRC disabled.
    command[5] = 0xFFU;
    index = 0U;
}

/**
 * @brief Starts or finishes one byte without waiting in a hardware loop.
 * @return 1 when rx contains the completed byte; 0 when more time is needed.
 * Only one byte is outstanding, so the state cannot advance prematurely.
 */
static uint8_t ByteStep(uint8_t tx, uint8_t *rx)
{
    if (!inFlight)
    {
        if ((SPI1->SR & SPI_SR_TXE) == 0U)
        {
            return 0U;
        }
        *((volatile uint8_t *)&SPI1->DR) = tx;
        inFlight = 1U;
        return 0U;
    }

    if (((SPI1->SR & SPI_SR_RXNE) == 0U) ||
        ((SPI1->SR & SPI_SR_BSY) != 0U))
    {
        return 0U;
    }
    *rx = *((volatile uint8_t *)&SPI1->DR);
    inFlight = 0U;
    sdAsyncDebug.Bytes++;
    return 1U;
}

/**
 * @brief Advances the card protocol in bounded main-loop work.
 * Read success follows 512 bytes and the two wire-CRC bytes. Write success
 * requires the accepted data token, busy release, and clean CMD13 status.
 * Wire CRC checking is not enabled here; stored-record CRC is a later layer.
 */
SD_IOResult_t SD_AsyncBlock(uint32_t lba, uint8_t *data,
                          uint8_t write, uint32_t nowMs)
{
    if (state == SD_ASYNC_FAILED)
    {
        return SD_IO_ERROR;
    }
    if ((data == NULL) || (write > 1U))
    {
        return Fail(SD_ASYNC_FAULT_ARGUMENT);
    }
    if ((spiDebug.Fault != SPI_FAULT_NONE) ||
        ((SPI1->CR1 & SPI_CR1_SPE) == 0U) ||
        ((SPI1->SR & (SPI_SR_OVR | SPI_SR_MODF)) != 0U))
    {
        return Fail(SD_ASYNC_FAULT_SPI);
    }

    if (state == SD_ASYNC_IDLE)
    {
        sector = lba;
        buffer = data;
        writing = write;
        startedMs = nowMs;
        BuildCommand(write ? 24U : 17U, lba);
        sdAsyncDebug.LastLba = lba;
        GPIO_Clear(GPIOA, 4);
        SetState(SD_ASYNC_READY);
    }
    else if ((sector != lba) || (buffer != data) || (writing != write))
    {
        // Reject overlapping requests instead of corrupting the active one.
        return Fail(SD_ASYNC_FAULT_ARGUMENT);
    }

    // Unsigned subtraction also handles the normal millisecond-counter wrap.
    if ((uint32_t)(nowMs - startedMs) >= SD_ASYNC_TIMEOUT_MS)
    {
        return Fail(SD_ASYNC_FAULT_TIMEOUT);
    }

    for (uint32_t work = 0U; work < SD_ASYNC_WORK_BUDGET; work++)
    {
        uint8_t rx;
        uint8_t tx = 0xFFU; // Dummy clocks keep MOSI high while receiving.
        if ((state == SD_ASYNC_COMMAND) ||
            (state == SD_ASYNC_STATUS_COMMAND))
        {
            tx = command[index];
        }
        else if ((state == SD_ASYNC_TOKEN) && writing)
        {
            tx = 0xFEU; // Start of a single-block write payload.
        }
        else if ((state == SD_ASYNC_DATA) && writing)
        {
            tx = buffer[index];
        }

        if (!ByteStep(tx, &rx))
        {
            // Give CAN/GPS/MQTT another turn instead of spinning on SPI.
            return SD_IO_BUSY;
        }
        sdAsyncDebug.LastResponse = rx;

        switch (state)
        {
        case SD_ASYNC_READY:
            if (rx == 0xFFU) SetState(SD_ASYNC_COMMAND);
            break;
        case SD_ASYNC_COMMAND:
            if (++index == 6U) SetState(SD_ASYNC_R1);
            break;
        case SD_ASYNC_R1:
            // A valid R1 starts with bit 7 clear; nonzero means an error.
            if ((rx & 0x80U) == 0U)
            {
                if (rx != 0U) return Fail(SD_ASYNC_FAULT_RESPONSE);
                SetState(writing ? SD_ASYNC_WRITE_GAP : SD_ASYNC_TOKEN);
            }
            break;
        case SD_ASYNC_WRITE_GAP:
            SetState(SD_ASYNC_TOKEN); // One dummy byte before the write token.
            break;
        case SD_ASYNC_TOKEN:
            if (writing || (rx == 0xFEU))
            {
                index = 0U;
                SetState(SD_ASYNC_DATA);
            }
            else if (rx != 0xFFU) return Fail(SD_ASYNC_FAULT_RESPONSE);
            break;
        case SD_ASYNC_DATA:
            if (!writing) buffer[index] = rx;
            if (++index == 512U) SetState(SD_ASYNC_CRC1);
            break;
        case SD_ASYNC_CRC1:
            SetState(SD_ASYNC_CRC2); // Consume/send both wire-CRC bytes.
            break;
        case SD_ASYNC_CRC2:
            SetState(writing ? SD_ASYNC_RESPONSE : SD_ASYNC_RELEASE);
            break;
        case SD_ASYNC_RESPONSE:
            if (rx != 0xFFU)
            {
                if ((rx & 0x1FU) != 0x05U)
                    return Fail(SD_ASYNC_FAULT_RESPONSE);
                SetState(SD_ASYNC_PROGRAM);
            }
            break;
        case SD_ASYNC_PROGRAM:
            if (rx == 0xFFU)
            {
                // Busy ending alone is not the final write-status check.
                BuildCommand(13U, 0U);
                SetState(SD_ASYNC_STATUS_COMMAND);
            }
            break;
        case SD_ASYNC_STATUS_COMMAND:
            if (++index == 6U) SetState(SD_ASYNC_STATUS_R1);
            break;
        case SD_ASYNC_STATUS_R1:
            if ((rx & 0x80U) == 0U)
            {
                if (rx != 0U) return Fail(SD_ASYNC_FAULT_RESPONSE);
                SetState(SD_ASYNC_STATUS_BYTE);
            }
            break;
        case SD_ASYNC_STATUS_BYTE:
            if (rx != 0U) return Fail(SD_ASYNC_FAULT_RESPONSE);
            SetState(SD_ASYNC_RELEASE);
            break;
        case SD_ASYNC_RELEASE:
            GPIO_Set(GPIOA, 4);
            SetState(SD_ASYNC_TRAILER);
            break;
        case SD_ASYNC_TRAILER:
            // Complete extra clocks with CS high so the card releases MISO.
            if (writing) sdAsyncDebug.Writes++;
            else sdAsyncDebug.Reads++;
            SetState(SD_ASYNC_IDLE);
            return SD_IO_OK;
        default:
            return Fail(SD_ASYNC_FAULT_RESPONSE);
        }
    }
    return SD_IO_BUSY;
}
