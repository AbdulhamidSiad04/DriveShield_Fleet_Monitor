#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "exti.h"
#include "neo_m8.h"
#include <stdio.h>

#define PC_TX_PORT    GPIOA
#define PC_TX_PIN     2     /* USART2_TX AF1 */
#define PC_RX_PORT    GPIOA
#define PC_RX_PIN     3     /* USART2_RX AF1 */

#define GPS_TX_PORT   GPIOC
#define GPS_TX_PIN    4     /* USART1_TX AF1 */
#define GPS_RX_PORT   GPIOC
#define GPS_RX_PIN    5     /* USART1_RX AF1 */

#define GPS_PPS_PORT  GPIOC
#define GPS_PPS_PIN   6     /* EXTI6 */

int _write(int file, char *ptr, int len)
{
    for (int i = 0; i < len; i++)
    {
        UART_TxByte(USART2, (uint8_t)ptr[i]);
    }
    return len;
}

void USART1_IRQHandler(void)
{
    NEO_M8_IDLE_IRQHandler();
}

void EXTI4_15_IRQHandler(void)
{
    NEO_M8_PPS_IRQHandler(GPS_PPS_PIN);
}

int main(void)
{
    Clock_InitPll(PLL_64MHZ);

    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOCEN;
    RCC->APBENR2 |= RCC_APBENR2_USART1EN; 
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    
    GPIO_InitOutput(GPIOA, 9);
    /* Configure PC UART (USART2) for printf */
    GPIO_InitAlternateF(PC_TX_PORT, PC_TX_PIN, 1);
    GPIO_InitAlternateF(PC_RX_PORT, PC_RX_PIN, 1);
    UART_Init(USART2, 115200, 0); /* Fixed from USART1 to USART2 */

    /* Configure GPS UART (USART1) */
    GPIO_InitAlternateF(GPS_TX_PORT, GPS_TX_PIN, 1);
    GPIO_InitAlternateF(GPS_RX_PORT, GPS_RX_PIN, 1);
    
    NEO_M8_Init(USART1, GPS_PPS_PORT, GPS_PPS_PIN);

    printf("System Initialized. Waiting for GPS data...\r\n");

    while (1)
    {
        NEO_M8_Process();

        /* Print the parsed data every second to see live updates */
        delay_ms(1000); 
        
        uint16_t current_dma_pos = 512 - DMA1_Channel2->CNDTR;

        printf("Fix: %d | PPS: %lu | DMA Pos: %u | Buf: %c%c%c%c\r\n", 
               NEO_M8_Data.fix_valid,
               NEO_M8_Data.last_pps_ticks,
               current_dma_pos,
               rx_buffer[0] >= 32 ? rx_buffer[0] : '?', 
               rx_buffer[1] >= 32 ? rx_buffer[1] : '?',
               rx_buffer[2] >= 32 ? rx_buffer[2] : '?',
               rx_buffer[3] >= 32 ? rx_buffer[3] : '?');
    }
}