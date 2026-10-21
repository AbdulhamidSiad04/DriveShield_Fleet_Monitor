#include "stm32g0xx.h"
#include "gpio.h"
#include "esp32_at.h"
#include "timer.h"
#include "clock.h"
void Debug_PC_Init(void)
{
    // PA2 = USART2_TX
    // PA3 = USART2_RX
    RCC->IOPENR  |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200, 0);
}

int main(void)
  {
    Clock_InitPll(PLL_64MHZ);
    //  Initialize the laptop debug connection
    Debug_PC_Init();

    ESP32_UART_Init();
  Timer_SetDelay_us(TIM3);


    UART_TxStr(USART2,
               "\r\n--- Testing ---\r\n");
    if(ESP32_TestAT())
    {
      UART_TxStr(USART2, "\r\n ESP32 Communications OK");
    }
    else
    {
      UART_TxStr(USART2, "\r\n ESP32 Communications Failed");
    }
    
    while (1)
    {
       
    }
}
