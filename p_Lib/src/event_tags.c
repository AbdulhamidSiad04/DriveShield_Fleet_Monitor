/* Public types, configuration constants, and function declarations. */
#include "event_tags.h"

/* Provides memset(), used to initialize completed output records. */
#include <string.h>

//Private GPS history entry.

typedef struct
{
    uint32_t Ms;       /* Monotonic timestamp of this observation. */
    int32_t Lat;       /* Latitude in degrees × 10^7. */
    int32_t Lon;       /* Longitude in degrees × 10^7. */
    uint32_t Accuracy; /* Horizontal accuracy estimate in mm. */
    uint8_t Valid;     /* Whether this observation has a usable position. */
}GpsObservation_t;

//Private RTC history entry.
typedef struct
{
    uint32_t Ms;          /* Monotonic timestamp of the RTC observation. */
    uint32_t Seconds2000; /* Calendar expressed as seconds since year 2000. */
    uint8_t Valid;        /* Whether this observation represents valid UTC. */

} UtcObservation_t;

static GpsObservation_t gpsHistory[EVENT_TAG_HISTORY_SIZE];
static UtcObservation_t utcHistory[EVENT_TAG_HISTORY_SIZE];

static uint32_t gpsNext;//Index of the next GPS slot to write
static uint32_t gpsCount;//Number of GPS slots currently considered occupied
static uint32_t utcNext; //Index of the next RTC slot to write.
static uint32_t utcCount;//Number of RTC slots currently considered occupied.


//Remove observations older than the retention limit.
static void Expire(uint32_t now)
{
    /* Continue while at least one GPS observation remains. */
    while (gpsCount != 0U)
    {
        /*
         * Find the oldest occupied GPS slot.
         *
         * gpsNext points just beyond the newest entry.
         * Moving backward by gpsCount reaches the oldest entry.
         *
         * Adding the capacity avoids a negative intermediate value.
         * Modulo wraps the result into the array's index range.
         */
        uint32_t oldest =
            (gpsNext + EVENT_TAG_HISTORY_SIZE - gpsCount) %
            EVENT_TAG_HISTORY_SIZE;

        /*
         * If the oldest observation is recent enough, all newer
         * observations are also recent enough.
         */
        if ((uint32_t)(now - gpsHistory[oldest].Ms) <=
            EVENT_TAG_RETENTION_MS)
        {
            break;
        }

        /*
         * Exclude the oldest slot from the occupied portion.
         * Its bytes remain in RAM but are no longer searched.
         */
        --gpsCount;
    }

    /* Apply the same expiry policy to the RTC history. */
    while (utcCount != 0U)
    {
        /* Find the oldest occupied RTC slot. */
        uint32_t oldest =
            (utcNext + EVENT_TAG_HISTORY_SIZE - utcCount) %
            EVENT_TAG_HISTORY_SIZE;

        /* Stop once the oldest remaining RTC entry is recent enough. */
        if ((uint32_t)(now - utcHistory[oldest].Ms) <=
            EVENT_TAG_RETENTION_MS)
        {
            break;
        }

        /* Logically remove this old RTC observation. */
        --utcCount;
    }
}

/**
 * @brief 
 * Return the number of days in a month.
 */
static uint32_t DaysInMonth(uint32_t year, uint32_t month)
{
    /* Ordinary, non-leap-year month lengths, indexed from zero. */
    static const uint8_t days[] =
    {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    /*
     * month - 1 converts January=1 into array index 0.
     *
     * The logical expression evaluates to 1 only for February
     * in a leap year; otherwise it evaluates to 0.
     */
    return days[month - 1U] +
           (uint32_t)(month == 2U && year % 4U == 0U);
}

// Convert a validated calendar to seconds since 2000-01-01.
static uint8_t ToSeconds(const RTC_DateTime_t *t, uint32_t *seconds)
{
    /* Accumulate complete days preceding the requested date. */
    uint32_t days = 0U;

    /* Loop variables for complete years and months. */
    uint32_t y;
    uint32_t m;

    /*
     * Validate basic ranges before indexing the month-length table.
     *
     * Logical OR short-circuits: when t is NULL, t->Year and the
     * remaining member accesses are not evaluated.
     *
     * Second=60 is deliberately unsupported by this conversion.
     */
    if (t == 0 ||
        t->Year < 2000U ||
        t->Year > 2099U ||
        t->Month < 1U ||
        t->Month > 12U ||
        t->Day < 1U ||
        t->Hour > 23U ||
        t->Minute > 59U ||
        t->Second > 59U)
    {
        return 0U;
    }

    /* Reject dates such as April 31 or February 29 in a non-leap year. */
    if (t->Day > DaysInMonth(t->Year, t->Month))
    {
        return 0U;
    }

    /* Add the days in every complete year since 2000. */
    for (y = 2000U; y < t->Year; ++y)
    {
        /* Conditional operator: leap year contributes 366, otherwise 365. */
        days += (y % 4U == 0U) ? 366U : 365U;
    }

    /* Add complete months preceding the requested month. */
    for (m = 1U; m < t->Month; ++m)
    {
        days += DaysInMonth(t->Year, m);
    }

    /*
     * Add complete days preceding the requested day.
     * Day 1 contributes zero completed days.
     */
    days += t->Day - 1U;

    /*
     * Convert days, hours, and minutes into seconds.
     * '*' here dereferences the output pointer and writes the result.
     */
    *seconds = days * 86400U +
               t->Hour * 3600U +
               t->Minute * 60U +
               t->Second;

    /* Calendar conversion succeeded. */
    return 1U;
}


//Convert seconds since 2000-01-01 back to a calendar.
static uint8_t FromSeconds(uint32_t seconds, RTC_DateTime_t *t)
{
    /* Will hold complete days since the epoch, then remaining days. */
    uint32_t days;

    /* Begin counting from the epoch year. */
    uint32_t y = 2000U;

    /* Begin counting from January. */
    uint32_t m = 1U;

    /*
     * 3155760000 is the number of seconds from
     * 2000-01-01 00:00:00 to 2100-01-01 00:00:00.
     */
    if (seconds >= 3155760000U)
    {
        return 0U;
    }

    /* Integer division removes the partial day's seconds. */
    days = seconds / 86400U;

    /* Remove complete years until 'days' lies inside the current year. */
    while (days >= ((y % 4U == 0U) ? 366U : 365U))
    {
        /* Subtract the length of this complete year. */
        days -= (y % 4U == 0U) ? 366U : 365U;

        /* Advance to the next year. */
        ++y;
    }

    /* Remove complete months until 'days' lies inside the current month. */
    while (days >= DaysInMonth(y, m))
    {
        /* Subtract the current month's length. */
        days -= DaysInMonth(y, m);

        /* Advance to the next month. */
        ++m;
    }

    /* Store the resulting year using the calendar's field width. */
    t->Year = (uint16_t)y;

    /* Store the resulting month, numbered 1..12. */
    t->Month = (uint8_t)m;

    /* Convert zero-based remaining days into a day numbered from 1. */
    t->Day = (uint8_t)(days + 1U);

    /* Complete hours modulo 24 gives the hour within the day. */
    t->Hour = (uint8_t)((seconds / 3600U) % 24U);

    /* Complete minutes modulo 60 gives the minute within the hour. */
    t->Minute = (uint8_t)((seconds / 60U) % 60U);

    /* Remaining seconds modulo 60 gives the second within the minute. */
    t->Second = (uint8_t)(seconds % 60U);

    /* Conversion succeeded. */
    return 1U;
}


// Initialize the history bookkeeping.

void EventTags_Init(void)
{
    /* First GPS write goes into slot zero. */
    gpsNext = 0U;

    /* No GPS observations are currently retained. */
    gpsCount = 0U;

    /* First RTC write goes into slot zero. */
    utcNext = 0U;

    /* No RTC observations are currently retained. */
    utcCount = 0U;
}

void EventTags_RecordGps(uint32_t received_ms,
                         int32_t lat_e7,
                         int32_t lon_e7,
                         uint32_t hacc_mm,
                         uint8_t valid)
{
    /*
     * Point directly to the slot we will fill.
     * '&' obtains its address; p->Member accesses a member through p.
     */
    GpsObservation_t *p = &gpsHistory[gpsNext];

    /* Store the parser's timestamp. */
    p->Ms = received_ms;

    /* Store latitude in its original integer representation. */
    p->Lat = lat_e7;

    /* Store longitude in its original integer representation. */
    p->Lon = lon_e7;

    /* Preserve the receiver's horizontal accuracy estimate. */
    p->Accuracy = hacc_mm;

    /*
     * Accept the position only if the caller reports it valid
     * AND both coordinates are inside geographical limits.
     *
     * Latitude:  -90..+90 degrees.
     * Longitude: -180..+180 degrees.
     *
     * The logical expression produces either zero or one.
     */
    p->Valid = (uint8_t)(
        valid &&
        lat_e7 >= -900000000 &&
        lat_e7 <=  900000000 &&
        lon_e7 >= -1800000000 &&
        lon_e7 <=  1800000000);

    /*
     * Advance the write index.
     * Modulo wraps slot 63 back to slot 0 when capacity is 64.
     */
    gpsNext = (gpsNext + 1U) % EVENT_TAG_HISTORY_SIZE;

    /* Increase occupancy until the buffer reaches capacity. */
    if (gpsCount < EVENT_TAG_HISTORY_SIZE)
    {
        ++gpsCount;
    }

    /* When already full, occupancy stays unchanged after overwriting. */
}

/*
 * Append an RTC observation.
 *
 * Invalid observations are retained as well, so a validity loss
 * cannot be hidden by selecting an earlier valid RTC observation.
 */
void EventTags_RecordUtc(uint32_t captured_ms,
                         const RTC_DateTime_t *utc,
                         uint8_t valid)
{
    /*
     * Periodically expire both histories.
     * This continues removing old GPS entries even if GPS stops updating.
     */
    Expire(captured_ms);

    /* Point to the next RTC slot to fill. */
    UtcObservation_t *p = &utcHistory[utcNext];

    /* Store the monotonic timestamp associated with the RTC read. */
    p->Ms = captured_ms;

    /* Provide a deterministic value even if conversion is not performed. */
    p->Seconds2000 = 0U;

    /*
     * Convert only when the caller reports valid UTC.
     *
     * '&&' short-circuits: ToSeconds is not called when valid is zero.
     * If conversion rejects the calendar, this observation becomes invalid.
     */
    p->Valid = (uint8_t)(
        valid && ToSeconds(utc, &p->Seconds2000));

    /* Advance and wrap the write index. */
    utcNext = (utcNext + 1U) % EVENT_TAG_HISTORY_SIZE;

    /* Grow occupancy only until capacity is reached. */
    if (utcCount < EVENT_TAG_HISTORY_SIZE)
    {
        ++utcCount;
    }
}


/*
 * Find suitable preceding GPS and RTC observations for at_ms.
 *
 * Example:
 *   now_ms          = 10500
 *   at_ms           = 10000
 *   observation.Ms  =  9800
 *
 *   eventAge        = 500
 *   observationAge  = 700
 *   source age at event = 700 - 500 = 200 ms
 */
void EventTags_Get(uint32_t at_ms,
                   uint32_t now_ms,
                   EventTag_t *out)
{
    /* How far the requested timestamp lies behind now_ms. */
    uint32_t eventAge;

    /* How far a candidate observation lies behind now_ms. */
    uint32_t observationAge;

    /* Number of observations examined during a search. */
    uint32_t i;

    /* Physical array index of the observation being examined. */
    uint32_t index;

    /* A missing destination cannot receive a result. */
    if (out == 0)
    {
        return;
    }

    /* Remove observations that are outside the retention interval. */
    Expire(now_ms);

    /*
     * Clear this one output tag.
     *
     * 'sizeof *out' is the size of EventTag_t, not the pointer size.
     * This happens per tag request, not per UART byte.
     */
    memset(out, 0, sizeof *out);

    /* Preserve the exact monotonic timestamp requested by the caller. */
    out->AtMs = at_ms;

    /* Unknown ages use a sentinel instead of looking like fresh data. */
    out->UtcSourceAgeMs = UINT32_MAX;
    out->GpsAgeMs = UINT32_MAX;

    /* Default to missing history until a preceding observation is found. */
    out->UtcStatus = TAG_NO_HISTORY;
    out->PositionStatus = TAG_NO_HISTORY;

    /*
     * Unsigned subtraction handles a normal SysTick counter rollover.
     * Both timestamps must belong to the same continuous running session.
     */
    eventAge = (uint32_t)(now_ms - at_ms);

    /*
     * Reject timestamps outside the retained interval.
     * A timestamp slightly in the future also produces a large unsigned
     * age and is rejected.
     */
    if (eventAge > EVENT_TAG_RETENTION_MS)
    {
        return;
    }

    /* ---------- Search GPS history, newest to oldest. ---------- */

    for (i = 0U; i < gpsCount; ++i)
    {
        /*
         * gpsNext - 1 is the newest entry.
         * Subtracting i moves toward older entries.
         * Capacity and modulo handle crossing index zero.
         */
        index =
            (gpsNext + EVENT_TAG_HISTORY_SIZE - 1U - i) %
            EVENT_TAG_HISTORY_SIZE;

        /* Calculate this observation's age relative to now_ms. */
        observationAge =
            (uint32_t)(now_ms - gpsHistory[index].Ms);

        /*
         * Skip an observation if:
         *   - it is outside retained history; or
         *   - it is newer than the requested timestamp.
         *
         * A smaller age means a more recent timestamp.
         */
        if (observationAge > EVENT_TAG_RETENTION_MS ||
            observationAge < eventAge)
        {
            continue;
        }

        /*
         * This is the newest retained GPS observation at or before at_ms.
         * Calculate how old it was at the event timestamp.
         */
        out->GpsAgeMs = observationAge - eventAge;

        /* First preserve an explicitly invalid source state. */
        if (gpsHistory[index].Valid == 0U)
        {
            out->PositionStatus = TAG_SOURCE_INVALID;
        }
        /* Otherwise reject a fix that was already too old at the event. */
        else if (out->GpsAgeMs > EVENT_TAG_GPS_MAX_AGE_MS)
        {
            out->PositionStatus = TAG_STALE;
        }
        else
        {
            /* Copy the selected position without interpolation. */
            out->LatitudeE7 = gpsHistory[index].Lat;
            out->LongitudeE7 = gpsHistory[index].Lon;

            /* Preserve its accompanying accuracy estimate. */
            out->HorizontalAccuracyMm = gpsHistory[index].Accuracy;

            /* Mark the copied position usable under this policy. */
            out->PositionValid = 1U;
            out->PositionStatus = TAG_OK;
        }

        /*
         * Stop even when this preceding observation is invalid.
         *
         * Searching farther back for a valid fix would hide the newer
         * invalid state.
         */
        break;
    }

    /* ---------- Search RTC history, newest to oldest. ---------- */

    for (i = 0U; i < utcCount; ++i)
    {
        /* Select the next RTC observation, beginning with the newest. */
        index =
            (utcNext + EVENT_TAG_HISTORY_SIZE - 1U - i) %
            EVENT_TAG_HISTORY_SIZE;

        /* Calculate its age relative to now_ms. */
        observationAge =
            (uint32_t)(now_ms - utcHistory[index].Ms);

        /* Exclude expired observations and observations after at_ms. */
        if (observationAge > EVENT_TAG_RETENTION_MS ||
            observationAge < eventAge)
        {
            continue;
        }

        /* Calculate the elapsed interval from this RTC anchor to at_ms. */
        out->UtcSourceAgeMs = observationAge - eventAge;

        /* An invalid preceding RTC observation makes this tag invalid. */
        if (utcHistory[index].Valid == 0U)
        {
            out->UtcStatus = TAG_SOURCE_INVALID;
        }
        /* A valid observation can still be too old for this policy. */
        else if (out->UtcSourceAgeMs > EVENT_TAG_UTC_MAX_AGE_MS)
        {
            out->UtcStatus = TAG_STALE;
        }
        else
        {
            /*
             * Project the anchor forward by complete elapsed seconds.
             *
             * Integer division by 1000 discards fractional milliseconds.
             * Because the RTC anchor has no fractional phase, this is
             * a coarse UTC estimate, not subsecond synchronization.
             */
            uint32_t seconds =
                utcHistory[index].Seconds2000 +
                out->UtcSourceAgeMs / 1000U;

            /*
             * Convert back to a calendar.
             * Its return value directly becomes the UTC-valid flag.
             */
            out->UtcValid = FromSeconds(seconds, &out->Utc);

            /* Report conversion success or an unsupported resulting date. */
            out->UtcStatus =
                out->UtcValid ? TAG_OK : TAG_SOURCE_INVALID;
        }

        /* Do not fall back past this preceding RTC observation. */
        break;
    }
}


//Build one completed event record with three independent tags.
void EventTags_Build(const DrivingEvent_t *event,
                     uint32_t now_ms,
                     TaggedDrivingEvent_t *out)
{
    /* Both the source event and destination record must exist. */
    if (event == 0 || out == 0)
    {
        return;
    }

    /* Initialize the complete output record before filling it. */
    memset(out, 0, sizeof *out);

    /* Identify this version of the record layout. */
    out->FormatVersion = 1U;

    /*
     * Copy the original event by value.
     *
     * This preserves sequence, timestamps, speeds, acceleration,
     * termination reason, and truncation status.
     */
    out->Event = *event;

    /* Find UTC/location corresponding to the estimated event start. */
    EventTags_Get(event->StartMs, now_ms, &out->Start);

    /* Find UTC/location corresponding to detector confirmation. */
    EventTags_Get(event->ConfirmedMs, now_ms, &out->Confirmed);

    /* Find UTC/location corresponding to the estimated event end. */
    EventTags_Get(event->EndMs, now_ms, &out->End);
}

