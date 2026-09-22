// ADC Library
//
// Functions perform very basic A/D reading (in development)
//
// Simon Walker
// Created October 2024, initial build, demonstration version only
//
// Version 1.0
// 
///////////////////////////////////////////////////////////////////////

#include <stdint.h>
#include "stm32g031xx.h"

void ADC_Init_DMA(void);
uint16_t ADC_GetLatest(void);