#include "spi.h"

/*
 * Maximum status-register checks for one wait.
 *
 * This is an iteration limit, NOT a calibrated duration in milliseconds.
 * It prevents an endless wait without depending on SysTick during startup.
 */
#define SPI_POLL_LIMIT 100000UL

/*
 * Static-duration variables start at zero, so Fault initially equals
 * SPI_FAULT_NONE. SPI_Init deliberately does not clear a latched fault.
 */
volatile SPI_Debug_t spiDebug = {0};

/**
 * @brief Records the first SPI failure.
 *
 * Preserving the first failure is useful because later SD failures
 * may only be consequences of this original problem.
 *
 * @param spi   Peripheral that failed.
 * @param fault Reason for stopping the transfer.
 */
static void SPI_LatchFault(SPI_TypeDef *spi, SPI_Fault_t fault)
{
    if (spiDebug.Fault == SPI_FAULT_NONE)
    {
        spiDebug.Status = spi->SR;
        spiDebug.Peripheral = (uint32_t)(uintptr_t)spi;
        spiDebug.FaultCount++;
        spiDebug.Fault = fault;
    }
}

/**
 * @brief Waits a bounded number of checks for a register flag condition.
 *
 * Also detects mode faults and receive overruns. Either means that
 * the current byte exchange cannot be trusted.
 *
 * @param spi          Peripheral being used.
 * @param mask         Status bits to inspect.
 * @param expected     Required value after applying mask.
 * @param timeoutFault Fault to record if the condition never appears.
 * @return 1 when the condition is satisfied; otherwise 0.
 */
static uint8_t SPI_WaitStatus(
    SPI_TypeDef *spi,
    uint32_t mask,
    uint32_t expected,
    SPI_Fault_t timeoutFault)
{
    for (uint32_t remaining = SPI_POLL_LIMIT;
         remaining > 0U;
         remaining--)
    {
        uint32_t status = spi->SR;

        // An overrun means received data was lost.
        // A mode fault means the peripheral's operating state changed.
        if ((status & (SPI_SR_OVR | SPI_SR_MODF)) != 0U)
        {
            SPI_LatchFault(spi, SPI_FAULT_HARDWARE);
            return 0U;
        }

        if ((status & mask) == expected)
        {
            return 1U;
        }
    }

    // Stop instead of trapping the application inside this wait.
    SPI_LatchFault(spi, timeoutFault);
    return 0U;
}

/**
 * @brief Initializes SPI in master mode using software slave management.
 * @param spi Pointer to SPI peripheral, for example SPI2.
 * @param baudDivider SPI baud-rate divider.
 * @param cpol Clock polarity.
 * @param cpha Clock phase.
 */
void SPI_Init(SPI_TypeDef *spi, uint32_t baudDivider, uint8_t cpol, uint8_t cpha)
{
  // Disable SPI before configuration
  spi->CR1 &= ~SPI_CR1_SPE;

  // Clear baud rate, polarity, phase, master, and software NSS settings
  spi->CR1 &= ~(SPI_CR1_BR |
                SPI_CR1_CPOL |
                SPI_CR1_CPHA |
                SPI_CR1_MSTR |
                SPI_CR1_SSM |
                SPI_CR1_SSI |
                SPI_CR1_LSBFIRST);

  // Set baud rate divider
  spi->CR1 |= baudDivider;

  // Set clock polarity if needed
  if(cpol)
  {
    spi->CR1 |= SPI_CR1_CPOL;
  }

  // Set clock phase if needed
  if(cpha)
  {
    spi->CR1 |= SPI_CR1_CPHA;
  }

  // Master mode + software slave management
  spi->CR1 |= SPI_CR1_MSTR;
  spi->CR1 |= SPI_CR1_SSM;
  spi->CR1 |= SPI_CR1_SSI;

  // Configure 8-bit data size
  spi->CR2 &= ~SPI_CR2_DS;
  spi->CR2 |= SPI_CR2_DS_2 | SPI_CR2_DS_1 | SPI_CR2_DS_0;

  // RXNE flag becomes active after 8-bit received data
  spi->CR2 |= SPI_CR2_FRXTH;

  // Enable SPI
  spi->CR1 |= SPI_CR1_SPE;
}

/**
 * @brief Exchanges one byte using bounded polling.
 *
 * On failure, returns 0xFF and latches spiDebug.Fault.
 * Because 0xFF is also valid received data, callers must inspect
 * the fault before treating a complete SD operation as successful.
 *
 * @param spi  Initialized full-duplex SPI peripheral.
 * @param data Byte to transmit.
 * @return Received byte, or 0xFF when the transfer fails.
 */
uint8_t SPI_TxRxByte(SPI_TypeDef *spi, uint8_t data)
{
    uint8_t received;

    // Do not continue sending bytes after an interrupted transaction.
    if (spiDebug.Fault != SPI_FAULT_NONE)
    {
        return 0xFFU;
    }

    // Catch calls made before SPI was enabled.
    if ((spi->CR1 & SPI_CR1_SPE) == 0U)
    {
        SPI_LatchFault(spi, SPI_FAULT_DISABLED);
        return 0xFFU;
    }

    // Wait for room in the transmit FIFO.
    if (!SPI_WaitStatus(
            spi, SPI_SR_TXE, SPI_SR_TXE, SPI_FAULT_TX_TIMEOUT))
    {
        return 0xFFU;
    }

    // Use an 8-bit access so this operation sends exactly one byte.
    *((__IO uint8_t *)&spi->DR) = data;

    // Full-duplex SPI receives one byte for every transmitted byte.
    if (!SPI_WaitStatus(
            spi, SPI_SR_RXNE, SPI_SR_RXNE, SPI_FAULT_RX_TIMEOUT))
    {
        return 0xFFU;
    }

    received = *((__IO uint8_t *)&spi->DR);

    // Ensure the exchange has finished before callers can release CS.
    if (!SPI_WaitStatus(
            spi, SPI_SR_BSY, 0U, SPI_FAULT_BUSY_TIMEOUT))
    {
        return 0xFFU;
    }

    return received;
}

/**
 * @brief Transmits one byte and discards the simultaneously received byte.
 *
 * Using the same exchange function gives both APIs identical timeout
 * handling and drains the receive FIFO after each transmitted byte.
 *
 * This function is for the full-duplex configuration used by SPI_Init.
 *
 * @param spi  Initialized full-duplex SPI peripheral.
 * @param data Byte to transmit.
 */
void SPI_TxByte(SPI_TypeDef *spi, uint8_t data)
{
    (void)SPI_TxRxByte(spi, data);
}