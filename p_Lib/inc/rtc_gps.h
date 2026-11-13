#ifndef RTC_GPS_H
#define RTC_GPS_H

#include <stdint.h>

// Ordinary binary values for application code and printf.
typedef struct
{
    uint16_t Year;
    uint8_t Month;
    uint8_t Day;
    uint8_t Hour;
    uint8_t Minute;
    uint8_t Second;

} RTC_DateTime_t;


// Each state performs a small amount of work, then returns to main.
typedef enum
{
    RTC_WAIT_CLOCK = 0, // Waiting for LSE and backup-domain access.
    RTC_WAIT_GPS,       // Waiting for a newly accepted valid GPS time.
    RTC_WAIT_INIT,      // Waiting for RTC calendar-write permission.
    RTC_WAIT_SHADOW,    // Waiting for readable calendar registers.
    RTC_RUNNING,        // Calendar has been set and is running.
    RTC_FAILED         // Check rtcError.

} RTC_State_t;


// Visible in the debugger.
extern volatile RTC_State_t rtcState;
extern volatile uint8_t rtcSynchronized;
extern volatile uint32_t rtcError;


// Call once after your millisecond timebase has been initialized.
void RTC_GPS_Start(uint32_t now_ms);

// Call continuously, immediately after processing GPS.
void RTC_GPS_Update(uint32_t now_ms, uint8_t new_pvt);

// Returns 1 when a synchronized calendar reading is available.
uint8_t RTC_GPS_Read(RTC_DateTime_t *out);

#endif