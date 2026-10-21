
#include <stdio.h>
#include <stdint.h>
#include "stm32g0xx.h"
#include "gpio.h"
#include "esp32_at.h"
#include "timer.h"
#include "clock.h"

// USART2: Laptop debugging through TeraTerm
void Debug_PC_Init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    // PA2 = TX, PA3 = RX (AF1)
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200, 0);
}

int main(void)
 {
    // Initialize system clock at 64 MHz
    Clock_InitPll(PLL_64MHZ);

    // Initialize laptop debug connection
    Debug_PC_Init();

    // Initialize ESP32 on USART1 at 115200
    ESP32_UART_Init();

    // Initialize TIM3 for microsecond delays
    Timer_SetDelay_us(TIM3);

    UART_TxStr(USART2,
        "\r\n--- ESP32 High Speed UART Test ---\r\n");

    // Allow ESP32 to finish booting (2 seconds)
    for (uint16_t i = 0; i < 40; i++)
    {
        Timer_Delay_us(TIM3, 50000);
    }

    // STEP 1: Verify communication at 115200
    UART_TxStr(USART2,
        "\r\nTesting at 115200 baud...\r\n");

    if (!ESP32_TestAT())
    {
        UART_TxStr(USART2,
            "115200 Communication FAILED\r\n");

        while (1);
    }
  
 
    ESP32_SetHighSpeedBaud();

    if(ESP32_TestAT())
    {
      UART_TxStr(USART2, "\r\n921600 OK\r\n");

      if (ESP32_EnableFlowControl())
      {
    UART_TxStr(USART2,
        "\r\nRTS/CTS Enabled\r\n");

    // Send 10 AT commands with hardware flow control
    uint8_t passed = ESP32_TestHighSpeed(10);

      if (passed == 10)
      {
          UART_TxStr(USART2,
              "Communication with RTS/CTS OK\r\n");
      }
      else
      {
          UART_TxStr(USART2,
              "Communication with RTS/CTS FAILED\r\n");
      }
      }
    else
    {
        UART_TxStr(USART2,
            "\r\nRTS/CTS Setup Failed\r\n");
    }
        }
  
    while (1)
    {
     while (1)
{
    // Check for received bytes
    if (USART1->ISR & USART_ISR_RXNE_RXFNE)
    {
        // Read and discard received data
        (void)USART1->RDR;
    }

    // Clear any receive errors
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
}
