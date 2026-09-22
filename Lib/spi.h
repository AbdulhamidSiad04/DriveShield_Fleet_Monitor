/*********************************************************************
* File    : spi.h
* Purpose : Simple SPI function prototypes and settings
*
* This header gives us:
* 1. Easy names for SPI baud rate settings
* 2. Function prototypes for SPI setup and byte transfer
*
* Made to work with STM32G0B1 and teacher-style code.
*********************************************************************/

#ifndef SPI_H
#define SPI_H

#include <stdint.h>
#include "stm32g031xx.h"

/*
  SPI baud rate divider choices.

  These values are written into the BR bits in SPIx->CR1.

  Example:
  DIV_4 means SPI clock = peripheral clock / 4
*/
#define DIV_2    0x00
#define DIV_4    0x01
#define DIV_8    0x02
#define DIV_16   0x03
#define DIV_32   0x04
#define DIV_64   0x05
#define DIV_128  0x06
#define DIV_256  0x07

/*
  SPI_Init

  What it does:
  - Sets the baud rate
  - Sets clock polarity
  - Sets clock phase
  - Puts SPI into master mode
  - Uses software slave management
  - Sets 8-bit transfers
  - Turns SPI on

  Parameters:
  spi  = which SPI peripheral to use, like SPI2
  div  = baud rate divider, like DIV_4
  pol  = clock polarity, 0 or 1
  pha  = clock phase, 0 or 1
*/
void SPI_Init(SPI_TypeDef *spi, uint8_t div, uint8_t pol, uint8_t pha);

/*
  SPI_TxRxByte

  What it does:
  - Sends one byte on SPI
  - Waits until transfer is done
  - Returns the received byte

  Even if we do not care about received data, SPI always shifts data both ways,
  so this function still returns one byte.
*/
uint8_t SPI_TxRxByte(SPI_TypeDef *spi, uint8_t txData);

#endif