
#include <stdio.h>
#include <stdint.h>
#include "stm32g0xx.h"
#include "gpio.h"
#include "esp32_at.h"
#include "timer.h"
#include "clock.h"


void Debug_PC_Init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    // PA2 = USART2_TX, PA3 = USART2_RX (AF1)
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200, 0);
}

int main(void)
{
    // Initialize STM32 clock at 64 MHz
    Clock_InitPll(PLL_64MHZ);

    // Initialize debugging connection
    Debug_PC_Init();

    // Initialize ESP32 USART1 at 115200
    ESP32_UART_Init();

    // Configure TIM3 for microsecond timing
    Timer_SetDelay_us(TIM3);

    UART_TxStr(USART2,
        "\r\n--- ESP32 Wi-Fi Station Mode Test ---\r\n");

    // Wait 2 seconds for ESP32 startup
    for (uint16_t i = 0; i < 40; i++)
    {
        Timer_Delay_us(TIM3, 50000);
    }

    // STEP 1: Verify communication at 115200
    if (!ESP32_TestAT())
    {
        UART_TxStr(USART2, "115200 FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "115200 OK\r\n");

    // STEP 2: Switch to 921600 baud
    ESP32_SetHighSpeedBaud();

    if (!ESP32_TestAT())
    {
        UART_TxStr(USART2, "921600 FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "921600 OK\r\n");

    // STEP 3: Enable hardware RTS/CTS flow control
    if (!ESP32_EnableFlowControl())
    {
        UART_TxStr(USART2, "RTS/CTS FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "RTS/CTS Enabled\r\n");

    // STEP 4: Configure ESP32 in Station Mode
    UART_TxStr(USART2,
        "\r\nConfiguring Wi-Fi Station Mode...\r\n");

    if (ESP32_SendCommand("AT+CWMODE=1,0", 2000))
    {
        UART_TxStr(USART2,
            "Wi-Fi Station Mode OK\r\n");
    }
    else
    {
        UART_TxStr(USART2,
            "Wi-Fi Station Mode FAILED\r\n");
    }

    // Keep receiving any remaining ESP32 messages
    while (1)
    {
        if (USART1->ISR & USART_ISR_RXNE_RXFNE)
        {
            (void)USART1->RDR;
        }

        if (USART1->ISR & (USART_ISR_ORE |
                           USART_ISR_FE  |
                           USART_ISR_NE  |
                           USART_ISR_PE))
        {
            USART1->ICR =
                USART_ICR_ORECF |
                USART_ICR_FECF  |
                USART_ICR_NECF  |
                USART_ICR_PECF;
        }
    }
}
