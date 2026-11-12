#include "system_time.h"

static volatile uint32_t systemMs = 0U;

void SysTick_Handler(void)
{
    systemMs++;
}

uint32_t SystemTime_GetMs(void)
{
    return systemMs;
}