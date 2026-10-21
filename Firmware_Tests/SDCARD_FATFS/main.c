#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "sd_spi.h"
#include "ff.h"      // The FatFs API
#include <stdio.h>

int main(void) 
{
    // 1. System Setup (Same as before)
    Clock_InitPll(PLL_64MHZ);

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
    f_puts("00:00:01,3200,105,92\n", &fil);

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
    }

    // 7. Unmount the Drive (Good practice before powering down)
    f_mount(NULL, "", 0);
    UART_TxStr(USART2, "Test Complete. You can now read the SD card on your PC.\r\n");

    while(1) {
        // Park the CPU
    }
}