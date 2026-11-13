#ifndef EVENT_TAGS_H
#define EVENT_TAGS_H

#include <stdint.h>
#include "driving_events.h"
#include "rtc_gps.h"

//Max number of observations stored for each source : 64 GPS observations and 64 RTC observations
#define EVENT_TAG_HISTORY_SIZE 64U

//Max age of retained history relative to the current time
#define EVENT_TAG_RETENTION_MS 60000U

// A GPS observation may precede the requested event timestamp by
// at most 2500 ms before its position is considered stale.
#define EVENT_TAG_GPS_MAX_AGE_MS      2500U

//The main application should record an RTC observation every second
//and whenever RTC synchronization validity changes.
#define EVENT_TAG_UTC_MAX_AGE_MS      1500U

//Explains whether a source could be used for a requested timestamp.
typedef enum
{
    TAG_OK = 0,         /* A valid, sufficiently recent observation exists. */
    TAG_NO_HISTORY,     /* No suitable preceding observation was retained. */
    TAG_STALE,          /* A preceding observation exists but is too old. */
    TAG_SOURCE_INVALID  /* The preceding observation reports invalid data. */

} EventTagStatus_t;


//UTC and location information associated with ONE monotonic timestamp.
typedef struct
{
    /* Original event/capture timestamp in SysTick milliseconds. */
    uint32_t AtMs;

    /* Estimated whole-second UTC at AtMs. Use only when UtcValid is 1. */
    RTC_DateTime_t Utc;

    /*
     * Milliseconds between the preceding RTC observation and AtMs.
     * UINT32_MAX means no matching RTC observation was found.
     *
     * This is observation age, NOT an estimate of UTC accuracy.
     */
    uint32_t UtcSourceAgeMs;

    /* 1 = usable UTC estimate; 0 = UTC unavailable or invalid. */
    uint8_t UtcValid;

    /* Reason associated with UtcValid. */
    EventTagStatus_t UtcStatus;

    /* Latitude in degrees multiplied by 10^7; signed for north/south. */
    int32_t LatitudeE7;

    /* Longitude in degrees multiplied by 10^7; signed for east/west. */
    int32_t LongitudeE7;

    /* Receiver-provided horizontal accuracy estimate in millimetres. */
    uint32_t HorizontalAccuracyMm;

    /*
     * Milliseconds between the selected GPS observation and AtMs.
     * UINT32_MAX means no matching GPS observation was found.
     *
     * Uses the parser's timestamp, not a proven physical measurement time.
     */
    uint32_t GpsAgeMs;

    /* 1 = usable position; 0 = missing, stale, or invalid position. */
    uint8_t PositionValid;

    /* Reason associated with PositionValid. */
    EventTagStatus_t PositionStatus;

} EventTag_t;


// Completed event plus its three independent tags.
typedef struct
{
    /* Record-layout version for future explicit serialization. */
    uint32_t FormatVersion;

    /* Full original detector record, including EndReason and Truncated. */
    DrivingEvent_t Event;

    /* UTC/location associated with Event.StartMs. */
    EventTag_t Start;

    /* UTC/location associated with Event.ConfirmedMs. */
    EventTag_t Confirmed;

    /* UTC/location associated with Event.EndMs. */
    EventTag_t End;

} TaggedDrivingEvent_t;

/**
 * @brief Initialize once during startup.
 * Discards all retained observations.
 */
void EventTags_Init(void);

/**
 * @brief 
 * Record a newly decoded GPS PVT observation.
 * Call in chronological observation order, from the main loop.
 * @param received_ms parser's monotonic timestamp for this observation.
 * @param lat_e7 latitude in degrees × 10^7.
 * @param lon_e7 longitude in degrees × 10^7.
 * @param hacc_mm receiver's horizontal accuracy estimate.
 * @param valid whether this observation contains a usable position.
 */
void EventTags_RecordGps(uint32_t received_ms,
                         int32_t lat_e7,
                         int32_t lon_e7,
                         uint32_t hacc_mm,
                         uint8_t valid);

/**
 * @brief 
 * Record a calendar snapshot read through your existing RTC library.
 * Record approximately once per second and on validity transitions.
 * Continue servicing this even when GPS is disconnected
 * @param captured_ms monotonic timestamp associated with the calendar read.
 * @param utc  pointer to the calendar snapshot.
 * @param valid whether the RTC snapshot represents usable UTC.
 * 
 * @return * void 
 */
void EventTags_RecordUtc(uint32_t captured_ms,
                         const RTC_DateTime_t *utc,
                         uint8_t valid);

/**
 * @brief 
 * Look up UTC/location for a requested timestamp.
 * @param at_ms event/capture timestamp we want to annotate.
 * @param now_ms current monotonic time, used to enforce history retention.
 * @param out destination tag.
 */
void EventTags_Get(uint32_t at_ms,
                   uint32_t now_ms,
                   EventTag_t *out);
/**
 * @brief 
 * Copy an original completed event and annotate its three timestamps.
 * @param event 
 * @param now_ms 
 * @param out 
 */
void EventTags_Build(const DrivingEvent_t *event,
                    uint32_t now_ms,
                    TaggedDrivingEvent_t *out);

#endif  /* EVENT_TAGS_H */