#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "neo_m8_ubx.h"
#include <stdio.h>

#define PC_TX_PORT    GPIOA
#define PC_TX_PIN     2     /* USART2_TX AF1 */
#define PC_RX_PORT    GPIOA
#define PC_RX_PIN     3     /* USART2_RX AF1 */

#define GPS_TX_PORT   GPIOC
#define GPS_TX_PIN    4     /* USART1_TX AF1 */
#define GPS_RX_PORT   GPIOC
#define GPS_RX_PIN    5     /* USART1_RX AF1 */

int _write(int file, char *ptr, int len)
{
    for (int i = 0; i < len; i++)
    {
        UART_TxByte(USART2, (uint8_t)ptr[i]);
    }
    return len;
}

/* Map the hardware USART1 interrupt to the UBX timeout handler */
void USART1_IRQHandler(void)
{
    NEO_M8_Timeout_IRQHandler();
}

int main(void)
{
    Clock_InitPll(PLL_64MHZ);

    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOCEN;
    RCC->APBENR2 |= RCC_APBENR2_USART1EN; 
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    /* Configure PC UART (USART2) for printf */
    GPIO_InitAlternateF(PC_TX_PORT, PC_TX_PIN, 1);
    GPIO_InitAlternateF(PC_RX_PORT, PC_RX_PIN, 1);
    UART_Init(USART2, 115200, 0); 

    /* Configure GPS UART (USART1) */
    GPIO_InitAlternateF(GPS_TX_PORT, GPS_TX_PIN, 1);
    GPIO_InitAlternateF(GPS_RX_PORT, GPS_RX_PIN, 1);
    
    /* Initialize UBX Binary Library */
    NEO_M8_Init(USART1);

    printf("UBX Binary Engine Initialized. Awaiting PVT frame...\r\n");

    while (1)
    {
        delay_ms(1000); 

        /* Capture the raw register states */
        uint32_t u1_isr = USART1->ISR;
        uint32_t dma_cndtr = DMA1_Channel2->CNDTR;
        uint32_t dma_isr = DMA1->ISR;

        /* Print the Hex values so we can decode the bit flags */
        printf("U1_ISR: 0x %08lX | CNDTR: %u | D1_ISR: 0x%08lX\r\n", 
               u1_isr, dma_cndtr, dma_isr);
        
        /* Clear USART1 error flags so they don't get stuck */
        USART1->ICR |= USART_ICR_FECF | USART_ICR_ORECF | USART_ICR_NECF;
    }
}