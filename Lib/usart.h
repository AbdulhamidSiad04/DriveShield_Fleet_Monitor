// GPIO Library Header (Template Version 1.0)
//
// <USART Lib >
//
// AUTHOR : Abdulhamid Siad
//
// Version History
// Created September CREATED_DATE, CREATE NOTES
// 
///////////////////////////////////////////////////////////////////////

#ifndef  _USART_H 
#define _USART_H
#include "stm32g0b1xx.h"
//#include "stm32g031xx.h"

typedef enum
{
  _USART_RX_ENFORCE_ANY,    // permit any printable character
  _USART_RX_ENFORCE_DIGIT,  // permit only 0-9
  _USART_RX_ENFORCE_HEX     // permit only 0-9,a-f,A-F
} _USART_RX_ENFORCE;

// non-generic version of port init
// NOTE: assumes USART2 on PA2/PA3

void _USART_Init_USART2 (long bus_rate, long baud_rate);

void _USART_Init_USART1 (long bus_rate, long baud_rate);

void _USART_TxByte (USART_TypeDef * pUSART, unsigned char data);

// generic non-blocking RxByte function
int _USART_RxByte (USART_TypeDef * pUSART, unsigned char * pData);


// transmit the NUL terminated string one character at a time with _USART_TxByte
void _USART_TxString (USART_TypeDef * pUSART, char * pStr);

// use escape sequences to place the cursor at the specified position
// this is the \x1B[Y;XH form with formatted argument replacement (sprintf)
void _USART_GotoXY (USART_TypeDef * pUSART, int iCol, int iRow);

// use _USART_GotoXY and _USART_TxString to place the string
void _USART_TxStringXY (USART_TypeDef * pUSART, int iCol, int iRow, char * pStr);

// use an escape sequence to clear the terminal
void _USART_ClearScreen (USART_TypeDef * pUSART);

// generic version of RxByte (blocking)
unsigned char _USART_RxByteB (USART_TypeDef * pUSART);
int _USART_RxString (USART_TypeDef * pUSART, unsigned char * pTargetBuffer, unsigned short iBufferLength, _USART_RX_ENFORCE EnforceType);
void UART_TxBuffer(USART_TypeDef*, uint8_t*, uint16_t);


#endif