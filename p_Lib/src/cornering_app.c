#include "stm32g0b1xx.h"
#include "cornering_app.h"
#include "cornering_port.h"
#include "cornering_config.h"
#include "cornering.h"
#include "record_queue.h"
#include "obd2.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include <string.h>
#include <stdio.h>
volatile CornerAppDebug cornerAppDebug;
static ImuAcquisition imu;
static CornerDetector detector;
static TaggedCornerEvent pending;
static uint8_t havePending, initialized;
static uint32_t lastCall, lastArrival, lastStatus;
static OBD2_SpeedSample_t speeds[16];
static unsigned speedHead, speedCount;
#if DRIVESHIELD_BENCH
static volatile uint8_t command[4][8], head, tail, stopPending, stopFrame[8];
#endif
#if CORNER_CAPTURE_RAW && DRIVESHIELD_BENCH
static ImuSample capture[64];
static uint8_t capturePhase[64];
static unsigned captureHead, captureTail;
static char line[140];
static size_t lineLength, lineOffset;
/* Capture has its own bounded queue. UART congestion drops capture only; it
 * never delays acquisition or mixes raw samples into the durable event archive. */
static void Capture(const ImuSample *s, uint8_t phase)
{
    unsigned next = (captureHead + 1U) % 64U;
    if (next == captureTail)
        ++cornerAppDebug.CaptureDrops;
    else
    {
        capture[captureHead] = *s;
        capturePhase[captureHead] = phase;
        captureHead = next;
    }
}
/* At most 16 nonblocking byte attempts per cooperative pass. Prefix lets a PC
 * separate these CSV rows from existing status messages on the same UART. */
static void DrainCapture(void)
{
    if (lineOffset == lineLength && captureTail != captureHead)
    {
        const ImuSample *s = &capture[captureTail];
        int n = snprintf(line, sizeof line, "IMU,%lu,%lu,%ld,%ld,%ld,%ld,%ld,%ld,%u,%u,%u\r\n",
                         (unsigned long)s->AtMs, (unsigned long)s->Sequence, (long)s->A[0],
                         (long)s->A[1], (long)s->A[2], (long)s->G[0], (long)s->G[1], (long)s->G[2],
                         s->Valid, s->Saturated, capturePhase[captureTail]);
        captureTail = (captureTail + 1U) % 64U;
        lineOffset = 0;
        lineLength = n > 0 && (size_t)n < sizeof line ? (size_t)n : 0;
    }
    for (unsigned i = 0; i < 16 && lineOffset < lineLength; i++)
    {
        if (!UART_TryTxByte(USART2, (uint8_t)line[lineOffset]))
            break;
        ++lineOffset;
    }
}
#endif
/* Retain historical speed so an older FIFO sample never gets a future OBD value. */
static void ObserveSpeed(void)
{
    OBD2_SpeedSample_t s;
    OBD2_GetSpeedSample(&s);
    if (!speedCount || s.Sequence != speeds[(speedHead + 15U) % 16U].Sequence)
    {
        speeds[speedHead] = s;
        speedHead = (speedHead + 1U) % 16U;
        if (speedCount < 16)
            ++speedCount;
    }
}
/* Unsigned half-range comparison works across the 49.7-day millisecond wrap. */
static OBD2_SpeedSample_t SpeedAt(uint32_t when)
{
    OBD2_SpeedSample_t empty = {0};
    for (unsigned i = 0; i < speedCount; i++)
    {
        OBD2_SpeedSample_t s = speeds[(speedHead + 15U - i) % 16U];
        if (when - s.ReceivedMs < 0x80000000U)
            return s;
    }
    return empty;
}
/* Tag three independently observed times; missing history remains explicitly
 * invalid. Preserve one pending event during queue pressure and count overflow. */
static void Complete(const CornerEvent *e, uint32_t now)
{
    TaggedCornerEvent t;
    memset(&t, 0, sizeof t);
    t.Event = *e;
    EventTags_Get(e->StartMs, now, &t.Start);
    EventTags_Get(e->ConfirmedMs, now, &t.Confirmed);
    EventTags_Get(e->EndMs, now, &t.End);
    cornerAppDebug.LastEvent = t;
    ++cornerAppDebug.Events;
    if (havePending)
        ++cornerAppDebug.EventDrops;
    else
    {
        pending = t;
        havePending = 1;
    }
}
/* Production builds do not accept simulation control. Bench STOP has a dedicated
 * slot so a full normal-command ring cannot prevent a valid stop request. */
void CornerApp_OnCanISR(const uint8_t *p, uint8_t n)
{
#if DRIVESHIELD_BENCH
    if (!initialized || n != 8)
        return;
    if (p[0] != 0xd5 || p[1] != 1 || p[2] > 4 || p[5] || p[6] || Rig_Check(p, 7) != p[7])
    {
        ++cornerAppDebug.CommandDrops;
        return;
    }
    if (!p[2])
    {
        for (unsigned i = 0; i < 8; i++)
            stopFrame[i] = p[i];
        stopPending = 1;
        return;
    }
    uint8_t next = (uint8_t)((head + 1U) % 4U);
    if (next == tail)
    {
        ++cornerAppDebug.CommandDrops;
        return;
    }
    for (unsigned i = 0; i < 8; i++)
        command[head][i] = p[i];
    __DMB();
    head = next;
#else
    (void)p;
    (void)n;
#endif
}
/* Startup only: establish protocol state without waiting for a sensor to appear. */
void CornerApp_Init(uint32_t now)
{
    CornerPort_Init();
    CornerConfig c = Corner_Default(DRIVESHIELD_BENCH);
    c.DirectionValidated = CORNER_DIRECTION_VALIDATED;
    (void)Corner_Init(&detector, &c);
    ImuConfig config = {
        CornerPort_Transfer, CornerPort_Abort, 0, {CORNER_MAP_X, CORNER_MAP_Y, CORNER_MAP_Z}};
    if (!Imu_Init(&imu, &config, now))
        imu.Health.State = IMU_FAULT;
    lastCall = lastArrival = lastStatus = now;
    initialized = 1;
}
/* One command and at most one sensor sample per pass; no peripheral waits. */
void CornerApp_Update(uint32_t now)
{
    if (!initialized)
        return;
    uint32_t gap = now - lastCall;
    lastCall = now;
    if (gap > cornerAppDebug.MaxServiceGapMs)
        cornerAppDebug.MaxServiceGapMs = gap;
    ObserveSpeed();
    ServoRig rig;
    CornerPort_RigSnapshot(&rig);
#if DRIVESHIELD_BENCH
    uint8_t frame[8], have = 0;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (stopPending)
    {
        for (unsigned i = 0; i < 8; i++)
            frame[i] = stopFrame[i];
        stopPending = 0;
        tail = head;
        have = 1;
    }
    else if (tail != head)
    {
        for (unsigned i = 0; i < 8; i++)
            frame[i] = command[tail][i];
        tail = (uint8_t)((tail + 1U) % 4U);
        have = 1;
    }
    __set_PRIMASK(mask);
    if (have)
    {
        if (CornerPort_Command(frame, imu.Health.State == IMU_VALID))
            ++cornerAppDebug.CommandsAccepted;
        else
            ++cornerAppDebug.CommandsRejected;
        CornerPort_RigSnapshot(&rig);
    }
#endif
    OBD2_SpeedSample_t speed = SpeedAt(now);
    uint8_t stationary =
        (uint8_t)(!detector.Active && (DRIVESHIELD_BENCH ? rig.Phase == RIG_IDLE
                                                         : (speed.Valid && speed.SpeedKmh == 0 &&
                                                            now - speed.ReceivedMs <= 500)));
    ImuSample sample;
    CornerEvent event;
    if (Imu_Update(&imu, now, stationary, &sample))
    {
        lastArrival = now;
        speed = SpeedAt(sample.AtMs);
        CornerSample s = {0};
        s.AtMs = sample.AtMs;
        s.Sequence = sample.Sequence;
        s.LateralMg = sample.A[1];
        s.YawMdps = sample.G[2];
        s.Valid = s.Calibrated = sample.Valid;
        s.Saturated = sample.Saturated;
        s.SpeedKmh = speed.SpeedKmh;
        s.SpeedValid = speed.Valid;
        s.SpeedAgeMs = sample.AtMs - speed.ReceivedMs;
        s.Origin = DRIVESHIELD_BENCH ? CORNER_BENCH : CORNER_VEHICLE;
        /* Rig positioning/return are setup movements, not the measured sweep. */
        if (DRIVESHIELD_BENCH && rig.Phase != RIG_SWEEP && rig.Phase != RIG_HOLD)
            s.Valid = 0;
        if (Corner_Push(&detector, &s, &event))
            Complete(&event, now);
#if CORNER_CAPTURE_RAW && DRIVESHIELD_BENCH
        Capture(&sample, (uint8_t)rig.Phase);
#endif
    }
    /* Do not expire a stream merely because FIFO samples are older than arrival.
     * Once no pair arrives for 100ms, expire relative to its own estimated clock. */
    if (now - lastArrival > 100 && (Imu_IsDrained(&imu) || imu.Health.State == IMU_FAULT) &&
        Corner_Expire(&detector, detector.LastMs + (now - lastArrival), &event))
        Complete(&event, now);
    RecordQueueStats_t q;
    RecordQueue_GetStats(&q);
    if (havePending && q.Accepting && q.Depth < RECORD_QUEUE_CAPACITY)
    {
        if (RecordQueue_PushCorner(&pending, now))
        {
            havePending = 0;
            ++cornerAppDebug.Queued;
        }
    }
    cornerAppDebug.Pending = havePending;
    cornerAppDebug.Imu = imu.Health;
    cornerAppDebug.RigPhase = rig.Phase;
    cornerAppDebug.SweepId = rig.SweepId;
#if DRIVESHIELD_BENCH
    /* Best-effort status, 4Hz maximum. Loss is visible from repeated status; it does
     * not retry in a tight loop or compete with ECU queries for every TX slot. */
    if (now - lastStatus >= 250)
    {
        lastStatus = now;
        CAN_Frame_t f = {0};
        f.Identifier = CORNER_CAN_STATUS;
        f.DLC = 8;
        f.Data[0] = 1;
        f.Data[1] = (uint8_t)rig.SweepId;
        f.Data[2] = (uint8_t)(rig.SweepId >> 8);
        f.Data[3] = (uint8_t)rig.Phase;
        f.Data[4] = (uint8_t)imu.Health.State;
        f.Data[5] = (uint8_t)cornerAppDebug.Events;
        f.Data[6] = (uint8_t)rig.Stopped;
        f.Data[7] = Rig_Check(f.Data, 7);
        (void)FDCAN_Transmit(&f);
    }
#endif
#if CORNER_CAPTURE_RAW && DRIVESHIELD_BENCH
    DrainCapture();
#endif
}
