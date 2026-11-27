#include "corner_record_codec.h"
#include "ds_archive_format.h"
#include <string.h>
/* Explicit little-endian field serialization, independent of compiler padding. */
static void Put(uint8_t *p, uint32_t v, unsigned n)
{
    while (n--)
    {
        *p++ = (uint8_t)v;
        v >>= 8;
    }
}
/* Decode unsigned wire values; signed fields are converted without aliasing. */
static uint32_t Get(const uint8_t *p, unsigned n)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}
/* Reject undefined event enums/units before storage or replay. */
static int Valid(const OutgoingRecord_t *r)
{
    const CornerEvent *e = &r->Payload.Cornering.Event;
    return r->Type == RECORD_TYPE_CORNERING && r->QueueSequence && r->Identity.Boot &&
           e->Origin <= 2 && e->Direction <= 2 && e->EndReason <= 4 && e->SpeedValid <= 1 &&
           e->CalibrationValid == 1 && e->Truncated <= 1 && e->DurationMs <= 60000 &&
           e->QualifiedMs <= e->DurationMs && e->PeakLateralMg >= -16000 &&
           e->PeakLateralMg <= 16000 && e->PeakYawMdps >= -500000 && e->PeakYawMdps <= 500000;
}
/* Freeze exact typed values; callers keep identity unchanged across retries. */
size_t CornerRecord_Encode(const OutgoingRecord_t *r, uint8_t *out, size_t cap)
{
    if (!r || !out || cap < DSA_CORNER_SIZE || !Valid(r))
        return 0;
    Put(out, DSA_CORNER_SIZE, 2);
    out[2] = 2;
    out[3] = 2;
    size_t pos = 4;
    Put(out + pos, (uint32_t)r->QueueSequence, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Identity.Installation[0], 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Identity.Installation[1], 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Identity.Installation[2], 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Identity.Installation[3], 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Identity.Boot, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->EnqueuedMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.Sequence, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.StartMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.ConfirmedMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.EndMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.DurationMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.QualifiedMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.PeakLateralMg, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.PeakYawMdps, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.SpeedKmh, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.SpeedValid, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.Direction, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.EndReason, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.Truncated, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.Origin, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.ParameterSet, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.CalibrationValid, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Event.Quality, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.AtMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Year, 2);
    pos += 2;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Month, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Day, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Hour, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Minute, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.Utc.Second, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.UtcSourceAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.UtcValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.UtcStatus, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.LatitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.LongitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.HorizontalAccuracyMm, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.GpsAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.PositionValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Start.PositionStatus, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.AtMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Year, 2);
    pos += 2;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Month, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Day, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Hour, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Minute, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.Utc.Second, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.UtcSourceAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.UtcValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.UtcStatus, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.LatitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.LongitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.HorizontalAccuracyMm, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.GpsAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.PositionValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.Confirmed.PositionStatus, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.AtMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Year, 2);
    pos += 2;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Month, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Day, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Hour, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Minute, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.Utc.Second, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.UtcSourceAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.UtcValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.UtcStatus, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.LatitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.LongitudeE7, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.HorizontalAccuracyMm, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.GpsAgeMs, 4);
    pos += 4;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.PositionValid, 1);
    pos += 1;
    Put(out + pos, (uint32_t)r->Payload.Cornering.End.PositionStatus, 4);
    pos += 4;
    return pos;
}
/* Publish only a completely decoded valid record; preserve destination on failure. */
int CornerRecord_Decode(const uint8_t *in, size_t n, OutgoingRecord_t *out)
{
    if (!in || !out || n != DSA_CORNER_SIZE || Get(in, 2) != n || in[2] != 2 || in[3] != 2)
        return 0;
    OutgoingRecord_t r;
    memset(&r, 0, sizeof r);
    r.Type = RECORD_TYPE_CORNERING;
    size_t pos = 4;
    r.QueueSequence = Get(in + pos, 4);
    pos += 4;
    r.Identity.Installation[0] = Get(in + pos, 4);
    pos += 4;
    r.Identity.Installation[1] = Get(in + pos, 4);
    pos += 4;
    r.Identity.Installation[2] = Get(in + pos, 4);
    pos += 4;
    r.Identity.Installation[3] = Get(in + pos, 4);
    pos += 4;
    r.Identity.Boot = Get(in + pos, 4);
    pos += 4;
    r.EnqueuedMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.Sequence = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.StartMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.ConfirmedMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.EndMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.DurationMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.QualifiedMs = Get(in + pos, 4);
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Event.PeakLateralMg =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Event.PeakYawMdps =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    r.Payload.Cornering.Event.SpeedKmh = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.SpeedValid = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.Direction = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.EndReason = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.Truncated = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.Origin = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.ParameterSet = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.CalibrationValid = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Event.Quality = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Start.AtMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Start.Utc.Year = Get(in + pos, 2);
    pos += 2;
    r.Payload.Cornering.Start.Utc.Month = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.Utc.Day = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.Utc.Hour = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.Utc.Minute = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.Utc.Second = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.UtcSourceAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Start.UtcValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.UtcStatus = Get(in + pos, 4);
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Start.LatitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Start.LongitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    r.Payload.Cornering.Start.HorizontalAccuracyMm = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Start.GpsAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Start.PositionValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Start.PositionStatus = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Confirmed.AtMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Confirmed.Utc.Year = Get(in + pos, 2);
    pos += 2;
    r.Payload.Cornering.Confirmed.Utc.Month = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.Utc.Day = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.Utc.Hour = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.Utc.Minute = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.Utc.Second = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.UtcSourceAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Confirmed.UtcValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.UtcStatus = Get(in + pos, 4);
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Confirmed.LatitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.Confirmed.LongitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    r.Payload.Cornering.Confirmed.HorizontalAccuracyMm = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Confirmed.GpsAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.Confirmed.PositionValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.Confirmed.PositionStatus = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.End.AtMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.End.Utc.Year = Get(in + pos, 2);
    pos += 2;
    r.Payload.Cornering.End.Utc.Month = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.Utc.Day = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.Utc.Hour = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.Utc.Minute = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.Utc.Second = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.UtcSourceAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.End.UtcValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.UtcStatus = Get(in + pos, 4);
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.End.LatitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    {
        uint32_t v = Get(in + pos, 4);
        r.Payload.Cornering.End.LongitudeE7 =
            v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - 4294967296LL);
    }
    pos += 4;
    r.Payload.Cornering.End.HorizontalAccuracyMm = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.End.GpsAgeMs = Get(in + pos, 4);
    pos += 4;
    r.Payload.Cornering.End.PositionValid = Get(in + pos, 1);
    pos += 1;
    r.Payload.Cornering.End.PositionStatus = Get(in + pos, 4);
    pos += 4;
    if (!Valid(&r) || pos != n)
        return 0;
    *out = r;
    return 1;
}
