#ifndef ESP32_AT_H
#define ESP32_AT_H

#include "stm32g0b1xx.h"
#include "stdint.h"

/* Enable only with STM32 PC12 wired to an active-low, 3.3 V pulled-up EN. */
#ifndef DS_ESP_RESET_PC12
#define DS_ESP_RESET_PC12 0
#endif
#if DS_ESP_RESET_PC12
void ESP32_ResetAssert(void);
void ESP32_ResetRelease(void);
#endif

#define ESP32_DEFAULT_BAUD 115200
#define ESP32_HIGH_SPEED_BAUD 921600

//Initializes USART1 and the associated GPIOs for ESP32 communication.
//This starts at default 115200 baud rate
void ESP32_UART_Init(void);

/* Startup only, after SysTick and the TIM3 microsecond timebase are running.
 * Poll USART1 until 921600 baud and RTS/CTS are verified, before ESP32_RxStart. */
void ESP32_WaitForLink(void);

//Commands the ESP32 to switch to a high-speed baud rate with hardware flow control.
//then reconfigures the STM32 USART1 to match the new speed.

void ESP32_SetHighSpeedBaud(void);
void ESP32_SetProbeProfile(uint8_t fast);
uint8_t ESP32_TxComplete(void);

uint8_t ESP32_TestHighSpeed(uint8_t attempts);

int ESP32_EnableFlowControl(void);

int ESP32_SendCommand(const char *command, uint32_t timeout_ms);

int ESP32_SendCommandDebug(const char *command, uint32_t timeout_ms);

int ESP32_WaitForOK(void);

int ESP32_TestAT(void);

void ESP32_AT_Test(void);

/*
 * Receive-buffer statistics.
 *
 * These counters help distinguish:
 *   hardware reception errors;
 *   software-buffer overflow;
 *   successful byte reception.
 */
typedef struct
{
    uint32_t BytesReceived; /* Error-free bytes read from the UART. */
    uint32_t BytesQueued;   /* Bytes successfully placed in our RAM buffer. */
    uint32_t BufferDrops;   /* Bytes discarded because that buffer was full. */
    uint32_t ErrorEvents;   /* Times the interrupt observed UART errors. */
    uint32_t LastErrors;    /* UART error bits from the latest error event. */

} ESP32_RxStats_t;


/* Updated by the receive interrupt; available in the debugger. */
extern volatile ESP32_RxStats_t ESP32_RxStats;


/*
 * Initialize the RAM receive buffer and enable USART1 reception interrupts.
 *
 * Call once, AFTER ESP32_UART_Init().
 * USART1 must be dedicated to this receiver.
 */
void ESP32_RxStart(void);


/*
 * Copy and remove one received byte from the RAM buffer.
 *
 * Returns:
 *   1 = a byte was returned through 'out'.
 *   0 = buffer empty or destination pointer is NULL.
 *
 * Main-loop only; does not wait for a byte.
 */
uint8_t ESP32_RxPop(uint8_t *out);
int ESP32_SendCommandDataDebug(const char *command,
                               const uint8_t *payload,
                               uint32_t payloadLength,
                               uint32_t timeout_ms);
#endif