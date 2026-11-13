#include "rtc_gps.h"
#include "neo_m8_ubx.h"
#include "clock.h"


// Public diagnostic variables.
volatile RTC_State_t rtcState;
volatile uint8_t rtcSynchronized;
volatile uint32_t rtcError;

// Timestamp when the current hardware-wait stage began.
static uint32_t stageMs;

// Timestamp of the GPS packet selected for synchronization.
static uint32_t packetMs;

// Prepared values for the RTC time and date registers.
static uint32_t pendingTR;
static uint32_t pendingDR;


// Convert an ordinary number into two BCD digits.
static uint32_t Bcd(uint32_t value)
{
    // Tens digit occupies bits 4–7; units digit occupies bits 0–3.
    return ((value / 10U) << 4) | (value % 10U);
}


// Convert two BCD digits back into an ordinary number.
static uint8_t Binary(uint32_t bcd)
{
    return (uint8_t)((bcd >> 4) * 10U + (bcd & 15U));
}


// Return the number of days in a month.
// This implementation supports years 2000 through 2099.
static uint8_t MonthDays(uint16_t year, uint8_t month)
{
    static const uint8_t days[12] =
    {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    // Add one day to February in a leap year.
    return (uint8_t)(
        days[month - 1U] +
        (month == 2U && (year % 4U) == 0U)
    );
}


/*
 * Prepare RTC register values from GPS UTC.
 *
 * We round to the nearest whole second because this first version
 * does not set a fractional RTC phase.
 *
 * Examples:
 * 24 seconds with nano = -319705 -> rounds to 24 seconds.
 * 24 seconds with nano = -750000000 -> rounds to 23 seconds.
 *
 * Conversion through a seconds count handles midnight/month/year
 * boundaries correctly when rounding changes the second.
 */
static uint8_t Prepare(
    const UBX_NAV_PVT_t *p,
    uint32_t *tr,
    uint32_t *dr)
{
    uint16_t year;
    uint8_t month;
    uint8_t day;

    uint32_t days = 0U;
    uint32_t seconds;
    uint32_t weekday;

    // Signed arithmetic permits checking a rounded time before 2000.
    int64_t total;

    /*
     * Require validDate, validTime, and fullyResolved.
     * Reject dates outside the RTC century supported here.
     *
     * A leap-second value of 60 is deliberately skipped:
     * wait for a subsequent ordinary UTC epoch.
     */
    if ((p->valid & 7U) != 7U ||
        p->year < 2000U || p->year > 2099U ||
        p->month < 1U || p->month > 12U ||
        p->day < 1U ||
        p->hour > 23U ||
        p->minute > 59U ||
        p->second > 59U ||
        p->nano <= -1000000000 ||
        p->nano >= 1000000000)
    {
        return 0U;
    }

    // Reject impossible dates such as February 30.
    if (p->day > MonthDays(p->year, p->month))
    {
        return 0U;
    }

    // Count complete years since January 1, 2000.
    for (year = 2000U; year < p->year; ++year)
    {
        days += ((year % 4U) == 0U) ? 366U : 365U;
    }

    // Add complete months in the current year.
    for (month = 1U; month < p->month; ++month)
    {
        days += MonthDays(p->year, month);
    }

    // Add complete days before the current day.
    days += p->day - 1U;

    // Convert the complete calendar into seconds since 2000-01-01.
    total = (int64_t)days * 86400 +
            p->hour * 3600U +
            p->minute * 60U +
            p->second;

    // Round a sufficiently negative fraction to the previous second.
    if (p->nano < -500000000)
    {
        --total;
    }

    // Round a positive half-second or more to the next second.
    if (p->nano >= 500000000)
    {
        ++total;
    }

    // Reject rounding outside the supported 2000–2099 calendar.
    if (total < 0 || total >= INT64_C(3155760000))
    {
        return 0U;
    }

    // Separate complete days from seconds within the day.
    days = (uint32_t)(total / 86400);
    seconds = (uint32_t)(total % 86400);

    /*
     * RTC weekdays use Monday=1 through Sunday=7.
     * January 1, 2000 was Saturday, represented by 6.
     */
    weekday = ((days + 5U) % 7U) + 1U;

    // Convert the rounded day count back to a calendar year.
    year = 2000U;

    while (days >= (((year % 4U) == 0U) ? 366U : 365U))
    {
        days -= ((year % 4U) == 0U) ? 366U : 365U;
        ++year;
    }

    // Convert the remaining days into a month.
    month = 1U;

    while (days >= MonthDays(year, month))
    {
        days -= MonthDays(year, month);
        ++month;
    }

    // Remaining days are zero-based; calendar dates are one-based.
    day = (uint8_t)(days + 1U);

    // Assemble BCD hours, minutes, and seconds into RTC_TR.
    *tr = (Bcd(seconds / 3600U) << 16) |
          (Bcd((seconds / 60U) % 60U) << 8) |
           Bcd(seconds % 60U);

    // Assemble BCD year, weekday, month, and date into RTC_DR.
    *dr = (Bcd(year - 2000U) << 16) |
          (weekday << 13) |
          (Bcd(month) << 8) |
           Bcd(day);

    return 1U;
}


// Record a failure without trapping the main loop.
static void Fail(uint32_t code)
{
    rtcError = code;
    rtcSynchronized = 0U;
    rtcState = RTC_FAILED;
}


// Start this module once per application startup.
void RTC_GPS_Start(uint32_t now_ms)
{
    // Do not automatically trust time retained from an earlier run.
    rtcSynchronized = 0U;

    rtcError = 0U;
    stageMs = now_ms;
    rtcState = RTC_WAIT_CLOCK;
}


// Advance the RTC setup without blocking GPS processing.
void RTC_GPS_Update(uint32_t now_ms, uint8_t new_pvt)
{
    int8_t clockStatus;
    UBX_NAV_PVT_t p;

    switch (rtcState)
    {
        case RTC_WAIT_CLOCK:

            // Advance the clock setup using your clock library.
            clockStatus = Clock_LSE_Poll();

            // Existing RTC source or bypass configuration conflicts.
            if (clockStatus < 0)
            {
                Fail(1U);
                break;
            }

            if (clockStatus == 1)
            {
                // Clock is ready; now wait for a new GPS solution.
                rtcState = RTC_WAIT_GPS;
            }
            else if ((uint32_t)(now_ms - stageMs) > 5000U)
            {
                // LSE/access did not become ready within five seconds.
                Fail(2U);
            }

            break;


        case RTC_WAIT_GPS:

            // Do not attempt a calendar write without a running LSE.
            if (!(RCC->BDCR & RCC_BDCR_LSERDY))
            {
                Fail(6U);
                break;
            }

            /*
             * Require a packet accepted on this loop iteration,
             * valid GPS UTC, and recent STM32 processing time.
             *
             * PositionValid is deliberately not required for UTC.
             */
            if (!new_pvt ||
                !NEO_M8_Stats.UtcValid ||
                (uint32_t)(now_ms - NEO_M8_Stats.LastPvtMs) > 100U)
            {
                break;
            }

            // GPS parser and RTC update both execute in main context.
            p = NEO_M8_PVT;

            // Validate, round, and encode the calendar.
            if (!Prepare(&p, &pendingTR, &pendingDR))
            {
                // Wait for a later suitable GPS packet.
                break;
            }

            packetMs = NEO_M8_Stats.LastPvtMs;

            // Unlock protected RTC registers with the required keys.
            RTC->WPR = 0xCAU;
            RTC->WPR = 0x53U;

            // Request initialization mode; the calendar will stop.
            RTC->ICSR |= RTC_ICSR_INIT;

            stageMs = now_ms;
            rtcState = RTC_WAIT_INIT;

            break;


        case RTC_WAIT_INIT:

            /*
             * Abort if entering initialization takes too long,
             * or the selected packet waits too long in our software.
             */
            if ((uint32_t)(now_ms - stageMs) > 20U ||
                (uint32_t)(now_ms - packetMs) > 100U)
            {
                // Leave initialization mode and restore protection.
                RTC->ICSR &= ~RTC_ICSR_INIT;
                RTC->WPR = 0xFFU;

                Fail(3U);
                break;
            }

            // Hardware has not granted calendar-write access yet.
            if (!(RTC->ICSR & RTC_ICSR_INITF))
            {
                break;
            }

            /*
             * FMT=0: use 24-hour time.
             * BYPSHAD=0: use synchronized shadow calendar registers.
             */
            RTC->CR &= ~(RTC_CR_FMT | RTC_CR_BYPSHAD);

            /*
             * Divide 32768 Hz into 1 Hz:
             *
             * 32768 / (127 + 1) / (255 + 1) = 1.
             *
             * Configure synchronous and asynchronous prescalers.
             */
            RTC->PRER = 255U;
            RTC->PRER |= 127U << RTC_PRER_PREDIV_A_Pos;

            // Write the prepared calendar while initialization is active.
            RTC->TR = pendingTR;
            RTC->DR = pendingDR;

            // Leave initialization mode so the calendar runs.
            RTC->ICSR &= ~RTC_ICSR_INIT;

            // Request a fresh synchronization of shadow registers.
            RTC->ICSR &= ~RTC_ICSR_RSF;

            // Restore RTC register write protection.
            RTC->WPR = 0xFFU;

            stageMs = now_ms;
            rtcState = RTC_WAIT_SHADOW;

            break;


        case RTC_WAIT_SHADOW:

            // RSF indicates the shadow registers have synchronized.
            if (RTC->ICSR & RTC_ICSR_RSF)
            {
                rtcSynchronized = 1U;
                rtcState = RTC_RUNNING;
            }
            else if ((uint32_t)(now_ms - stageMs) > 100U)
            {
                Fail(4U);
            }

            break;


        case RTC_RUNNING:

            // Detect loss of the required oscillator/RTC clock enable.
            if (!(RCC->BDCR & RCC_BDCR_LSERDY) ||
                !(RCC->BDCR & RCC_BDCR_RTCEN))
            {
                Fail(6U);
            }

            /*
             * No repeated calendar writes here.
             * The RTC keeps time independently after its initial setting.
             */
            break;


        default:

            // RTC_FAILED: retain the diagnostic state until restarted.
            break;
    }
}


/*
 * Read from main context, normally once per second.
 * Do not read the RTC calendar separately from an ISR.
 *
 * Reading TR locks the corresponding shadow calendar.
 * Reading DR completes the consistent read and releases the lock.
 */
uint8_t RTC_GPS_Read(RTC_DateTime_t *out)
{
    uint32_t tr;
    uint32_t dr;

    // Require a valid destination and completed synchronization.
    if (!out || !rtcSynchronized || rtcState != RTC_RUNNING)
    {
        return 0U;
    }

    // Keep this order: time first, date second.
    tr = RTC->TR;
    dr = RTC->DR;

    // Extract each BCD field and convert it into an ordinary number.
    out->Year = (uint16_t)(
        2000U + Binary((dr >> 16) & 0xFFU)
    );

    out->Month  = Binary((dr >> 8) & 0x1FU);
    out->Day    = Binary(dr & 0x3FU);
    out->Hour   = Binary((tr >> 16) & 0x3FU);
    out->Minute = Binary((tr >> 8) & 0x7FU);
    out->Second = Binary(tr & 0x7FU);

    return 1U;
}