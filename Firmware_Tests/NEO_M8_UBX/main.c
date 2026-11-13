#include "stm32g0b1xx.h"  /* STM32 peripheral registers and CMSIS functions. */
#include "clock.h"        /* Your PLL setup. */
#include "gpio.h"         /* Your GPIO alternate-function setup. */
#include "neo_m8_ubx.h"   /* Updated GPS library. */
#include <stdio.h>        /* printf(). */


/*
 * This counter is written by an interrupt and read by main.
 * volatile prevents the compiler from assuming it never changes.
 */
static volatile uint32_t gpsTestMs;


/* SysTick calls this interrupt handler once per millisecond. */
void SysTick_Handler(void)
{
    ++gpsTestMs;
}


/*
 * Retarget printf output to USART2.
 * This follows the _write approach from your existing test.
 */
int _write(int file, char *ptr, int len)
{
    int i;  /* Index into the text supplied by printf. */

    /* This test does not distinguish stdout from other file numbers. */
    (void)file;

    /* Transmit each character in the supplied text. */
    for (i = 0; i < len; ++i)
    {
        /* Wait until the transmit-data register can accept a byte. */
        while (!(USART2->ISR & USART_ISR_TXE_TXFNF))
        {
        }

        /* Writing TDR starts transmission of this character. */
        USART2->TDR = (uint8_t)ptr[i];
    }

    /* Report that all characters were accepted for transmission. */
    return len;
}


int main(void)
{
    /* Timestamp of the previous diagnostic print. */
    uint32_t last_print = 0U;

    /* Configure your system clock to 64 MHz. */
    Clock_InitPll(PLL_64MHZ);

    /*
     * In this standalone test, use no AHB or APB division.
     * Therefore HCLK and PCLK are both 64 MHz.
     */
    RCC->CFGR &= ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE);

    /* Enable GPIOA for debug and GPIOC for GPS. */
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN |
                   RCC_IOPENR_GPIOCEN;

    /* Enable the debug USART2 peripheral clock. */
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    RCC->APBENR1 |= RCC_APBENR1_USART3EN;
    /* PA2 becomes USART2 TX using AF1. */
    GPIO_InitAlternateF(GPIOA, 2, 1);

    /* PA3 becomes USART2 RX using AF1. */
    GPIO_InitAlternateF(GPIOA, 3, 1);

       // Disable USART2 and clear its previous operating configuration.
    USART2->CR1 = 0U;

    // Select PCLK as the USART2 clock source.
    RCC->CCIPR &= ~RCC_CCIPR_USART2SEL;

    // One stop bit; clear special operating modes.
    USART2->CR2 = 0U;

    // Disable flow control, DMA, and other previous CR3 settings.
    USART2->CR3 = 0U;

    // Use the USART clock without additional division.
    USART2->PRESC = 0U;

    UART_Init(USART2, 115200U, 0);

    /* PC10 becomes USART3 TX: connect to GPS RX. */
    GPIO_InitAlternateF(GPIOC, 10, 0);

    /* PC11 becomes USART3 RX: connect to GPS TX. */
    GPIO_InitAlternateF(GPIOC, 11, 0);

    /*
     * 64 MHz / 1000 = 64000 clock ticks per millisecond.
     * CMSIS configures SysTick and enables its interrupt.
     */
    SysTick_Config(64000000U / 1000U);

    /*
     * Initialize USART3/DMA using the actual 64 MHz PCLK.
     * A return value of zero means initialization was rejected.
     */
    if (!NEO_M8_Init(USART3, 64000000U))
    {
        printf("GPS init failed\r\n");

        /* Stop this test because reception was not initialized. */
        for (;;)
        {
        }
    }

    /* Print the configuration once after startup. */
    printf("GPS USART3 PC10/PC11 115200; DMA1 CH2; UBX NAV-PVT\r\n");

    /* Run the cooperative processing loop continuously. */
    for (;;)
    {
        /* Take one consistent millisecond reading for this iteration. */
        uint32_t now = gpsTestMs;

        /*
         * Process available GPS bytes on every loop iteration.
         * There is no delay_ms() here.
         */
        NEO_M8_Process(now);

        /* Print only when at least one second has elapsed. */
        if ((uint32_t)(now - last_print) >= 1000U)
        {
            /* Remember when this print interval started. */
            last_print = now;

            /*
             * Cast values to match printf's format specifiers:
             * %lu expects unsigned long.
             * %u expects unsigned int.
             *
             * This print is blocking bench diagnostics.
             * GPS DMA continues receiving during transmission.
             */
            printf(
                "B=%lu PVT=%lu CK=%lu UE=%lu DE=%lu GAP=%lu "
                "fresh=%u pos=%u utc=%u fix=%u sv=%u DMA=%lu\r\n",

                (unsigned long)NEO_M8_Stats.BytesProcessed,
                (unsigned long)NEO_M8_Stats.PvtPackets,
                (unsigned long)NEO_M8_Stats.ChecksumErrors,
                (unsigned long)NEO_M8_Stats.UartErrors,
                (unsigned long)NEO_M8_Stats.DmaErrors,
                (unsigned long)NEO_M8_Stats.ServiceGaps,

                (unsigned)NEO_M8_Stats.Fresh,
                (unsigned)NEO_M8_Stats.PositionValid,
                (unsigned)NEO_M8_Stats.UtcValid,
                (unsigned)NEO_M8_PVT.fixType,
                (unsigned)NEO_M8_PVT.numSV,

                /* Remaining DMA transfers, not received packet size. */
                (unsigned long)DMA1_Channel2->CNDTR
            );
        }
    }
}