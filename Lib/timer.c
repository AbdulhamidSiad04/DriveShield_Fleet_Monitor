//******************
//Timer / PWM Library
//Author: ABdulhamid Siad
// FILE: timer.c
//

#include "timer.h"

// Enable peripheral clock for the timer you pass in.
// Add more timers here if your course uses them.
static void Timer_EnableClock(TIM_TypeDef *timer)
{
    if (timer == TIM1)      RCC->APBENR2 |= RCC_APBENR2_TIM1EN;
    else if (timer == TIM2) RCC->APBENR1 |= RCC_APBENR1_TIM2EN;
    else if (timer == TIM3) RCC->APBENR1 |= RCC_APBENR1_TIM3EN;
    //else if (timer == TIM6) RCC->APBENR1 |= RCC_APBENR1_TIM6EN;
    //else if (timer == TIM7) RCC->APBENR1 |= RCC_APBENR1_TIM7EN;
    else if (timer == TIM14) RCC->APBENR2 |= RCC_APBENR2_TIM14EN;
    //else if (timer == TIM15) RCC->APBENR2 |= RCC_APBENR2_TIM15EN;
    else if (timer == TIM16) RCC->APBENR2 |= RCC_APBENR2_TIM16EN;
    else if (timer == TIM17) RCC->APBENR2 |= RCC_APBENR2_TIM17EN;
}

// Return pointer to CCR register using the enum offsets provided in timer.h.
// Works for CCR1..CCR4 (common timers). CCR5/CCR6 exist only on some advanced timers.
static volatile uint32_t *Timer_GetCCRPtr(TIM_TypeDef *timer, CCR_Typedef ccr)
{
    // CCR1 address is &timer->CCR1. The enum stores byte offsets from CCR1.
    return (volatile uint32_t *)((uint8_t *)&timer->CCR1 + (uint32_t)ccr);
}

static uint8_t Timer_CCRToChannel(CCR_Typedef ccr)
{
    switch (ccr)
    {
        case TimCCR1: return 1;
        case TimCCR2: return 2;
        case TimCCR3: return 3;
        case TimCCR4: return 4;
        case TimCCR5: return 5;
        case TimCCR6: return 6;
        default:      return 0;
    }
}


void Timer_Init(TIM_TypeDef *timer, uint16_t psc, uint16_t period)
{
    Timer_EnableClock(timer);

    // Stop timer while configuring
    timer->CR1 &= ~TIM_CR1_CEN;

    // Prescaler and auto-reload
    timer->PSC = psc;
    timer->ARR = period;

    // auto-reload preload enable (buffer ARR)
    timer->CR1 |= TIM_CR1_ARPE;

    // Generate an update event to load PSC/ARR immediately
    timer->EGR = TIM_EGR_UG;

    // Clear any pending flags
    timer->SR = 0;
}

void Timer_SetupChannel(TIM_TypeDef *timer, CCR_Typedef ccr, ChannelMode_Typedef chMode)
{
    uint8_t ch = Timer_CCRToChannel(ccr);
    if (ch == 0) return;

    // Disable channel output while we change mode
    // CC1E at bit0, CC2E at bit4, CC3E at bit8, CC4E at bit12
    timer->CCER &= ~(1u << ((ch - 1u) * 4u));

    // We will configure:
    // - CCMR1 for CH1/CH2
    // - CCMR2 for CH3/CH4
    volatile uint32_t *ccmr = (ch <= 2) ? &timer->CCMR1 : &timer->CCMR2;

    // Each channel has 8 bits in CCMR: CH1 uses bits [7:0], CH2 uses [15:8], etc.
    uint32_t shift = ((ch - 1u) % 2u) * 8u;

    // Clear that channel’s section
    uint32_t mask8 = 0xFFu << shift;
    *ccmr &= ~mask8;

    // Common fields inside that 8-bit slice:
    // OCxM (output compare mode) at bits [6:4] (relative)
    // OCxPE preload enable at bit3
    // CCxS (capture/compare selection) at bits [1:0]
    //
    // For input capture, CCxS must be 01 (map IC to TIx).
    // For output compare / PWM, CCxS must be 00.

    uint32_t ccmr_bits = 0;

    switch (chMode)
    {
        case OutputCompareToggle:
            // Output mode, toggle on match: OCxM = 0b011
            // CCxS = 00
            ccmr_bits |= (0x3u << (shift + 4u));
            break;

        case InputCapture:
            // Input capture on TIx: CCxS = 01
            ccmr_bits |= (0x1u << (shift + 0u));
            // Optional: add input filter/prescaler here if your labs need it.
            break;

        case Pwm1:
            // PWM mode 1: OCxM = 0b110
            ccmr_bits |= (0x6u << (shift + 4u));
            // Enable preload so CCR updates safely
            ccmr_bits |= (0x1u << (shift + 3u)); // OCxPE
            break;

        case Pwm2:
            // PWM mode 2: OCxM = 0b111
            ccmr_bits |= (0x7u << (shift + 4u));
            ccmr_bits |= (0x1u << (shift + 3u)); // OCxPE
            break;

        default:
            break;
    }

    *ccmr |= ccmr_bits;

    // For PWM outputs, many timers need MOE (Main Output Enable) in BDTR (advanced timers like TIM1).
    if (timer == TIM1)
    {
        timer->BDTR |= TIM_BDTR_MOE;
    }

    // Enable channel output if this is an output mode (not input capture)
    if (chMode != InputCapture)
    {
        timer->CCER |= (1u << ((ch - 1u) * 4u)); // CCxE = 1
    }
}

void Timer_WriteCCR(TIM_TypeDef *timer, CCR_Typedef ccr, uint32_t ccrTicks)
{
    volatile uint32_t *ccrp = Timer_GetCCRPtr(timer, ccr);
    *ccrp = ccrTicks;
}

void Timer_EnableInterrupt(TIM_TypeDef *timer, IRQn_Type timerIRQn, Timer_IE interruptMask)
{
    // Enable requested interrupts in DIER
    timer->DIER |= (uint32_t)interruptMask;

    // Clear any pending flags so we don’t fire instantly from old events
    // (UIF/CCxIF live in SR, cleared by writing 0 to them usually)
    timer->SR = 0;

    // NVIC enable
    NVIC_ClearPendingIRQ(timerIRQn);
    NVIC_EnableIRQ(timerIRQn);
    // NVIC_SetPriority(timerIRQn, 1);
}

void Timer_SetEnable(TIM_TypeDef *timer, uint16_t en)
{
    if (en) timer->CR1 |= TIM_CR1_CEN;
    else    timer->CR1 &= ~TIM_CR1_CEN;
}

void Timer_SetDelay_us(TIM_TypeDef *timer)
{
    Timer_EnableClock(timer);

    // Stop timer
    timer->CR1 &= ~TIM_CR1_CEN;

    // Make it a free-running upcounter with large ARR
    timer->CR1 = 0;
    timer->PSC = (uint16_t)((SystemCoreClock / 1000000u) - 1u); // 1 MHz tick
    timer->ARR = 0xFFFFu;

    timer->EGR = TIM_EGR_UG;
    timer->SR = 0;
    timer->CNT = 0;

    // Start it
    timer->CR1 |= TIM_CR1_CEN;
}

void Timer_Delay_us(TIM_TypeDef *timer, uint16_t us)
{
    uint16_t start = (uint16_t)timer->CNT;

    while ((uint16_t)((uint16_t)timer->CNT - start) < us)
    {
        // spin 
    }
}
