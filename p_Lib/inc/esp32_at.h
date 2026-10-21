#ifndef ESP32_AT_H
#define ESP32_AT_H

#include "stm32g0b1xx.h"
#include "stdint.h"

#define ESP32_DEFAULT_BAUD 115200
#define ESP32_HIGH_SPEED_BAUD 921600

//Initializes USART3 and the associated GPIOs for ESP32 communication.
//This starts at default 115200 baud rate
void ESP32_UART_Init(void);

//Commands the ESP32 to switch to a high-speed baud rate with hardware flow control.
//then reconfigures the STM32 USART3 to match the new speed.

void ESP32_SetHighSpeedBaud(void);

uint8_t ESP32_TestHighSpeed(uint8_t attempts);

int ESP32_EnableFlowControl(void);

int ESP32_SendCommand(const char *command, uint32_t timeout_ms);

int ESP32_SendCommandDebug(const char *command, uint32_t timeout_ms);

int ESP32_WaitForOK(void);

int ESP32_TestAT(void);

void ESP32_AT_Test(void);
#endif