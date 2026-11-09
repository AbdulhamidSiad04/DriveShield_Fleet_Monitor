// GPIO Library Header (Template Version 1.0)
//
// <General Purpose Input Output Lib >
//
// AUTHOR : Abdulhamid Siad
//
// Version History
// Created September CREATED_DATE, CREATE NOTES
// 
///////////////////////////////////////////////////////////////////////

#ifndef  _GPIO_H 
#define _GPIO_H
#include "stm32g0b1xx.h"
//#include "stm32g031xx.h"  

// *required* system includes go here
// *required* user includes go here

// type definitions go here

typedef enum
{
  _GPIO_PinMode_Input = 0x00,              // digital input
  _GPIO_PinMode_Output = 0x01,             // digital output
  _GPIO_PinMode_AlternateFunction = 0x02,  // alternate function (peripheral use)
  _GPIO_PinMode_Analog = 0x03 // default   // analog input (default, unmapped)
} _GPIO_PinMode;

// prototypes go here
int utiDelay(int ms);
// set the mode of an individual pin, includes mode only Input, Output, AlternateFunction, Analog
//The idea is to apply it to every pin pinNum * 2 then shift 0b11(beacause 11 covers both bits) or 3 of the result of 2 * PinNum
int _GPIO_SetPinMode (GPIO_TypeDef * pPort, int PinNumber, _GPIO_PinMode mode);

// pin state for output functions
void _GPIO_PinToggle (GPIO_TypeDef * pPort, int PinNumber);

void _GPIO_PinSet (GPIO_TypeDef * pPort, int PinNumber);

void _GPIO_PinClear (GPIO_TypeDef * pPort, int PinNumber);

// get the state of the specified pin (0 == clear, !0 == set)
// from IDR (IDR is read only, assumes input pin)
int _GPIO_GetPinIState (GPIO_TypeDef * pPort, int PinNumber);

// get the state of the specified pin (0 == clear, !0 == set)
// from ODR (ODR is R/W, assumes buffered output state)
int _GPIO_GetPinOState (GPIO_TypeDef * pPort, int PinNumber);
void _GPIO_ClockEnable (GPIO_TypeDef * pPort);

int GPIO_InitAlternateF(GPIO_TypeDef * pPort, unsigned int PinNumber,unsigned int FunctionNumber);
int utiDelayRx(USART_TypeDef *pUSART,int ms);
void GPIO_SetOpenDrain(GPIO_TypeDef* pPort, int PinNumber);
void GPIO_SetPull(GPIO_TypeDef* pPort, int PinNumber, int pull);
int _GPIO_SetPinOState (GPIO_TypeDef * pPort, int PinNumber, int state);
//Function to be able to reuse any time delay given
//fucntion creation
// void Delay(void){

//  }
#endif