#ifndef NEO_M8_H
#define NEO_M8_H

#include <stdint.h>
#include "stm32g0b1xx.h"
#include "exti.h"
#include "gpio.h"

typedef struct{
    float latitude;
    float longitude;
    uint8_t fix_valid;
    uint32_t last_pps_ticks;
} NEO_M8_Data_t ;

#define RX_BUF_SIZE 512
#define NMEA_MAX_LEN 82

/* DMAMUX Request IDs for STM32G0B1 */
#define DMAMUX_REQ_USART1_RX 50
#define DMAMUX_REQ_USART2_RX 52

/* Expose globals safely using 'extern' */
extern uint8_t rx_buffer[RX_BUF_SIZE];
extern NEO_M8_Data_t NEO_M8_Data;

/* Public Function Prototypes */
void NEO_M8_Init(USART_TypeDef* uart, GPIO_TypeDef* pps_port, uint8_t pps_pin);
void NEO_M8_Process(void);
void NEO_M8_IDLE_IRQHandler(void);
void NEO_M8_PPS_IRQHandler(uint8_t pps_pin);

#endif /* NEO_M8_H */