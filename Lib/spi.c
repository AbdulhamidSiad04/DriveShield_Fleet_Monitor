/*********************************************************************
* File    : spi.c
* Purpose : Simple SPI setup and transfer functions
*********************************************************************/

#include "spi.h"

void SPI_Init(SPI_TypeDef *spi, uint8_t div, uint8_t pol, uint8_t pha)
{
  /* Turn SPI off first before changing settings */
  spi->CR1 &= ~SPI_CR1_SPE;

  /* Clear baud rate bits, polarity, phase, and some main control bits */
  spi->CR1 &= ~(SPI_CR1_BR | SPI_CR1_CPOL | SPI_CR1_CPHA |
                SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI);

  /* Set baud rate divider */
  spi->CR1 |= ((div & 0x07) << SPI_CR1_BR_Pos);

  /* Set polarity if requested */
  if(pol)
  {
    spi->CR1 |= SPI_CR1_CPOL;
  }

  /* Set phase if requested */
  if(pha)
  {
    spi->CR1 |= SPI_CR1_CPHA;
  }

  /* Master mode */
  spi->CR1 |= SPI_CR1_MSTR;

  /* Software slave management on, internal slave select high */
  spi->CR1 |= SPI_CR1_SSM | SPI_CR1_SSI;

  /* Clear data size bits first */
  spi->CR2 &= ~SPI_CR2_DS;

  /* Set 8-bit data size */
  spi->CR2 |= SPI_CR2_DS_2 | SPI_CR2_DS_1 | SPI_CR2_DS_0;

  /* RXNE set when 8 bits are received */
  spi->CR2 |= SPI_CR2_FRXTH;

  /* Turn SPI on */
  spi->CR1 |= SPI_CR1_SPE;
}

uint8_t SPI_TxRxByte(SPI_TypeDef *spi, uint8_t txData)
{
  /* Wait until transmit buffer is empty */
  while(!(spi->SR & SPI_SR_TXE));

  /* Send one byte */
  *((__IO uint8_t*)(&spi->DR)) = txData;

  /* Wait until a byte is received */
  while(!(spi->SR & SPI_SR_RXNE));

  /* Return the received byte */
  return (uint8_t)spi->DR;
}