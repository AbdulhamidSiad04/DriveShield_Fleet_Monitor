#include <stdio.h>
#include "stm32g0b1xx.h"
#include "gpio.h"
#include "obd2.h"
#include "debug_output.h"

void PrintDiagnostics(void)
{
    char buffer[100];
    static uint32_t lastResponseCount = 0;
    OBD2_Diagnostics_t snapshot;

    // Copy shared data while the receive interrupt cannot update it.
    // Why copy first? Your receive interrupt can update vehicleDiagnostics 
    // while main() is reading it. The short interrupt-protected copy gives us one consistent response.
    // Interrupts are restored before printing.
    
    uint32_t previousMask = __get_PRIMASK();
    __disable_irq();

    snapshot = vehicleDiagnostics;

    __set_PRIMASK(previousMask);

    // Print only when a new Mode 03 response has arrived.
    if (snapshot.ResponseCount == lastResponseCount)
    {
        return;
    }

    lastResponseCount = snapshot.ResponseCount;

    sprintf(buffer, "Stored DTCs: %u\r\n", (unsigned)snapshot.Count);
    UART_TxStr(USART2, buffer);
    for (uint8_t i = 0; i < snapshot.Count; i++)
    {
        uint16_t code = snapshot.Codes[i];

        // Top two bits select P, C, B or U.
        const char systems[] = {'P', 'C', 'B', 'U'};

        sprintf(buffer,"  %c%u%03X\r\n",
               systems[(code >> 14) & 0x03U],
               (unsigned)((code >> 12) & 0x03U),
               (unsigned)(code & 0x0FFFU));
        UART_TxStr(USART2, buffer);
    }
}