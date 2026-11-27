#ifndef IMU_ACQUISITION_H
#define IMU_ACQUISITION_H
#include <stdint.h>
/* Bus calls repeat identical arguments until completion: 0 busy, 1 success,
 * -1 error. A bus implementation must enforce deadlines and release ownership. */
typedef int (*ImuTransfer)(void *, uint8_t reg, uint8_t *, uint8_t length, uint8_t write,
                           uint32_t now);
typedef void (*ImuAbort)(void *);
typedef struct
{
    uint32_t AtMs, Sequence;
    int32_t A[3], G[3];
    uint8_t Valid, Saturated;
} ImuSample;
enum
{
    IMU_STARTING,
    IMU_CALIBRATING,
    IMU_VALID,
    IMU_FAULT
};
typedef struct
{
    uint32_t State, Samples, BusErrors, Overruns, PairErrors, FifoHighWater, CalibrationRetries;
    uint32_t CalibrationTimeouts, MaxSampleGapMs;
    int32_t BiasG[3], OffsetA[2];
} ImuHealth;
typedef struct
{
    ImuTransfer Transfer;
    ImuAbort Abort;
    void *Context;
    /* Body axis i = sign(Map[i]) * chip axis abs(Map[i])-1. Must be a rotation.
     * +X forward,+Y left,+Z up by default; validate actual mount before driving. */
    int8_t Map[3];
} ImuConfig;
typedef struct
{
    ImuConfig Config;
    ImuHealth Health;
    uint8_t Phase, Index, Buffer[8], BusActive, HaveG, HaveA;
    uint8_t CounterG, CounterA, HaveCounter, LastCounter, ClockValid, WasStationary, EmptyConfirmed;
    uint32_t Deadline, PollAt, Remaining, Sequence, SampleMs, Fraction, WindowAt, CalibrationAt;
    uint32_t CalCount, LastSampleMs, LastArrivalMs;
    int32_t RawA[3], RawG[3], MinA[3], MaxA[3], MinG[3], MaxG[3];
    int64_t SumA[3], SumG[3];
} ImuAcquisition;
/* Caller owns instance; no globals/interrupt dependence in sensor protocol. */
int Imu_Init(ImuAcquisition *, const ImuConfig *, uint32_t now);
/* Advances at most one bus operation and yields at most one paired sample.
 * stationary must include fresh zero vehicle speed (or idle servo in bench mode).
 * Calibrate only when no event is active. Errors reset sample continuity. */
int Imu_Update(ImuAcquisition *, uint32_t now, uint8_t stationary, ImuSample *out);
/* True only after a status read proves the FIFO empty; protects delayed batches. */
int Imu_IsDrained(const ImuAcquisition *);
#endif
