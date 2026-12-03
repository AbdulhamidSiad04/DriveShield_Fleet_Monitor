#include "stm32g0b1xx.h"
#include "cornering_port.h"
#include "cornering_config.h"
/* Dedicated bus state; no blocking peripheral wait loops. */
static uint8_t phase, index, regSaved, lengthSaved, writeSaved, *dataSaved;
static uint32_t started;
static ServoRig rig;
/* Abort releases peripheral state. Stuck external wiring is handled by backoff
 * and re-probe. Startup bus recovery is done once in I2C1_BusRecover below. */
void CornerPort_Abort(void *ctx)
{
    (void)ctx;
    I2C1->CR1 = 0;
    RCC->APBRSTR1 |= RCC_APBRSTR1_I2C1RST;
    RCC->APBRSTR1 &= ~RCC_APBRSTR1_I2C1RST;
    I2C1->TIMINGR = CORNER_I2C_TIMING;
    I2C1->CR1 = I2C_CR1_PE;
    phase = 0;
}
/* Free a sensor stuck holding SDA low after an MCU reset mid-transfer:
 * 9 SCL clocks + STOP, done as plain GPIO before I2C1 takes the pins.
 * Startup only (called once from CornerPort_Init), so the short busy-wait
 * delays never run inside the main loop. */
static void I2C1_BusRecover(void)
{
    GPIOB->OTYPER |= (1U << 8) | (1U << 9); /* open-drain */
    GPIOB->PUPDR = (GPIOB->PUPDR & ~((3U << 16) | (3U << 18))) | (1U << 16) | (1U << 18);
    GPIOB->BSRR = (1U << 8) | (1U << 9);    /* both released high */
    GPIOB->MODER = (GPIOB->MODER & ~((3U << 16) | (3U << 18))) | (1U << 16) | (1U << 18);
    for (int i = 0; i < 9; i++)
    {
        GPIOB->BRR = 1U << 8;  /* SCL low */
        for (volatile int d = 0; d < 200; d++) {}
        GPIOB->BSRR = 1U << 8; /* SCL high */
        for (volatile int d = 0; d < 200; d++) {}
    }
    GPIOB->BRR = 1U << 9;      /* STOP: SDA low while SCL high... */
    for (volatile int d = 0; d < 200; d++) {}
    GPIOB->BSRR = 1U << 9;     /* ...then SDA high */
    for (volatile int d = 0; d < 200; d++) {}
}
/* Dedicated I2C1 uses HSI16 regardless of the 64 MHz CPU clock. GPIO output
 * levels require external pull-ups; never power the servo from the MCU rail. */
void CornerPort_Init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOBEN;
    I2C1_BusRecover(); /* release a stuck IMU before I2C1 takes PB8/PB9 */
    RCC->APBENR1 |= RCC_APBENR1_I2C1EN;
    RCC->CCIPR = (RCC->CCIPR & ~RCC_CCIPR_I2C1SEL_Msk) | (2U << RCC_CCIPR_I2C1SEL_Pos);
    GPIOB->MODER = (GPIOB->MODER & ~((3U << 16) | (3U << 18))) | (2U << 16) | (2U << 18);
    GPIOB->OTYPER |= (1U << 8) | (1U << 9);
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~0xffU) | 0x66U;
    // internal pull-ups on pb8/pb9, the steval board has none (same as the rig test)
    GPIOB->PUPDR = (GPIOB->PUPDR & ~((3U << 16) | (3U << 18))) | (1U << 16) | (1U << 18);
    CornerPort_Abort(0);
    Rig_Init(&rig);
#if DRIVESHIELD_BENCH
    /* PA8 AF2 TIM1_CH1; independent of TIM3 and SPI1 pins. */
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR2 |= RCC_APBENR2_TIM1EN;
    GPIOA->MODER = (GPIOA->MODER & ~(3U << 16)) | (2U << 16);
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~15U) | 2U;
    TIM1->CR1 = 0;
    TIM1->PSC = 63;
    TIM1->ARR = 19999;
    TIM1->CCR1 = 1500;
    TIM1->CCMR1 = (6U << 4) | TIM_CCMR1_OC1PE;
    TIM1->CCER = TIM_CCER_CC1E;
    TIM1->BDTR = TIM_BDTR_MOE;
    TIM1->EGR = TIM_EGR_UG;
    TIM1->SR = 0;
    TIM1->DIER = TIM_DIER_UIE;
    NVIC_EnableIRQ(TIM1_BRK_UP_TRG_COM_IRQn);
    TIM1->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
#endif
}
/* Register read uses a repeated START; write sends register then data. Retain
 * caller buffer until STOP. Each call handles at most one byte/transition. */
int CornerPort_Transfer(void *ctx, uint8_t reg, uint8_t *data, uint8_t n, uint8_t writing,
                        uint32_t now)
{
    (void)ctx;
    if (!data || !n || n > 32)
        return -1;
    if (!phase)
    {
        phase = 1;
        started = now;
        regSaved = reg;
        dataSaved = data;
        lengthSaved = n;
        writeSaved = writing;
        index = 0;
    }
    if (reg != regSaved || data != dataSaved || n != lengthSaved || writing != writeSaved)
    {
        CornerPort_Abort(0);
        return -1;
    }
    uint32_t status = I2C1->ISR;
    if (now - started > 20 ||
        (status & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO | I2C_ISR_OVR)))
    {
        CornerPort_Abort(0);
        return -1;
    }
    switch (phase)
    {
    case 1:
        if (!(status & I2C_ISR_BUSY))
        {
            I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;
            I2C1->CR2 = (0x6bU << 1) | ((writing ? (uint32_t)n + 1 : 1U) << 16) | I2C_CR2_START |
                        (writing ? I2C_CR2_AUTOEND : 0);
            phase = 2;
        }
        break;
    case 2:
        if (status & I2C_ISR_TXIS)
        {
            I2C1->TXDR = reg;
            phase = writing ? 3 : 4;
        }
        break;
    case 3:
        if (status & I2C_ISR_TXIS)
        {
            I2C1->TXDR = data[index++];
            if (index == n)
                phase = 6;
        }
        break;
    case 4:
        if (status & I2C_ISR_TC)
        {
            I2C1->CR2 = (0x6bU << 1) | ((uint32_t)n << 16) | I2C_CR2_RD_WRN | I2C_CR2_START |
                        I2C_CR2_AUTOEND;
            phase = 5;
        }
        break;
    case 5:
        if (status & I2C_ISR_RXNE)
        {
            data[index++] = (uint8_t)I2C1->RXDR;
            if (index == n)
                phase = 6;
        }
        break;
    case 6:
        if (status & I2C_ISR_STOPF)
        {
            I2C1->ICR = I2C_ICR_STOPCF;
            phase = 0;
            return 1;
        }
        break;
    default:
        CornerPort_Abort(0);
        return -1;
    }
    return 0;
}
/* IRQ exclusion is only a few scalar assignments; never wraps bus operations. */
int CornerPort_Command(const uint8_t frame[8], uint8_t ready)
{
#if DRIVESHIELD_BENCH
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    int ok = Rig_Command(&rig, frame, ready);
    __set_PRIMASK(mask);
    return ok;
#else
    (void)frame;
    (void)ready;
    return 0;
#endif
}
/* Copy a coherent profile snapshot for main-loop status/calibration decisions. */
void CornerPort_RigSnapshot(ServoRig *out)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    *out = rig;
    __set_PRIMASK(mask);
}
#if DRIVESHIELD_BENCH
/* Single bounded servo tick; does not call into the sensor or transport stack. */
void TIM1_BRK_UP_TRG_COM_IRQHandler(void)
{
    if (TIM1->SR & TIM_SR_UIF)
    {
        TIM1->SR = (uint32_t)~TIM_SR_UIF;
        TIM1->CCR1 = Rig_Tick(&rig);
    }
}
#endif