//******************
// ADC Library (continuous background reading via DMA)
// Author : Abdulhamid Siad
// FILE: adc.c
//
#include <stdio.h>
#include "adc.h"
#include "gpio.h"

static volatile uint16_t adcBuffer;

void ADC_Init_DMA(void)
{
    // turns on the ADC peripheral clock in RCC
    RCC->APBENR2 |= RCC_APBENR2_ADCEN;

    // turns on the DMA peripheral clock in RCC too
    RCC->AHBENR |= RCC_AHBENR_DMA1EN;

    // configures PA0 as analog mode
    _GPIO_SetPinMode(GPIOA, 0, _GPIO_PinMode_Analog);

    // makes sure ADC is OFF first, cuz calibration has to happen while disabled
    ADC1->CR &= ~ADC_CR_ADEN;

    // turns on the ADC's internal voltage regulator bit then waits a startup delay
    ADC1->CR |= ADC_CR_ADVREGEN;             // requires setup delay, 20uS
    { for (int i = 0; i < 10000; ) { i++; } } // delay, hopefully defeat opt

    // starts calibration, then waits in a loop until the bit clears itself
    // hardware clears it automatically when done, don't clear it yourself
    ADC1->CR |= ADC_CR_ADCAL;
    while (ADC1->CR & ADC_CR_ADCAL) { ;;; }

    // clears the ADRDY flag first (it can power up already set)
    // then enables the ADC, then waits for ADRDY to actually come up
    // using the ADC before this flag is set gives garbage readings
    ADC1->ISR = ADC_ISR_ADRDY;
    ADC1->CHSELR = 0b00000001;
    ADC1->CFGR1 |= ADC_CFGR1_CONT;

    ADC1->ISR = ADC_ISR_ADRDY;
    ADC1->CR |= ADC_CR_ADEN;
    while (!(ADC1->ISR & ADC_ISR_ADRDY)) { ;;; }

    ADC1->CFGR1 |= ADC_CFGR1_DMAEN;   
    ADC1->CFGR1 |= ADC_CFGR1_DMACFG;
    // sets up the DMA channel: source = ADC's data register, destination = adcBuffer
    DMA1_Channel1->CPAR = (uint32_t)&ADC1->DR;
    DMA1_Channel1->CMAR = (uint32_t)&adcBuffer;
    DMA1_Channel1->CNDTR = 1;

    // circular mode loops forever instead of stopping after 1 transfer
    // PSIZE/MSIZE set to 16-bit since ADC result can go up to 4095, won't fit in 8-bit
    DMA1_Channel1->CCR = 0;
    DMA1_Channel1->CCR |= DMA_CCR_CIRC;
    DMA1_Channel1->CCR |= (0b01 << 8);    // PSIZE 16-bit
    DMA1_Channel1->CCR |= (0b01 << 10);   // MSIZE 16-bit

    DMAMUX1_Channel0->CCR = 5;   // ADC request line = 5 per Table 52, DMAMUX channel 0 maps to DMA1 Channel1

    // enables the DMA channel, separate from the ADC's own enable bit
    DMA1_Channel1->CCR |= DMA_CCR_EN;

    // kicks off the first conversion, after this it just keeps running
    // forever on its own since continuous mode is on
    ADC1->CR |= ADC_CR_ADSTART;
}

uint16_t ADC_GetLatest(void)
{
    return adcBuffer;
}