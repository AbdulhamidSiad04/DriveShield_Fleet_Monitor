//******************
// I2C Library
//
// FILE: i2c.c
//

#include "i2c.h"
#include <stdio.h>

#define I2C_TIMEOUT 100000UL

// ---------- internal helpers ----------

// wait for an ISR flag; returns 0 on NACK or timeout
static int I2C_WaitFlag(I2C_TypeDef *i2c, uint32_t flag)
{
  uint32_t t = I2C_TIMEOUT;
  while (!(i2c->ISR & flag))
  {
    if (i2c->ISR & I2C_ISR_NACKF) return 0;  // nobody answered
    if (--t == 0) return 0;                  // stuck
  }
  return 1;
}

// wait until the bus is free; returns 0 on timeout
static int I2C_WaitIdle(I2C_TypeDef *i2c)
{
  uint32_t t = I2C_TIMEOUT;
  while (i2c->ISR & I2C_ISR_BUSY)
    if (--t == 0) return 0;
  return 1;
}

// after a failed transfer: let the STOP finish, reset the peripheral if it's stuck, clear flags
static void I2C_Recover(I2C_TypeDef *i2c)
{
  uint32_t t = I2C_TIMEOUT;
  while (!(i2c->ISR & I2C_ISR_STOPF) && --t)
    ;
  if (t == 0)
  {
    i2c->CR1 &= ~I2C_CR1_PE;   // software reset of the I2C state machine
    (void)i2c->CR1;
    (void)i2c->CR1;
    i2c->CR1 |= I2C_CR1_PE;
  }
  i2c->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
}

// ---------- public functions ----------

void I2C_Init(I2C_TypeDef *i2c, I2C_Speed speed)
{
  if (i2c == I2C1)
  {
    RCC->APBENR1 |= RCC_APBENR1_I2C1EN;
    RCC->CCIPR &= ~RCC_CCIPR_I2C1SEL;
    RCC->CCIPR |= RCC_CCIPR_I2C1SEL_1;   // 10 = HSI16, timing values assume 16 MHz
  }
  else if (i2c == I2C2)
  {
    RCC->APBENR1 |= RCC_APBENR1_I2C2EN;
  }

  i2c->CR1 &= ~I2C_CR1_PE;   // disable to configure
  i2c->TIMINGR = speed;
  i2c->OAR1 = 0;             // master only: NO own address (own address 0x00 locked up the scan)
  i2c->CR2 = 0;              // 7-bit addressing
  i2c->CR1 |= I2C_CR1_PE;    // enable
}
//-----------------------------------------------------------------------------------
void I2C_Reset(I2C_TypeDef *i2c)
{
  i2c->CR1 &= ~I2C_CR1_PE;
}
//-----------------------------------------------------------------------------------
int I2C_IsBusy(I2C_TypeDef *i2c)
{
  return (i2c->ISR & I2C_ISR_BUSY);
}
//-----------------------------------------------------------------------------------
// scans valid 7-bit addresses only (0x00-0x07 and 0x78-0x7F are reserved)
void I2C_ScanFirstAddr(I2C_TypeDef *i2c)
{
  for (uint8_t address = 0x08; address < 0x78; address++)
  {
    // address only (NBYTES = 0), automatic STOP
    i2c->CR2 = (address << 1) | I2C_CR2_AUTOEND | I2C_CR2_START;

    uint32_t t = I2C_TIMEOUT;
    while (!(i2c->ISR & I2C_ISR_STOPF) && --t)
      ;

    if (t == 0)
      printf("scan stuck at 0x%x, ISR=%X\r\n", address, (unsigned)i2c->ISR);
    else if (!(i2c->ISR & I2C_ISR_NACKF))
      printf("I2C Device found at address: 0x%x\r\n", address);

    I2C_Recover(i2c);
  }
}
//-----------------------------------------------------------------------------------
int I2C_Transmit(I2C_TypeDef *i2c, uint8_t addr, uint8_t *pData, uint8_t size)
{
  if (!I2C_WaitIdle(i2c)) { I2C_Recover(i2c); return 0; }

  i2c->CR2 = ((addr & 0x7F) << 1) | (size << I2C_CR2_NBYTES_Pos)
           | I2C_CR2_AUTOEND | I2C_CR2_START;

  for (int i = 0; i < size; i++)
  {
    if (!I2C_WaitFlag(i2c, I2C_ISR_TXIS)) { I2C_Recover(i2c); return 0; }
    i2c->TXDR = *pData++;
  }

  if (!I2C_WaitFlag(i2c, I2C_ISR_STOPF)) { I2C_Recover(i2c); return 0; }
  i2c->ICR = I2C_ICR_STOPCF;
  return 1;
}
//-----------------------------------------------------------------------------------
int I2C_Writereg(I2C_TypeDef *i2c, uint8_t addr, uint8_t reg, uint8_t *pData, uint8_t size)
{
  if (!I2C_WaitIdle(i2c)) { I2C_Recover(i2c); return 0; }

  // NBYTES = register byte + data bytes
  i2c->CR2 = ((addr & 0x7F) << 1) | ((size + 1) << I2C_CR2_NBYTES_Pos)
           | I2C_CR2_AUTOEND | I2C_CR2_START;

  if (!I2C_WaitFlag(i2c, I2C_ISR_TXIS)) { I2C_Recover(i2c); return 0; }
  i2c->TXDR = reg;

  for (int i = 0; i < size; i++)
  {
    if (!I2C_WaitFlag(i2c, I2C_ISR_TXIS)) { I2C_Recover(i2c); return 0; }
    i2c->TXDR = *pData++;
  }

  if (!I2C_WaitFlag(i2c, I2C_ISR_STOPF)) { I2C_Recover(i2c); return 0; }
  i2c->ICR = I2C_ICR_STOPCF;
  return 1;
}
//-----------------------------------------------------------------------------------
int I2C_Readreg(I2C_TypeDef *i2c, uint8_t addr, uint8_t reg, uint8_t *pData, uint8_t size)
{
  if (!I2C_WaitIdle(i2c)) { I2C_Recover(i2c); return 0; }

  // PHASE 1: send register address, no STOP (we want a repeated START next)
  i2c->CR2 = ((addr & 0x7F) << 1) | (1 << I2C_CR2_NBYTES_Pos) | I2C_CR2_START;

  if (!I2C_WaitFlag(i2c, I2C_ISR_TXIS)) { I2C_Recover(i2c); return 0; }
  i2c->TXDR = reg;

  if (!I2C_WaitFlag(i2c, I2C_ISR_TC)) { I2C_Recover(i2c); return 0; }

  // PHASE 2: repeated START, read 'size' bytes, automatic STOP
  i2c->CR2 = ((addr & 0x7F) << 1) | I2C_CR2_RD_WRN | (size << I2C_CR2_NBYTES_Pos)
           | I2C_CR2_AUTOEND | I2C_CR2_START;

  for (int i = 0; i < size; i++)
  {
    if (!I2C_WaitFlag(i2c, I2C_ISR_RXNE)) { I2C_Recover(i2c); return 0; }
    *pData++ = i2c->RXDR;
  }

  if (!I2C_WaitFlag(i2c, I2C_ISR_STOPF)) { I2C_Recover(i2c); return 0; }
  i2c->ICR = I2C_ICR_STOPCF;
  return 1;
}