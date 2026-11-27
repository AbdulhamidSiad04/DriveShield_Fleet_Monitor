#include "imu_acquisition.h"
#include <string.h>
#include <limits.h>
/* Verified register settings: 104 Hz, +/-16g, +/-500dps, BDU+increment,
 * uncompressed accel+gyro FIFO, 16 words watermark, continuous mode.
 * A pair uses TWO FIFO words; the watermark is not 16 paired samples. */
static const uint8_t Registers[] = {0x12, 0x10, 0x11, 0x07, 0x08, 0x09, 0x0a};
static const uint8_t Values[] = {0x44, 0x44, 0x44, 16, 0, 0x44, 6};
enum
{
    WAIT_POWER,
    WHO,
    RESET,
    RESET_WAIT,
    RESET_CHECK,
    WRITE_CONFIG,
    READ_CONFIG,
    SETTLE,
    BYPASS,
    CONTINUOUS,
    STATUS,
    WORD,
    FAULT_WAIT
};
/* Clear one stationary window, keeping previously committed calibration intact. */
static void Window(ImuAcquisition *s, uint32_t now)
{
    s->CalCount = 0;
    s->WindowAt = now;
    memset(s->SumA, 0, sizeof s->SumA);
    memset(s->SumG, 0, sizeof s->SumG);
    for (unsigned i = 0; i < 3; i++)
    {
        s->MinA[i] = s->MinG[i] = INT32_MAX;
        s->MaxA[i] = s->MaxG[i] = INT32_MIN;
    }
}
/* Report loss and restart from WHO_AM_I after backoff. No uncertain retry continues
 * an old FIFO stream. The main application must not wait for recovery. */
static void Fault(ImuAcquisition *s, uint32_t now)
{
    if (s->Config.Abort)
        s->Config.Abort(s->Config.Context);
    s->EmptyConfirmed = 0;
    s->WasStationary = 0;
    s->BusActive = 0;
    s->HaveG = s->HaveA = s->HaveCounter = s->ClockValid = 0;
    s->Health.State = IMU_FAULT;
    s->Phase = FAULT_WAIT;
    s->PollAt = now;
}
/* Common deadline protects against a broken bus callback as well as hardware errors. */
static int Bus(ImuAcquisition *s, uint8_t reg, uint8_t count, uint8_t write, uint32_t now)
{
    if (!s->BusActive)
    {
        s->Deadline = now;
        s->BusActive = 1;
    }
    int r = s->Config.Transfer(s->Config.Context, reg, s->Buffer, count, write, now);
    if (r < 0 || now - s->Deadline > 50)
    {
        ++s->Health.BusErrors;
        Fault(s, now);
        return -1;
    }
    if (r == 1)
        s->BusActive = 0;
    return r;
}
/* Validate a right-handed signed permutation. Reflections are rejected. */
int Imu_Init(ImuAcquisition *s, const ImuConfig *c, uint32_t now)
{
    if (!s || !c || !c->Transfer)
        return 0;
    int axes[3], sign = 1, inversions = 0;
    for (int i = 0; i < 3; i++)
    {
        int m = c->Map[i];
        if (!m || m > 3 || m < -3)
            return 0;
        axes[i] = (m < 0 ? -m : m) - 1;
        if (m < 0)
            sign = -sign;
        for (int j = 0; j < i; j++)
        {
            if (axes[i] == axes[j])
                return 0;
            if (axes[j] > axes[i])
                inversions++;
        }
    }
    if (inversions & 1)
        sign = -sign;
    if (sign != 1)
        return 0;
    memset(s, 0, sizeof(*s));
    s->Config = *c;
    s->Phase = WAIT_POWER;
    s->PollAt = now;
    Window(s, now);
    return 1;
}
/* Decode little-endian signed values without implementation-defined uint16 casts. */
static int32_t Signed(const uint8_t *p)
{
    uint32_t n = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
    return n < 32768 ? (int32_t)n : (int32_t)n - 65536;
}
/* Collect actual stationary samples. Bad motion resets the window; ten seconds
 * without an acceptable window is counted and a fresh attempt starts. Vehicle
 * stops permit recalibration; moving startup never silently uses zero bias. */
static void Calibrate(ImuAcquisition *s, ImuSample *v, uint32_t now, uint8_t stationary)
{
    if (!stationary)
    {
        Window(s, now);
        s->CalibrationAt = now;
        s->WasStationary = 0;
        return;
    }
    if (!s->WasStationary)
    {
        Window(s, now);
        s->CalibrationAt = now;
        s->WasStationary = 1;
    }
    if (now - s->CalibrationAt > 10000)
    {
        ++s->Health.CalibrationTimeouts;
        s->CalibrationAt = now;
        Window(s, now);
    }
    if (!s->CalCount)
        s->WindowAt = v->AtMs;
    int64_t norm = 0;
    int good = !v->Saturated;
    for (unsigned i = 0; i < 3; i++)
    {
        norm += (int64_t)v->A[i] * v->A[i];
        if (v->G[i] > 3000 || v->G[i] < -3000)
            good = 0;
    }
    if (norm < 950LL * 950 || norm > 1050LL * 1050)
        good = 0;
    /* Fixed-mount v1: approximately level (+Z up specific force), about 10 degrees.
     * A sloped/incorrect mount cannot be silently normalized by offset subtraction. */
    if (v->A[2] < 980 || v->A[0] > 174 || v->A[0] < -174 || v->A[1] > 174 || v->A[1] < -174)
        good = 0;
    for (unsigned i = 0; i < 3; i++)
    {
        if (v->A[i] < s->MinA[i])
            s->MinA[i] = v->A[i];
        if (v->A[i] > s->MaxA[i])
            s->MaxA[i] = v->A[i];
        if (v->G[i] < s->MinG[i])
            s->MinG[i] = v->G[i];
        if (v->G[i] > s->MaxG[i])
            s->MaxG[i] = v->G[i];
        if (s->MaxA[i] - s->MinA[i] > 150 || s->MaxG[i] - s->MinG[i] > 2000)
            good = 0;
    }
    if (!good)
    {
        ++s->Health.CalibrationRetries;
        Window(s, now);
        return;
    }
    for (unsigned i = 0; i < 3; i++)
    {
        s->SumA[i] += v->A[i];
        s->SumG[i] += v->G[i];
    }
    s->CalCount++;
    if (s->CalCount >= 180 && v->AtMs - s->WindowAt >= 1800)
    {
        for (unsigned i = 0; i < 3; i++)
            s->Health.BiasG[i] = (int32_t)(s->SumG[i] / s->CalCount);
        for (unsigned i = 0; i < 2; i++)
            s->Health.OffsetA[i] = (int32_t)(s->SumA[i] / s->CalCount);
        s->Health.State = IMU_VALID;
        Window(s, v->AtMs);
    }
}
/* FIFO sample timestamps use a continuous rational 1000/104 ms clock anchored at
 * first batch after reset. They are nominal ODR estimates, not arrival times.
 * No batch re-anchoring means identical data has identical intervals. Drift must
 * be measured on hardware; overrun/mismatch discards the clock and calibration. */
int Imu_Update(ImuAcquisition *s, uint32_t now, uint8_t stationary, ImuSample *out)
{
    if (!s || !out)
        return 0;
    int r;
    switch (s->Phase)
    {
    case FAULT_WAIT:
        if (now - s->PollAt >= 1000)
        {
            s->Phase = WHO;
            s->Health.State = IMU_STARTING;
        }
        break;
    case WAIT_POWER:
        if (now - s->PollAt >= 50)
            s->Phase = WHO;
        break;
    case WHO:
        r = Bus(s, 0x0f, 1, 0, now);
        if (r == 1)
        {
            if (s->Buffer[0] != 0x6b)
                Fault(s, now);
            else
                s->Phase = RESET;
        }
        break;
    case RESET:
        s->Buffer[0] = 1;
        r = Bus(s, 0x12, 1, 1, now);
        if (r == 1)
        {
            s->PollAt = now;
            s->Phase = RESET_WAIT;
        }
        break;
    case RESET_WAIT:
        if (now - s->PollAt >= 10)
            s->Phase = RESET_CHECK;
        break;
    case RESET_CHECK:
        r = Bus(s, 0x12, 1, 0, now);
        if (r == 1)
        {
            if (s->Buffer[0] & 1)
            {
                if (now - s->PollAt > 100)
                    Fault(s, now);
            }
            else
            {
                s->Index = 0;
                s->Phase = WRITE_CONFIG;
            }
        }
        break;
    case WRITE_CONFIG:
        s->Buffer[0] = Values[s->Index];
        r = Bus(s, Registers[s->Index], 1, 1, now);
        if (r == 1)
            s->Phase = READ_CONFIG;
        break;
    case READ_CONFIG:
        r = Bus(s, Registers[s->Index], 1, 0, now);
        if (r == 1)
        {
            if (s->Buffer[0] != Values[s->Index])
                Fault(s, now);
            else if (++s->Index == sizeof Values)
            {
                s->PollAt = now;
                s->Phase = SETTLE;
            }
            else
                s->Phase = WRITE_CONFIG;
        }
        break;
    case SETTLE:
        if (now - s->PollAt >= 200)
            s->Phase = BYPASS;
        break;
    case BYPASS:
        s->Buffer[0] = 0;
        r = Bus(s, 0x0a, 1, 1, now);
        if (r == 1)
            s->Phase = CONTINUOUS;
        break;
    case CONTINUOUS:
        s->Buffer[0] = 6;
        r = Bus(s, 0x0a, 1, 1, now);
        if (r == 1)
        {
            s->Health.State = IMU_CALIBRATING;
            s->CalibrationAt = now;
            s->LastArrivalMs = now;
            Window(s, now);
            s->Phase = STATUS;
            s->PollAt = now;
        }
        break;
    case STATUS:
        if (!s->BusActive && now - s->PollAt < 20)
            break;
        s->EmptyConfirmed = 0;
        r = Bus(s, 0x3a, 2, 0, now);
        if (r != 1)
            break;
        s->PollAt = now;
        if (s->Buffer[1] & 0x40)
        {
            ++s->Health.Overruns;
            Fault(s, now);
            break;
        }
        s->Remaining = (uint32_t)s->Buffer[0] | ((uint32_t)(s->Buffer[1] & 3) << 8);
        s->EmptyConfirmed = (s->Remaining == 0);
        /* A responsive register bus with a stopped sample stream is also a fault. */
        if (s->EmptyConfirmed && now - s->LastArrivalMs > 250)
        {
            ++s->Health.BusErrors;
            Fault(s, now);
            break;
        }
        if (s->Remaining > s->Health.FifoHighWater)
            s->Health.FifoHighWater = s->Remaining;
        if (s->Remaining)
        {
            if (!s->ClockValid)
            {
                s->SampleMs = now - ((s->Remaining / 2) * 1000 / 104);
                s->Fraction = 0;
                s->ClockValid = 1;
            }
            s->Phase = WORD;
        }
        break;
    case WORD:
        r = Bus(s, 0x78, 7, 0, now);
        if (r != 1)
            break;
        {
            uint8_t tag = s->Buffer[0] >> 3, counter = (s->Buffer[0] >> 1) & 3;
            /* Even tag parity is specified by AN5914; bad tags cannot identify a sample. */
            uint8_t parity = s->Buffer[0];
            parity ^= parity >> 4;
            parity ^= parity >> 2;
            parity ^= parity >> 1;
            if (parity & 1)
            {
                ++s->Health.PairErrors;
                Fault(s, now);
                break;
            }
            if (tag != 1 && tag != 2)
            {
                ++s->Health.PairErrors;
                Fault(s, now);
                break;
            }
            if ((tag == 1 && s->HaveG) || (tag == 2 && s->HaveA))
            {
                ++s->Health.PairErrors;
                Fault(s, now);
                break;
            }
            for (unsigned i = 0; i < 3; i++)
            {
                int32_t raw = Signed(s->Buffer + 1 + 2 * i);
                if (tag == 1)
                    s->RawG[i] = raw * 175 / 10;
                else
                    s->RawA[i] = raw * 488 / 1000;
            }
            if (tag == 1)
            {
                s->HaveG = 1;
                s->CounterG = counter;
            }
            else
            {
                s->HaveA = 1;
                s->CounterA = counter;
            }
            if (--s->Remaining == 0)
                s->Phase = STATUS;
            if (!s->HaveG || !s->HaveA)
                break;
            if (s->CounterG != s->CounterA ||
                (s->HaveCounter && s->CounterG != ((s->LastCounter + 1) & 3)))
            {
                ++s->Health.PairErrors;
                Fault(s, now);
                break;
            }
            s->HaveA = s->HaveG = 0;
            s->HaveCounter = 1;
            s->LastCounter = s->CounterG;
            memset(out, 0, sizeof(*out));
            s->Fraction += 1000;
            s->SampleMs += s->Fraction / 104;
            s->Fraction %= 104;
            out->AtMs = s->SampleMs;
            out->Sequence = ++s->Sequence;
            for (unsigned i = 0; i < 3; i++)
            {
                int m = s->Config.Map[i], axis = (m < 0 ? -m : m) - 1, sign = m < 0 ? -1 : 1;
                out->A[i] = s->RawA[axis] * sign;
                out->G[i] = s->RawG[axis] * sign;
                if (out->A[i] >= 15800 || out->A[i] <= -15800 || out->G[i] >= 495000 ||
                    out->G[i] <= -495000)
                    out->Saturated = 1;
            }
            if (s->Health.Samples)
            {
                uint32_t gap = out->AtMs - s->LastSampleMs;
                if (gap > s->Health.MaxSampleGapMs)
                    s->Health.MaxSampleGapMs = gap;
            }
            s->LastSampleMs = out->AtMs;
            s->LastArrivalMs = now;
            ++s->Health.Samples;
            Calibrate(s, out, now, stationary);
            out->Valid = (s->Health.State == IMU_VALID);
            for (unsigned i = 0; i < 3; i++)
                out->G[i] -= s->Health.BiasG[i];
            for (unsigned i = 0; i < 2; i++)
                out->A[i] -= s->Health.OffsetA[i];
            return 1;
        }
    default:
        Fault(s, now);
        break;
    }
    return 0;
}

/* Pending or unexamined data must be drained before caller applies silence expiry. */
int Imu_IsDrained(const ImuAcquisition *s)
{
    return s && s->EmptyConfirmed && !s->BusActive && s->Phase == STATUS;
}
