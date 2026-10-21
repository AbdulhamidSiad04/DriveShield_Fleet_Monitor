#include "neo_m8.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Global variables actually defined here */
uint8_t rx_buffer[RX_BUF_SIZE];
NEO_M8_Data_t NEO_M8_Data = {0};

/* Private variables */
static uint16_t last_dma_pos = 0;
static volatile uint8_t process_flag = 0;
static USART_TypeDef* gps_uart;
static char nmea_buf[NMEA_MAX_LEN];
static uint8_t nmea_idx = 0;

/* Internal parser prototypes */
static void Process_NMEA_Sentence(char* sentence);
static float Parse_Coordinate(const char* coord_str, char dir);


void NEO_M8_Init(USART_TypeDef* uart, GPIO_TypeDef* pps_port, uint8_t pps_pin)
{
    gps_uart = uart;

    /* Initialize 1PPS EXTI */
    EXTI_InitGPIOInterrupt(pps_port, pps_pin, EXTI_TRIGGER_RISING, EXTI_PULL_DOWN);
    EXTI_EnableIRQ(pps_pin, 1);
    
    UART_Init(uart, 9600, 0);
    uart->CR1 &= ~USART_CR1_UE; 
    uart->CR3 |= USART_CR3_DMAR;
    uart->CR1 |= USART_CR1_IDLEIE; 
    uart->CR1 |= USART_CR1_UE;

    RCC->AHBENR |= RCC_AHBENR_DMA1EN;

    if(uart == USART1) {
        DMAMUX1_Channel1->CCR = DMAMUX_REQ_USART1_RX;
    }
    else if(uart == USART2) {
        DMAMUX1_Channel1->CCR = DMAMUX_REQ_USART2_RX;
    }

    DMA1_Channel2->CCR &= ~DMA_CCR_EN;
    DMA1_Channel2->CPAR = (uint32_t)&uart->RDR;
    DMA1_Channel2->CMAR = (uint32_t)rx_buffer;
    DMA1_Channel2->CNDTR = RX_BUF_SIZE;
    DMA1_Channel2->CCR |= DMA_CCR_MINC | DMA_CCR_CIRC;

    DMA1->IFCR = DMA_IFCR_CGIF2; 
    DMA1_Channel2->CCR |= DMA_CCR_EN;

    if(uart == USART1) NVIC_EnableIRQ(USART1_IRQn);
    /* For STM32G0B1, USART2 IRQ is shared with LPUART2 in some CMSIS headers */
    else if(uart == USART2) NVIC_EnableIRQ(USART2_LPUART2_IRQn); 
}

void NEO_M8_IDLE_IRQHandler(void)
{
    if(gps_uart->ISR & USART_ISR_IDLE)
    {
        gps_uart->ICR = USART_ICR_IDLECF;
        process_flag = 1;
    }
}

void NEO_M8_PPS_IRQHandler(uint8_t pps_pin)
{
    if(EXTI_IsRisingPending(pps_pin))
    {
        EXTI_ClearRisingPending(pps_pin);
        NEO_M8_Data.last_pps_ticks++;
    }
}

void NEO_M8_Process(void)
{
    if(!process_flag) return;
    process_flag = 0;

    uint16_t curr_dma_pos = RX_BUF_SIZE - DMA1_Channel2->CNDTR;

    while(last_dma_pos != curr_dma_pos)
    {
        char c = (char)rx_buffer[last_dma_pos];

        if(c == '$') {
            nmea_idx = 0;
            nmea_buf[nmea_idx++] = c;
        }
        else if(nmea_idx > 0 && nmea_idx < NMEA_MAX_LEN -1) {
            nmea_buf[nmea_idx++] = c;
            if(c == '\n') {
                nmea_buf[nmea_idx] = '\0';
                GPIOA->BSRR = (1 << 9);
                Process_NMEA_Sentence(nmea_buf);
                GPIOA->BRR = (1 << 9);
                nmea_idx = 0;
            }
        }
        else {
            nmea_idx = 0; 
        }

        last_dma_pos++;
        if(last_dma_pos >= RX_BUF_SIZE) {
            last_dma_pos = 0;
        }
    }
}

static void Process_NMEA_Sentence(char* sentence) 
{
    printf("%s\r\n", sentence);

    uint8_t calc_crc = 0;
    uint8_t msg_crc = 0;
    char* asterisk = strchr(sentence, '*');
    
    if (!asterisk) return;
    
    for (char* p = sentence + 1; p < asterisk; p++) {
        calc_crc ^= *p;
    }
    msg_crc = (uint8_t)strtol(asterisk + 1, NULL, 16);
    
    if (calc_crc != msg_crc) return;

    char* tokens[15] = {0};
    uint8_t t_idx = 0;
    tokens[t_idx++] = sentence;
    
    for (char* p = sentence; *p != '\0'; p++) {
        if (*p == ',') {
            *p = '\0';
            tokens[t_idx++] = p + 1;
            if (t_idx >= 15) break;
        }
    }

    if (strcmp(tokens[0], "$GNRMC") == 0 || strcmp(tokens[0], "$GPRMC") == 0) {
        if (tokens[2][0] == 'A') {
            NEO_M8_Data.fix_valid = 1;
            NEO_M8_Data.latitude = Parse_Coordinate(tokens[3], tokens[4][0]);
            NEO_M8_Data.longitude = Parse_Coordinate(tokens[5], tokens[6][0]);
        } else {
            NEO_M8_Data.fix_valid = 0;
        }
    }
}

static float Parse_Coordinate(const char* coord_str, char dir) 
{
    if (!coord_str || *coord_str == '\0') return 0.0f;
    
    float raw = atof(coord_str);
    int degrees = (int)(raw / 100.0f);
    float minutes = raw - (degrees * 100.0f);
    float decimal = degrees + (minutes / 60.0f);
    
    if (dir == 'S' || dir == 'W') {
        decimal = -decimal;
    }
    
    return decimal;
}