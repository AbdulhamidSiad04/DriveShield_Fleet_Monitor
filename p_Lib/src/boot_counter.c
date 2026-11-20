#include "boot_counter.h"
#include "installation_id.h"
#include "stm32g0b1xx.h"
#include "system_time.h"
#include "boot_journal.h"

#define BASE 0x0807F000UL
#define PAGE_BYTES 0x800UL
#define BUSY (FLASH_SR_BSY1 | FLASH_SR_BSY2 | FLASH_SR_CFGBSY)
#define ERRORS (FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR | \
                FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_PGSERR | \
                FLASH_SR_MISERR | FLASH_SR_FASTERR | FLASH_SR_RDERR | FLASH_SR_OPTVERR)
extern const unsigned char __BOOT_COUNTER_segment_start__;
extern const unsigned char __BOOT_COUNTER_segment_end__;
extern const unsigned char __FLASH_segment_end__;
extern const unsigned char __FLASH_segment_used_end__;
volatile BootStatus_t bootCounterStatus = BOOT_ERR_CONFIG;
volatile uint32_t bootCounterValue;
volatile uint32_t bootCounterFlashStatus;
static uint8_t attempted, ready;

/* Overrides the weak handler in the supplied build. Never swallow an NMI.
   A torn flash write can cause uncorrectable ECC on a subsequent read.
   Stop before collection/publishing instead of guessing a previous boot ID. */
void NMI_Handler(void)
{
    ready = 0U;
    if ((FLASH->ECCR & FLASH_ECCR_ECCD) || (FLASH->ECC2R & FLASH_ECC2R_ECCD))
        bootCounterStatus = BOOT_ERR_ECC;
    else bootCounterStatus = BOOT_ERR_NMI;
    __disable_irq();
    for (;;) { __NOP(); }
}

static int Wait(void)
{
    uint32_t start = SystemTime_GetMs();
    while (FLASH->SR & BUSY) {
        if ((uint32_t)(SystemTime_GetMs() - start) >= 1000U) {
            bootCounterStatus = BOOT_ERR_TIMEOUT;
            return 0;
        }
    }
    bootCounterFlashStatus = FLASH->SR;
    if (FLASH->SR & ERRORS) { bootCounterStatus = BOOT_ERR_IO; return 0; }
    return 1;
}
static int Read(unsigned page, unsigned slot, uint32_t *n, uint32_t *inv)
{
    const volatile uint32_t *a;
    if (page > 1U || slot >= BJ_SLOTS) return 0;
    a = (const volatile uint32_t *)(uintptr_t)(BASE + page * PAGE_BYTES + slot * 8U);
    *n = a[0];
    *inv = a[1];
    if ((FLASH->ECCR & (FLASH_ECCR_ECCC | FLASH_ECCR_ECCD)) ||
        (FLASH->ECC2R & (FLASH_ECC2R_ECCC | FLASH_ECC2R_ECCD))) {
        bootCounterStatus = BOOT_ERR_ECC;
        return 0;
    }
    return 1;
}
static void FlushCache(void)
{
    if (FLASH->ACR & FLASH_ACR_ICEN) {
        FLASH->ACR &= ~FLASH_ACR_ICEN;
        FLASH->ACR |= FLASH_ACR_ICRST;
        FLASH->ACR &= ~FLASH_ACR_ICRST;
        FLASH->ACR |= FLASH_ACR_ICEN;
    }
    __DSB(); __ISB();
}
static int Program(unsigned page, unsigned slot, uint32_t n, uint32_t inv)
{
    volatile uint32_t *a;
    uint32_t primask, old, oldInv;
    int ok;
    if (page > 1U || slot >= BJ_SLOTS || !Wait()) return 0;
    if (!Read(page, slot, &old, &oldInv) || old != UINT32_MAX || oldInv != UINT32_MAX)
        return 0;
    FLASH->SR = ERRORS | FLASH_SR_EOP;
    a = (volatile uint32_t *)(uintptr_t)(BASE + page * PAGE_BYTES + slot * 8U);
    FLASH->CR |= FLASH_CR_PG;
    primask = __get_PRIMASK();
    __disable_irq();
    a[0] = n;
    __ISB();
    a[1] = inv;
    __DSB();
    __set_PRIMASK(primask);
    ok = Wait();
    /* Do not write control registers while an operation remains busy. */
    if (!(FLASH->SR & BUSY)) { FLASH->CR &= ~FLASH_CR_PG; FlushCache(); }
    return ok;
}
static int Erase(unsigned page)
{
    uint32_t cr;
    int ok;
    if (page > 1U || !Wait()) return 0;
    FLASH->SR = ERRORS | FLASH_SR_EOP;
    /* 512 KB, unswapped mapping: bank 2, page 126 or 127. */
    cr = FLASH->CR & ~(FLASH_CR_PNB | FLASH_CR_PER | FLASH_CR_PG | FLASH_CR_BKER);
    FLASH->CR = cr | FLASH_CR_BKER | FLASH_CR_PER |
                ((126U + page) << FLASH_CR_PNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    ok = Wait();
    if (!(FLASH->SR & BUSY)) {
        FLASH->CR &= ~(FLASH_CR_PER | FLASH_CR_PNB | FLASH_CR_BKER);
        FlushCache();
    }
    return ok;
}
uint8_t BootCounter_Init(void)
{
    static const BootJournalIO_t io = {Read, Program, Erase};
    BootStatus_t result;
    uint32_t n;
    if (attempted) return ready;
    attempted = 1U;
    bootCounterStatus = BOOT_ERR_CONFIG;
    /* Reject incompatible memory/layout/option-byte settings, without changing them. */
    if (*(const volatile uint16_t *)FLASHSIZE_BASE != 512U ||
        !(FLASH->OPTR & FLASH_OPTR_nSWAP_BANK) ||
        (uintptr_t)&__BOOT_COUNTER_segment_start__ != BASE ||
        (uintptr_t)&__BOOT_COUNTER_segment_end__ != BASE + 2U * PAGE_BYTES ||
        (uintptr_t)&__FLASH_segment_end__ > BASE ||
        /* Keep this startup adapter and its interrupt code in bank 1. */
        (uintptr_t)&__FLASH_segment_used_end__ > 0x08040000UL ||
        __get_PRIMASK() != 0U || !(SysTick->CTRL & SysTick_CTRL_ENABLE_Msk))
        return 0U;
    if (!Wait()) return 0U;
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123U;
        FLASH->KEYR = 0xCDEF89ABU;
    }
    if (FLASH->CR & FLASH_CR_LOCK) return 0U;
    bootCounterStatus = BOOT_OK;
    result = BootJournal_Next(&io, &n);
    if (!(FLASH->SR & BUSY)) FLASH->CR |= FLASH_CR_LOCK;
    if (result != BOOT_OK) {
        if (bootCounterStatus == BOOT_OK) bootCounterStatus = result;
        return 0U;
    }
    bootCounterValue = n;
    ready = 1U;
    return 1U;
}
uint8_t BootCounter_GetIdentity(BootIdentity_t *out)
{
    static const uint32_t installation[4] = DS_INSTALLATION_WORDS;
    unsigned i;
    if (!ready || !out) return 0U;
    for (i = 0; i < 4U; ++i) out->Installation[i] = installation[i];
    out->Boot = bootCounterValue;
    return 1U;
}
