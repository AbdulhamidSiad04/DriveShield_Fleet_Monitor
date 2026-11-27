#ifndef CORNERING_H
#define CORNERING_H
#include <stdint.h>
/* All units and serialized values are explicit. No target headers or globals. */
enum
{
    CORNER_VEHICLE = 0,
    CORNER_BENCH = 1,
    CORNER_INJECTED = 2
};
enum
{
    CORNER_NORMAL = 0,
    CORNER_REVERSAL = 1,
    CORNER_GAP = 2,
    CORNER_INVALID = 3,
    CORNER_LIMIT = 4
};
enum
{
    CORNER_UNKNOWN = 0,
    CORNER_RIGHT = 1,
    CORNER_LEFT = 2
};
enum
{
    CORNER_Q_PLAUSIBILITY = 1,
    CORNER_Q_SPEED_UNKNOWN = 2
};
/* Keep fields uint32_t/int32_t: encoding uses the field list, never struct bytes. */
typedef struct
{
    uint32_t Sequence, StartMs, ConfirmedMs, EndMs, DurationMs, QualifiedMs;
    int32_t PeakLateralMg, PeakYawMdps;
    uint32_t SpeedKmh, SpeedValid, Direction, EndReason, Truncated;
    uint32_t Origin, ParameterSet, CalibrationValid, Quality;
} CornerEvent;
typedef struct
{
    uint32_t AtMs, Sequence, SpeedKmh, SpeedAgeMs;
    int32_t LateralMg, YawMdps;
    uint8_t Valid, Calibrated, Saturated, SpeedValid, Origin;
} CornerSample;
typedef struct
{
    uint32_t Id, EntryMg, ReleaseMg, YawFloorMdps, ConfirmMs, ReleaseMs;
    uint32_t MaxGapMs, MaxDurationMs, MinSpeedKmh, MaxSpeedAgeMs;
    uint8_t RequireSpeed, RequireSign, DirectionValidated, FilterShift;
} CornerConfig;
typedef struct
{
    CornerConfig Config;
    CornerEvent Event;
    uint32_t LastMs, LastSequence, LastGoodMs, QualifiedMs, NextSequence;
    int64_t LateralQ8, YawQ8, SumLateral, SumExpected;
    uint32_t MeanCount;
    uint8_t HaveSample, Active, Confirmed, PreviousQualifies, FilterReady;
    int8_t Sign;
} CornerDetector;
/* Defaults are provisional policy. Bench mode disables vehicle speed/sign gates. */
CornerConfig Corner_Default(uint8_t bench);
/* Returns 0 for unsafe configuration. Call only at stream start, not per sample. */
int Corner_Init(CornerDetector *d, const CornerConfig *config);
/* One chronological sample in; at most one finalized event out. No I/O/allocation.
 * Samples must be separated by less than 2^31 ms. Arrival batching is irrelevant. */
int Corner_Push(CornerDetector *d, const CornerSample *sample, CornerEvent *out);
/* Main-loop silence timeout. Call AFTER draining older FIFO samples; never between
 * chunks of one retained batch. Last valid sample is the end time of a gap event. */
int Corner_Expire(CornerDetector *d, uint32_t nowMs, CornerEvent *out);
#endif
