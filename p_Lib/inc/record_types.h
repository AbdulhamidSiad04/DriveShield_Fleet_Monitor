#ifndef RECORD_TYPES_H
#define RECORD_TYPES_H

#include <stdint.h>
#include "rtc_gps.h"
#include "boot_counter.h"
#include "event_tags.h"
#include "cornering.h"

/* Cornering has distinct physical units; longitudinal fields stay unchanged. */
typedef struct { CornerEvent Event; EventTag_t Start,Confirmed,End; } TaggedCornerEvent;

/*
 * One telemetry capture.
 *
 * Same fields as your current main.c definition.
 * Moving the definition does not change how records are captured.
 */
typedef struct
{
    uint32_t Sequence;        /* Telemetry sequence within this run. */
    uint32_t CapturedMs;      /* Monotonic capture timestamp. */

    RTC_DateTime_t Utc;       /* Estimated whole-second UTC. */
    uint8_t UtcValid;         /* Check before using Utc. */

    uint32_t EngineRPM;       /* Latest received engine speed. */
    uint32_t SpeedKmh;        /* Latest received vehicle speed. */
    uint8_t EngineLoadPct;    /* Latest received engine load. */
    int16_t CoolantTempC;     /* Latest received coolant temperature. */

    int32_t LatitudeE7;       /* Latitude in degrees multiplied by 10^7. */
    int32_t LongitudeE7;      /* Longitude in degrees multiplied by 10^7. */

    uint32_t HorizontalAccuracyMm; /* Receiver's accuracy estimate. */
    uint32_t GpsAgeMs;             /* GPS observation age at capture. */
    uint8_t PositionValid;        /* Check before using coordinates. */

} TelemetryRecord_t;


/* Identifies which payload is present in an outgoing record. */
typedef enum
{
    RECORD_TYPE_TELEMETRY = 0,
    RECORD_TYPE_DRIVING_EVENT,
    RECORD_TYPE_CORNERING = 2

} RecordType_t;


/*
 * One outgoing record.
 *
 * A union reserves enough space for its largest member.
 * It does not allocate separate storage for both payloads.
 *
 * Always inspect Type before accessing Payload.
 */
typedef struct
{
    /*
     * Sequence assigned by the outgoing queue.
     *
     * Separate from telemetry/event sequence numbers.
     * Useful for checking which queue entry a completion refers to.
     * This is not a globally unique MQTT/backend identifier.
     */
    uint32_t QueueSequence;

    /* Assigned once; retain unchanged during retries and future SD replay. */
    BootIdentity_t Identity;

    /* Monotonic time when the application submitted this record. */
    uint32_t EnqueuedMs;

    /* Selects the active member of Payload. */
    RecordType_t Type;

    union
    {
        TelemetryRecord_t Telemetry;
        TaggedDrivingEvent_t DrivingEvent;
        TaggedCornerEvent Cornering;

    } Payload;

} OutgoingRecord_t;

#endif /* RECORD_TYPES_H */