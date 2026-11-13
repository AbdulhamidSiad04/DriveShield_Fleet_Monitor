#ifndef DRIVING_EVENTS_H
#define DRIVING_EVENTS_H

#include <stdint.h>

/* Prototype policy values, not vehicle-validated standards. */
#define DRIVING_WINDOW_MS             1000U
#define DRIVING_MAX_WINDOW_MS         1500U
#define DRIVING_MIN_INTERVAL_MS         50U
#define DRIVING_MAX_INTERVAL_MS        500U
#define DRIVING_MAX_AGE_MS             500U
#define DRIVING_RELEASE_MS            500U
#define DRIVING_ACCEL_KMH_S           15.0f
#define DRIVING_BRAKE_KMH_S           17.0f
#define DRIVING_RELEASE_FRACTION       0.5f
#define DRIVING_MIN_WINDOW_SAMPLES       4U
#define DRIVING_MIN_SUPPORT_STEPS        2U
#define DRIVING_HISTORY_CAPACITY        32U
#define DRIVING_EVENT_CAPACITY           8U

typedef enum {
    DRIVING_CANDIDATE_NONE = 0,
    DRIVING_CANDIDATE_ACCELERATION,
    DRIVING_CANDIDATE_BRAKING
} DrivingCandidate_t;

typedef enum {
    DRIVING_END_NORMAL = 0,
    DRIVING_END_REVERSAL,
    DRIVING_END_DATA_GAP,
    DRIVING_END_SEQUENCE_LOSS,
    DRIVING_END_BAD_TIMING,
    DRIVING_END_STALE_SAMPLE,
    DRIVING_END_HISTORY_OVERFLOW
} DrivingEventEnd_t;

/* A finalized event. All timestamps are monotonic SysTick milliseconds,
 * NOT UTC. Sequence is unique only within this detector initialization.
 * Start/end are algorithm estimates, not physical brake-pedal timestamps.
 * Add a device/session ID and valid RTC time at the later records layer. */
typedef struct {
    uint32_t Sequence;
    DrivingCandidate_t Type;
    uint32_t StartMs;
    uint32_t ConfirmedMs;
    uint32_t EndMs;
    uint32_t DurationMs;
    uint32_t StartSpeedKmh;
    uint32_t EndSpeedKmh;
    float SpeedChangeKmh;
    float PeakEstimatedAccelerationMps2; /* Signed WINDOW slope, not raw peak. */
    DrivingEventEnd_t EndReason;
    uint8_t Truncated;
} DrivingEvent_t;

typedef struct {
    /* Existing debug fields remain source-compatible. */
    uint32_t SamplesProcessed, Calculations, RejectedPairs;
    uint32_t AccelerationCandidatePairs, BrakingCandidatePairs;
    uint32_t LastIntervalMs;
    float SpeedChangeKmhPerSec, AccelerationMps2;
    uint8_t CalculationValid;
    DrivingCandidate_t Candidate; /* Pairwise diagnostic ONLY. */

    /* Both estimators use the same retained observations. */
    float WindowSlopeKmhPerSec;
    float WindowDeltaKmhPerSec;
    uint32_t WindowSpanMs, WindowSamples;
    uint8_t WindowValid;
    DrivingCandidate_t WindowCandidate;

    DrivingCandidate_t ActiveEvent;
    uint32_t AccelerationEvents, BrakingEvents; /* Confirmed manoeuvres. */
    uint32_t EventsFinalized, EventQueueDrops;
    uint32_t StaleSamples, SequenceBreaks, HistoryOverflows;
} DrivingEventsStats_t;

extern volatile DrivingEventsStats_t drivingEventsStats;

/* Startup only: clears history, statistics AND undelivered event records. */
void DrivingEvents_Init(void);

/* Main-loop only; consumes at most one sample. No waits, UART or SD writes. */
void DrivingEvents_Update(void);

/* Main-loop only, single consumer. Returns 1 and removes oldest event,
 * or returns 0 when empty/argument is NULL. Debug must not compete with
 * the future delivery/storage module for these records. */
uint8_t DrivingEvents_PopEvent(DrivingEvent_t *event);

#endif
