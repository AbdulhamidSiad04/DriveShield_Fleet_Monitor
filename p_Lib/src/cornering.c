#include "cornering.h"
#include <string.h>
/* Widen before absolute value so INT32_MIN cannot overflow. */
static int64_t Magnitude(int64_t x)
{
    return x < 0 ? -x : x;
}
/* Policies have stable IDs so later tuning does not reinterpret old records. */
CornerConfig Corner_Default(uint8_t bench)
{
    CornerConfig c = {bench ? 101U : 1U,
                      400,
                      300,
                      bench ? 10000U : 2500U,
                      300,
                      120,
                      40,
                      15000,
                      15,
                      500,
                      (uint8_t)!bench,
                      (uint8_t)!bench,
                      0,
                      2};
    return c;
}
/* Reject zero/ambiguous timing and bounds that could overflow elapsed arithmetic. */
int Corner_Init(CornerDetector *d, const CornerConfig *c)
{
    if (!d || !c || !c->EntryMg || c->ReleaseMg > c->EntryMg || !c->YawFloorMdps || !c->ConfirmMs ||
        !c->ReleaseMs || !c->MaxGapMs || c->MaxGapMs > c->ReleaseMs ||
        c->MaxDurationMs < c->ConfirmMs || c->MaxDurationMs > 60000 || c->EntryMg > 16000 ||
        c->YawFloorMdps > 500000 || c->FilterShift > 8)
        return 0;
    memset(d, 0, sizeof(*d));
    d->Config = *c;
    d->NextSequence = 1;
    return 1;
}
/* Emit only confirmed candidates. Gaps never extend event duration or dwell. */
static int Finish(CornerDetector *d, uint32_t reason, uint32_t end, CornerEvent *out)
{
    int emit = d->Active && d->Confirmed;
    if (emit)
    {
        d->Event.EndMs = end;
        d->Event.DurationMs = end - d->Event.StartMs;
        d->Event.QualifiedMs = d->QualifiedMs;
        d->Event.EndReason = reason;
        d->Event.Truncated =
            (reason == CORNER_GAP || reason == CORNER_INVALID || reason == CORNER_LIMIT);
        if (d->Config.RequireSign && d->MeanCount)
        {
            int64_t a = d->SumLateral / (int64_t)d->MeanCount;
            int64_t expected = d->SumExpected / (int64_t)d->MeanCount;
            int64_t tolerance = Magnitude(expected) * 30 / 100;
            if (tolerance < 100)
                tolerance = 100;
            if (Magnitude(a - expected) > tolerance)
                d->Event.Quality |= CORNER_Q_PLAUSIBILITY;
        }
        *out = d->Event;
    }
    d->Active = d->Confirmed = d->PreviousQualifies = 0;
    return emit;
}
/* Check stream health before filtering, then maintain a timestamp-based candidate.
 * A short threshold dropout pauses dwell; only adjacent qualifying samples add
 * time. Large sample gaps reset filter history and truncate confirmed events. */
int Corner_Push(CornerDetector *d, const CornerSample *s, CornerEvent *out)
{
    if (!d || !s || !out)
        return 0;
    uint32_t dt = s->AtMs - d->LastMs;
    int result = 0;
    int discontinuity = d->HaveSample &&
                        (dt == 0 || dt > d->Config.MaxGapMs || s->Sequence != d->LastSequence + 1U);
    if (discontinuity)
    {
        result = Finish(d, CORNER_GAP, d->LastGoodMs, out);
        d->FilterReady = 0;
    }
    d->LastMs = s->AtMs;
    d->LastSequence = s->Sequence;
    d->HaveSample = 1;
    int speedOK = s->SpeedValid && s->SpeedAgeMs <= d->Config.MaxSpeedAgeMs;
    if (!s->Valid || !s->Calibrated || s->Saturated || s->Origin > CORNER_INJECTED ||
        Magnitude(s->LateralMg) > 16000 || Magnitude(s->YawMdps) > 500000 ||
        (d->Config.RequireSpeed && (!speedOK || s->SpeedKmh < d->Config.MinSpeedKmh)))
    {
        if (!result)
            result = Finish(d, CORNER_INVALID, d->LastGoodMs, out);
        d->FilterReady = 0;
        return result;
    }
    /* Q8 state retains fractional precision; division is defined for negative C11
     * integers, unlike relying on implementation-defined signed right shifts. */
    int64_t aq = (int64_t)s->LateralMg * 256, gq = (int64_t)s->YawMdps * 256;
    if (!d->FilterReady)
    {
        d->LateralQ8 = aq;
        d->YawQ8 = gq;
        d->FilterReady = 1;
    }
    else
    {
        int divisor = 1 << d->Config.FilterShift;
        d->LateralQ8 += (aq - d->LateralQ8) / divisor;
        d->YawQ8 += (gq - d->YawQ8) / divisor;
    }
    int32_t a = (int32_t)(d->LateralQ8 / 256), g = (int32_t)(d->YawQ8 / 256);
    int8_t sign = g >= 0 ? 1 : -1;
    int corroborated =
        Magnitude(g) >= d->Config.YawFloorMdps && (!d->Config.RequireSign || ((int64_t)a * g > 0));
    if (d->Active && (s->Origin != d->Event.Origin || (sign != d->Sign && corroborated)))
    {
        if (!result)
            result = Finish(d, CORNER_REVERSAL, d->LastGoodMs, out);
    }
    if (d->Active && s->AtMs - d->Event.StartMs >= d->Config.MaxDurationMs)
    {
        if (!result)
            result = Finish(d, CORNER_LIMIT, d->LastGoodMs, out);
    }
    if (!d->Active && corroborated && Magnitude(a) >= d->Config.EntryMg)
    {
        memset(&d->Event, 0, sizeof(d->Event));
        d->Active = 1;
        d->Sign = sign;
        d->Event.StartMs = s->AtMs;
        d->Event.Sequence = d->NextSequence++;
        d->Event.ParameterSet = d->Config.Id;
        d->Event.Origin = s->Origin;
        d->Event.CalibrationValid = 1;
        d->Event.SpeedValid = (uint32_t)speedOK;
        d->Event.SpeedKmh = speedOK ? s->SpeedKmh : 0;
        d->Event.Direction =
            d->Config.DirectionValidated ? (sign > 0 ? CORNER_LEFT : CORNER_RIGHT) : CORNER_UNKNOWN;
        if (!speedOK)
            d->Event.Quality |= CORNER_Q_SPEED_UNKNOWN;
        d->QualifiedMs = 0;
        d->PreviousQualifies = 0;
        d->MeanCount = 0;
        d->SumLateral = d->SumExpected = 0;
        d->LastGoodMs = s->AtMs;
    }
    if (!d->Active)
        return result;
    int qualifies = corroborated && Magnitude(a) >= d->Config.ReleaseMg;
    if (qualifies)
    {
        if (d->PreviousQualifies && !discontinuity)
            d->QualifiedMs += dt;
        d->LastGoodMs = s->AtMs;
        if (Magnitude(a) > Magnitude(d->Event.PeakLateralMg))
            d->Event.PeakLateralMg = a;
        if (Magnitude(g) > Magnitude(d->Event.PeakYawMdps))
            d->Event.PeakYawMdps = g;
        if (speedOK)
        {
            /* km/h * mdps -> mg, using pi/(180*3.6*9.80665); coefficient 0.00049436. */
            d->SumLateral += a;
            d->SumExpected += (int64_t)s->SpeedKmh * g * 49436 / 100000000;
            ++d->MeanCount;
        }
        if (!d->Confirmed && d->QualifiedMs >= d->Config.ConfirmMs)
        {
            d->Confirmed = 1;
            d->Event.ConfirmedMs = s->AtMs;
        }
    }
    else if (s->AtMs - d->LastGoodMs >= d->Config.ReleaseMs)
    {
        if (!result)
            result = Finish(d, CORNER_NORMAL, d->LastGoodMs, out);
    }
    d->PreviousQualifies = (uint8_t)(d->Active && qualifies);
    return result;
}
/* Silence cannot confirm an event. Preserve the last observed qualifying time. */
int Corner_Expire(CornerDetector *d, uint32_t now, CornerEvent *out)
{
    if (!d || !out || !d->HaveSample || now - d->LastMs <= d->Config.MaxGapMs)
        return 0;
    d->HaveSample = d->FilterReady = 0;
    return Finish(d, CORNER_GAP, d->LastGoodMs, out);
}
