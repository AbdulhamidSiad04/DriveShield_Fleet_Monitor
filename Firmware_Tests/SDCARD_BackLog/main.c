#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "sd_spi.h"
#include "sd_async.h"
#include "backlog_port.h"
#include "system_time.h"
#include "ff.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief Tests FatFs file writing and mapped asynchronous SD access.
 *
 * First appends sample data to LOG.CSV using FatFs.
 * Then closes and unmounts that filesystem session.
 *
 * BacklogPort_Prepare() validates DSOUTBOX.BIN and maps its sectors.
 * The final test writes and reads only its dedicated diagnostic sector,
 * leaving the outbox header and future record slots unchanged.
 */
int main(void)
{
    FATFS fs;
    FIL fil;
    FRESULT fres;

    /*
     * Static buffers remain valid throughout the asynchronous operation.
     * The driver retains their addresses between main-loop iterations.
     */
    static uint8_t writeSector[512];
    static uint8_t readSector[512];

    // Phase 0 performs the write; phase 1 performs the readback.
    uint8_t phase = 0U;

    /*
     * Configure the MCU clock before initializing UART and SysTick,
     * because both depend on the clock frequency.
     */
    Clock_InitPll(PLL_64MHZ);

    // Enable GPIOA and USART2 for the PC debug connection.
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    GPIO_InitAlternateF(GPIOA, 2, 1); // PA2: USART2 TX.
    GPIO_InitAlternateF(GPIOA, 3, 1); // PA3: USART2 RX.

    UART_Init(USART2, 115200, 0);

    UART_TxStr(
        USART2,
        "\r\n--- FatFs and Async Backlog Test ---\r\n");

    /*
     * Configure a 1 ms interrupt for the existing system_time module.
     * The project's SysTick_Handler must advance the counter returned
     * by SystemTime_GetMs(); do not add a second handler.
     */
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        UART_TxStr(USART2, "SysTick configuration failed\r\n");

        while (1)
        {
            // Stop because asynchronous timeouts need a working timebase.
        }
    }

    /*
     * Configure SPI1 and the SD-card pins.
     * FatFs will call disk_initialize(), which calls SD_Init().
     */
    SD_SPI_Hardware_Init();

    // Force immediate mounting so card initialization is tested now.
    UART_TxStr(USART2, "Mounting drive...\r\n");
    fres = f_mount(&fs, "", 1);

    if (fres != FR_OK)
    {
        char msg[80];

        snprintf(
            msg,
            sizeof(msg),
            "Mount error: %d\r\n",
            (int)fres);

        UART_TxStr(USART2, msg);

        while (1)
        {
            // Preserve the failure for debugger inspection.
        }
    }

    UART_TxStr(USART2, "Drive mounted successfully!\r\n");

    /*
     * Append to the existing test log, or create it if absent.
     * This avoids replacing previously recorded test data.
     */
    UART_TxStr(USART2, "Opening LOG.CSV...\r\n");

    fres = f_open(
        &fil,
        "LOG.CSV",
        FA_WRITE | FA_OPEN_APPEND);

    if (fres != FR_OK)
    {
        char msg[80];

        snprintf(
            msg,
            sizeof(msg),
            "File open error: %d\r\n",
            (int)fres);

        UART_TxStr(USART2, msg);

        // No file was opened, so only the filesystem needs unmounting.
        (void)f_mount(NULL, "", 0);

        while (1)
        {
        }
    }

    /*
     * Check each write result. A successful open does not guarantee
     * that later writes succeed.
     */
    UART_TxStr(USART2, "Writing telemetry headers...\r\n");

    if (f_puts("TIMESTAMP,RPM,SPEED,COOLANT_TEMP\n", &fil) < 0)
    {
        UART_TxStr(USART2, "Header write failed\r\n");

        // Attempt cleanup, but do not continue testing after a failure.
        (void)f_close(&fil);
        (void)f_mount(NULL, "", 0);

        while (1)
        {
        }
    }

    UART_TxStr(USART2, "Writing simulated data frame...\r\n");

    if (f_puts("00:00:01,3200,105,92\n", &fil) < 0)
    {
        UART_TxStr(USART2, "Data write failed\r\n");

        (void)f_close(&fil);
        (void)f_mount(NULL, "", 0);

        while (1)
        {
        }
    }

    /*
     * Closing flushes the file's pending data and metadata.
     * Check completion before handing the card to another layer.
     */
    fres = f_close(&fil);

    if (fres != FR_OK)
    {
        char msg[80];

        snprintf(
            msg,
            sizeof(msg),
            "Failed to close file. Error code: %d\r\n",
            (int)fres);

        UART_TxStr(USART2, msg);

        while (1)
        {
            // Do not proceed after an unsuccessful file close.
        }
    }

    UART_TxStr(
        USART2,
        "File saved and closed successfully!\r\n");

    /*
     * End this FatFs session before preparing the backlog file.
     * Unmounting does not physically power off the card.
     */
    fres = f_mount(NULL, "", 0);

    if (fres != FR_OK)
    {
        UART_TxStr(USART2, "Unmount failed\r\n");

        while (1)
        {
        }
    }

    /*
     * Validate the existing outbox's size, header CRC and device ID.
     * Discover each physical sector, then close and unmount the file.
     *
     * After success, no other FatFs or SPI1 operations may run alongside
     * the asynchronous backlog transfers.
     */
    UART_TxStr(USART2, "Preparing backlog file...\r\n");

    if (!BacklogPort_Prepare("driveshield-001"))
    {
        UART_TxStr(
            USART2,
            "Backlog preparation FAILED: inspect backlogPortDebug\r\n");

        while (1)
        {
        }
    }

    // Print the actual mapping count rather than a hardcoded value.
    {
        char msg[80];

        snprintf(
            msg,
            sizeof(msg),
            "Backlog file ready: %lu sectors mapped\r\n",
            (unsigned long)backlogPortDebug.MappedSectors);

        UART_TxStr(USART2, msg);
    }

    /*
     * Fill the write buffer with a varying pattern.
     * Comparing all 512 bytes checks more than a single marker would.
     */
    for (uint32_t i = 0U; i < sizeof(writeSector); i++)
    {
        writeSector[i] = (uint8_t)(i ^ 0xA5U);
    }

    UART_TxStr(
        USART2,
        "Starting asynchronous write/read test...\r\n");

    while (1)
    {
        SD_IOResult_t result;

        if (phase == 0U)
        {
            /*
             * Advance the write to the dedicated diagnostic sector.
             * Keep the same buffer and operation while BUSY.
             */
            result = BacklogPort_Probe(
                writeSector,
                1U,
                SystemTime_GetMs());
        }
        else
        {
            /*
             * Read the same diagnostic sector after the write finishes.
             * The record area and outbox header are not addressed.
             */
            result = BacklogPort_Probe(
                readSector,
                0U,
                SystemTime_GetMs());
        }

        if (result == SD_IO_BUSY)
        {
            /*
             * The driver is still transferring or waiting for the card.
             * In the full application, other tasks run between calls.
             */
            continue;
        }

        if (result == SD_IO_ERROR)
        {
            UART_TxStr(
                USART2,
                "Async write/read FAILED: inspect sdAsyncDebug "
                "and backlogPortDebug\r\n");

            while (1)
            {
                // Preserve the latched failure for inspection.
            }
        }

        if (phase == 0U)
        {
            /*
             * The write completed successfully. The driver is now idle,
             * so the next iteration can start the read request.
             */
            UART_TxStr(
                USART2,
                "Async write complete. Reading back...\r\n");

            phase = 1U;
            continue;
        }

        // The read completed: verify the entire sector.
        if (memcmp(
                writeSector,
                readSector,
                sizeof(writeSector)) == 0)
        {
            UART_TxStr(
                USART2,
                "Async write/read PASSED: all 512 bytes match\r\n");
        }
        else
        {
            UART_TxStr(
                USART2,
                "Async write/read FAILED: contents differ\r\n");
        }

        /*
         * Stop after reporting the result.
         * Calling the transfer function again after OK would start
         * another operation.
         */
        while (1)
        {
        }
    }
}