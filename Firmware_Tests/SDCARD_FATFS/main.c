#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "sd_spi.h"
#include "ff.h"      // The FatFs API
#include <stdio.h>
#include "sd_async.h"
#include "system_time.h"
#include <string.h>

int main(void) 
 {
    // 1. System Setup (Same as before)
    Clock_InitPll(PLL_64MHZ);
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        // An invalid tick configuration prevents reliable timeouts.
        while (1)
        {
        }
    }
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    GPIO_InitAlternateF(GPIOA, 2, 1); // USART2_TX
    GPIO_InitAlternateF(GPIOA, 3, 1); // USART2_RX
    RCC->APBENR1 |= RCC_APBENR1_USART2EN; 
    
    UART_Init(USART2, 115200, 0);     
    UART_TxStr(USART2, "\r\n--- FatFs File System Test ---\r\n");

    // Initialize SPI Hardware (SD_Init is now handled automatically by f_mount)
    SD_SPI_Hardware_Init();

    // 2. FatFs Variables
    FATFS fs;      // File system object (workspace for FatFs)
    FIL fil;       // File object
    FRESULT fres;  // Result code from FatFs API calls

    // 3. Mount the Drive
    // The '1' forces FatFs to mount immediately, triggering your disk_initialize()
    UART_TxStr(USART2, "Mounting drive...\r\n");
    fres = f_mount(&fs, "", 1);
    
    if (fres != FR_OK) 
    {
        char msg[64];
        sprintf(msg, "Mount error: %d\r\n", fres);
        UART_TxStr(USART2, msg);
        while(1); // Trap CPU
    }
    UART_TxStr(USART2, "Drive mounted successfully!\r\n");

    // 4. Open (or Create) a File
    // FA_OPEN_APPEND means: If the file exists, add to the bottom. If not, create it.
    UART_TxStr(USART2, "Opening LOG.CSV...\r\n");
    fres = f_open(&fil, "LOG.CSV", FA_WRITE | FA_OPEN_APPEND);
    
    if (fres != FR_OK) 
    {
        char msg[64];
        sprintf(msg, "File open error: %d\r\n", fres);
        UART_TxStr(USART2, msg);
        while(1); // Trap CPU
    }

    // 5. Write Data to the File
    UART_TxStr(USART2, "Writing telemetry headers...\r\n");
    f_puts("TIMESTAMP,RPM,SPEED,COOLANT_TEMP\n", &fil);
    
    UART_TxStr(USART2, "Writing simulated data frame...\r\n");
    f_puts("00:00:01,3200,1051,92\n", &fil);

    // 6. Close the File (This forces disk_write to flush RAM to the SD card)
    fres = f_close(&fil);
    if (fres == FR_OK) 
    {
        UART_TxStr(USART2, "File saved and closed successfully!\r\n");
    } 
    else 
    {
        char msg[64];
        sprintf(msg, "Failed to close file. Error Code: %d\r\n", fres);
        UART_TxStr(USART2, msg);
        while(1)
        {
        }
    }

    // 7. Unmount the Drive (Good practice before powering down)
    fres = f_mount(NULL, "", 0);
    if(fres != FR_OK)
    {
        UART_TxStr(USART2, "Unmount failed\r\n");
        while(1)
        {

        }
    }

    static uint8_t referenceSector[512];
    static uint8_t asyncSector[512];

     /*
     * First obtain a reference using the existing synchronous driver.
     * Sector zero is read only; its contents are left unchanged.
     */
    if (!SD_ReadBlock(0U, referenceSector))
    {
        UART_TxStr(USART2, "Reference sector read failed\r\n");

        while (1)
        {
        }
    }
        UART_TxStr(USART2, "Starting asynchronous sector read...\r\n");

    while (1)
    {
        // Advance the same read request on each loop iteration.
        SD_IOResult_t result = SD_AsyncBlock(
            0U,
            asyncSector,
            0U,
            SystemTime_GetMs());

        if (result == SD_IO_BUSY)
        {
            // The transfer is unfinished: start the next loop iteration.
            continue;
        }

        // Reaching here means the transfer completed or failed.
        if (result == SD_IO_ERROR)
        {
            UART_TxStr(
                USART2,
                "Async read FAILED: inspect sdAsyncDebug\r\n");
        }
        else if (memcmp(
                     referenceSector,
                     asyncSector,
                     sizeof(referenceSector)) != 0)
        {
            UART_TxStr(
                USART2,
                "Async read FAILED: sector contents differ\r\n");
        }
        else
        {
            UART_TxStr(
                USART2,
                "Async read PASSED: all 512 bytes match\r\n");
        }

        // Park after reporting the result so another read does not start.
        while (1)
        {
        }
    } // The outer loop ends HERE, after all result handling.
}