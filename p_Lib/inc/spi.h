#ifndef SPI_H
#define SPI_H

#include <stdint.h>
#include "stm32g0b1xx.h"

// SPI baud-rate divider settings.
// These values go directly into SPI_CR1_BR bits.
#define DIV_2      0U
#define DIV_4      SPI_CR1_BR_0
#define DIV_8      SPI_CR1_BR_1
#define DIV_16     (SPI_CR1_BR_1 | SPI_CR1_BR_0)
#define DIV_32     SPI_CR1_BR_2
#define DIV_64     (SPI_CR1_BR_2 | SPI_CR1_BR_0)
#define DIV_128    (SPI_CR1_BR_2 | SPI_CR1_BR_1)
#define DIV_256    (SPI_CR1_BR_2 | SPI_CR1_BR_1 | SPI_CR1_BR_0)

/**
 * @brief Initializes an SPI peripheral as master.
 * @param spi Pointer to SPI peripheral, for example SPI2.
 * @param baudDivider SPI baud divider, for example DIV_4.
 * @param cpol Clock polarity: 0 or 1.
 * @param cpha Clock phase: 0 or 1.
 */
void SPI_Init(SPI_TypeDef *spi, uint32_t baudDivider, uint8_t cpol, uint8_t cpha);
void SPI_TxByte(SPI_TypeDef *spi, uint8_t data);
/**
 * @brief Sends one byte over SPI and reads the received byte.
 * @param spi Pointer to SPI peripheral, for example SPI2.
 * @param data Byte to transmit.
 * @return Byte received during transmission.
 */
uint8_t SPI_TxRxByte(SPI_TypeDef *spi, uint8_t data);

/**
 * @brief Identifies why a polled SPI transfer failed.
 *
 * A fault remains latched until MCU reset. Continuing an interrupted
 * SD transaction could misinterpret later bytes, so we stop transfers
 * after the first fault.
 */
typedef enum
{
    SPI_FAULT_NONE = 0,
    SPI_FAULT_DISABLED,
    SPI_FAULT_TX_TIMEOUT,
    SPI_FAULT_RX_TIMEOUT,
    SPI_FAULT_BUSY_TIMEOUT,
    SPI_FAULT_HARDWARE
} SPI_Fault_t;

/**
 * @brief Runtime evidence from actual SPI transfers.
 *
 * This diagnostic state is shared by the polled SPI functions.
 * A fault stops all calls through these functions until MCU reset.
 * DriveShield currently uses these functions for its SD SPI link.
 */
typedef struct
{
    SPI_Fault_t Fault;       // First fault; preserved for diagnosis.
    uint32_t FaultCount;    // Number of faults latched this boot.
    uint32_t Status;        // SPI status register at the failure.
    uint32_t Peripheral;    // Address identifying the SPI peripheral.
} SPI_Debug_t;

extern volatile SPI_Debug_t spiDebug;
#endif