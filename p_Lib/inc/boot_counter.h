#ifndef BOOT_COUNTER_H
#define BOOT_COUNTER_H
#include "boot_journal.h"
typedef struct {
    uint32_t Installation[4];
    uint32_t Boot;
} BootIdentity_t;
extern volatile BootStatus_t bootCounterStatus;
extern volatile uint32_t bootCounterValue;
extern volatile uint32_t bootCounterFlashStatus;
/* Once at startup, AFTER SysTick starts, BEFORE CAN/GPS/ESP initialization.
   Startup-only bounded hardware waits; never call from the operating loop. */
uint8_t BootCounter_Init(void);
uint8_t BootCounter_GetIdentity(BootIdentity_t *out);
#endif
