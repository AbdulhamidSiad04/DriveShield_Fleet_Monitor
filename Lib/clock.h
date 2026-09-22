// Clock library
//
// Functions to control the clocking options on the device
//
//Abdulhamid Siad
// Created Nov 27 25
//
// Version 1.0
//
//////////////////////////////////////////////////////////
#include "stm32g031xx.h"

#ifndef _CLOCK_Lib
#define _CLOCK_Lib

void _CLOCK_PLL_To_64 (void);
void Clock_MCO_LSI_div64(void);
void _CLOCK_PLL_To_40(void);
void _CLOCK_PLL_To_42(void);
void _CLOCK_PLL_To_20(void);
void _CLOCK_PLL_To_24(void);
void _CLOCK_PLL_To_50(void);
void _CLOCK_PLL_To_60(void);
void _CLOCK_PLL_To_32(void);
void _CLOCK_PLL_To_48(void);
#endif
