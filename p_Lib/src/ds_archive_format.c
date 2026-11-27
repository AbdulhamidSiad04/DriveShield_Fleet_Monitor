#include "ds_archive_format.h"
#include "corner_record_codec.h"
#include <string.h>
#include <float.h>

/* Binary32 storage preserves the existing serializer's float rounding behavior.
 * This format requires the STM32/host representation used by this project. */
_Static_assert(sizeof(float) == 4 && FLT_RADIX == 2 && FLT_MANT_DIG == 24 &&
               FLT_MAX_EXP == 128, "Archive v1 requires binary32 float");

/* Store integer bytes explicitly, independent of C padding and CPU byte order. */
static void Put(uint8_t *p, uint64_t value, size_t n)
{
    for (size_t i = 0; i < n; ++i) { p[i] = (uint8_t)value; value >>= 8; }
}

/* Read little-endian unsigned values without alignment-dependent pointer casts. */
static uint64_t Get(const uint8_t *p, size_t n)
{
    uint64_t value = 0;
    for (size_t i = 0; i < n; ++i) value |= (uint64_t)p[i] << (8U * i);
    return value;
}

/* Decode signed two's-complement values using representable arithmetic. */
static int32_t Signed32(uint32_t value)
{
    return value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX-value);
}

/* Decode a signed temperature without implementation-defined unsigned casts. */
static int16_t Signed16(uint16_t value)
{
    return value <= INT16_MAX ? (int16_t)value : (int16_t)(-1-(int32_t)(UINT16_MAX-value));
}

/* CRC protects all framing, location and payload bytes, not just sensor values. */
uint32_t DSA_Crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? UINT32_C(0xEDB88320) : 0U);
    }
    return crc ^ UINT32_MAX;
}

/* Reject absent identities and floats the current schema-2 JSON encoder rejects.
 * Invalid GPS/UTC snapshots are retained with their original validity flags. */
static int Valid(const OutgoingRecord_t *r)
{
    if (!r || !r->Identity.Boot || !r->QueueSequence) return 0;
    if (r->Type == RECORD_TYPE_TELEMETRY) return 1;
    if (r->Type != RECORD_TYPE_DRIVING_EVENT) return 0;
    const DrivingEvent_t *e = &r->Payload.DrivingEvent.Event;
    return e->SpeedChangeKmh >= -1000000.0f && e->SpeedChangeKmh <= 1000000.0f &&
           e->PeakEstimatedAccelerationMps2 >= -1000000.0f &&
           e->PeakEstimatedAccelerationMps2 <= 1000000.0f;
}

/* Each emitted statement names a field: adding fields requires a format version.
 * The fixed length is checked before the first output byte is written. */
size_t DSA_Encode(const OutgoingRecord_t *r, uint8_t *out, size_t capacity)
{
    if(r&&r->Type==RECORD_TYPE_CORNERING)return CornerRecord_Encode(r,out,capacity);
    if (!out || !Valid(r)) return 0;
    size_t size = r->Type == RECORD_TYPE_TELEMETRY ? DSA_TELEMETRY_SIZE : DSA_EVENT_SIZE;
    if (capacity < size) return 0;
    Put(out, size, 2); out[2] = (uint8_t)r->Type; out[3] = 1;
    size_t pos = 4;
    uint32_t bits;
    if (r->Type == RECORD_TYPE_TELEMETRY) {
        Put(out+pos, (uint32_t)r->QueueSequence, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[0], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[1], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[2], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[3], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Boot, 4); pos += 4;
        Put(out+pos, (uint32_t)r->EnqueuedMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.Sequence, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.CapturedMs, 4); pos += 4;
        Put(out+pos, (uint16_t)r->Payload.Telemetry.Utc.Year, 2); pos += 2;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.Utc.Month, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.Utc.Day, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.Utc.Hour, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.Utc.Minute, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.Utc.Second, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.UtcValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.EngineRPM, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.SpeedKmh, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.EngineLoadPct, 1); pos += 1;
        Put(out+pos, (uint16_t)r->Payload.Telemetry.CoolantTempC, 2); pos += 2;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.LatitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.LongitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.HorizontalAccuracyMm, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.Telemetry.GpsAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.Telemetry.PositionValid, 1); pos += 1;
    }
    else if (r->Type == RECORD_TYPE_DRIVING_EVENT) {
        Put(out+pos, (uint32_t)r->QueueSequence, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[0], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[1], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[2], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Installation[3], 4); pos += 4;
        Put(out+pos, (uint32_t)r->Identity.Boot, 4); pos += 4;
        Put(out+pos, (uint32_t)r->EnqueuedMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.FormatVersion, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.Sequence, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.StartMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.ConfirmedMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.EndMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.DurationMs, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.StartSpeedKmh, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.EndSpeedKmh, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.Type, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Event.EndReason, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Event.Truncated, 1); pos += 1;
        memcpy(&bits, &r->Payload.DrivingEvent.Event.SpeedChangeKmh, 4); Put(out+pos, bits, 4); pos += 4;
        memcpy(&bits, &r->Payload.DrivingEvent.Event.PeakEstimatedAccelerationMps2, 4); Put(out+pos, bits, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.AtMs, 4); pos += 4;
        Put(out+pos, (uint16_t)r->Payload.DrivingEvent.Start.Utc.Year, 2); pos += 2;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.Utc.Month, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.Utc.Day, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.Utc.Hour, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.Utc.Minute, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.Utc.Second, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.UtcSourceAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.UtcValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.UtcStatus, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.LatitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.LongitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.HorizontalAccuracyMm, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.GpsAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Start.PositionValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Start.PositionStatus, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.AtMs, 4); pos += 4;
        Put(out+pos, (uint16_t)r->Payload.DrivingEvent.Confirmed.Utc.Year, 2); pos += 2;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.Utc.Month, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.Utc.Day, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.Utc.Hour, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.Utc.Minute, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.Utc.Second, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.UtcSourceAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.UtcValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.UtcStatus, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.LatitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.LongitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.HorizontalAccuracyMm, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.GpsAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.Confirmed.PositionValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.Confirmed.PositionStatus, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.AtMs, 4); pos += 4;
        Put(out+pos, (uint16_t)r->Payload.DrivingEvent.End.Utc.Year, 2); pos += 2;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.Utc.Month, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.Utc.Day, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.Utc.Hour, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.Utc.Minute, 1); pos += 1;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.Utc.Second, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.UtcSourceAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.UtcValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.UtcStatus, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.LatitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.LongitudeE7, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.HorizontalAccuracyMm, 4); pos += 4;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.GpsAgeMs, 4); pos += 4;
        Put(out+pos, (uint8_t)r->Payload.DrivingEvent.End.PositionValid, 1); pos += 1;
        Put(out+pos, (uint32_t)r->Payload.DrivingEvent.End.PositionStatus, 4); pos += 4;
    }
    return pos;
}

/* Decode into a zeroed temporary so failed/unknown frames cannot partially
 * overwrite an application's live record. Exact lengths reject trailing bytes. */
int DSA_Decode(const uint8_t *frame, size_t length, OutgoingRecord_t *out)
{
    if(frame&&length>=4&&frame[2]==2)return CornerRecord_Decode(frame,length,out);
    if (!frame || !out || length < 4 || frame[3] != 1 || Get(frame, 2) != length) return 0;
    if (!((frame[2] == 0 && length == DSA_TELEMETRY_SIZE) ||
          (frame[2] == 1 && length == DSA_EVENT_SIZE))) return 0;
    OutgoingRecord_t r;
    memset(&r, 0, sizeof(r)); r.Type = (RecordType_t)frame[2];
    size_t pos = 4;
    uint32_t bits;
    if (r.Type == RECORD_TYPE_TELEMETRY) {
        r.QueueSequence = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[0] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[1] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[2] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[3] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Boot = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.EnqueuedMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.Sequence = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.CapturedMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.Utc.Year = (uint16_t)Get(frame+pos, 2); pos += 2;
        r.Payload.Telemetry.Utc.Month = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.Utc.Day = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.Utc.Hour = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.Utc.Minute = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.Utc.Second = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.UtcValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.EngineRPM = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.SpeedKmh = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.EngineLoadPct = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.Telemetry.CoolantTempC = Signed16((uint16_t)Get(frame+pos, 2)); pos += 2;
        r.Payload.Telemetry.LatitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.Telemetry.LongitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.Telemetry.HorizontalAccuracyMm = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.GpsAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.Telemetry.PositionValid = (uint8_t)Get(frame+pos, 1); pos += 1;
    }
    else if (r.Type == RECORD_TYPE_DRIVING_EVENT) {
        r.QueueSequence = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[0] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[1] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[2] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Installation[3] = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Identity.Boot = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.EnqueuedMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.FormatVersion = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.Sequence = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.StartMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.ConfirmedMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.EndMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.DurationMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.StartSpeedKmh = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.EndSpeedKmh = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.Type = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.EndReason = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Event.Truncated = (uint8_t)Get(frame+pos, 1); pos += 1;
        bits = (uint32_t)Get(frame+pos, 4); memcpy(&r.Payload.DrivingEvent.Event.SpeedChangeKmh, &bits, 4); pos += 4;
        bits = (uint32_t)Get(frame+pos, 4); memcpy(&r.Payload.DrivingEvent.Event.PeakEstimatedAccelerationMps2, &bits, 4); pos += 4;
        r.Payload.DrivingEvent.Start.AtMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Start.Utc.Year = (uint16_t)Get(frame+pos, 2); pos += 2;
        r.Payload.DrivingEvent.Start.Utc.Month = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.Utc.Day = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.Utc.Hour = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.Utc.Minute = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.Utc.Second = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.UtcSourceAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Start.UtcValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.UtcStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Start.LatitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.Start.LongitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.Start.HorizontalAccuracyMm = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Start.GpsAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Start.PositionValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Start.PositionStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.AtMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.Utc.Year = (uint16_t)Get(frame+pos, 2); pos += 2;
        r.Payload.DrivingEvent.Confirmed.Utc.Month = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.Utc.Day = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.Utc.Hour = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.Utc.Minute = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.Utc.Second = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.UtcSourceAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.UtcValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.UtcStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.LatitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.Confirmed.LongitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.Confirmed.HorizontalAccuracyMm = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.GpsAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.Confirmed.PositionValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.Confirmed.PositionStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.AtMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.Utc.Year = (uint16_t)Get(frame+pos, 2); pos += 2;
        r.Payload.DrivingEvent.End.Utc.Month = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.Utc.Day = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.Utc.Hour = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.Utc.Minute = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.Utc.Second = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.UtcSourceAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.UtcValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.UtcStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.LatitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.End.LongitudeE7 = Signed32((uint32_t)Get(frame+pos, 4)); pos += 4;
        r.Payload.DrivingEvent.End.HorizontalAccuracyMm = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.GpsAgeMs = (uint32_t)Get(frame+pos, 4); pos += 4;
        r.Payload.DrivingEvent.End.PositionValid = (uint8_t)Get(frame+pos, 1); pos += 1;
        r.Payload.DrivingEvent.End.PositionStatus = (uint32_t)Get(frame+pos, 4); pos += 4;
    }
    if (!Valid(&r)) return 0;
    *out = r;
    return 1;
}

/* Header is immutable within a generation. Its reserved bytes are zero. */
int DSA_SegmentHeader(uint8_t sector[512], const uint8_t archiveId[16],
                      uint64_t segmentId, uint64_t generation, uint32_t capacity)
{
    if (!sector || !archiveId || !generation || capacity < 2) return 0;
    memset(sector, 0, 512); memcpy(sector, "DSAR", 4);
    Put(sector+4, 1, 2); Put(sector+6, 512, 2);
    memcpy(sector+8, archiveId, 16);
    Put(sector+24, segmentId, 8); Put(sector+32, generation, 8);
    Put(sector+40, capacity, 4); Put(sector+508, DSA_Crc32(sector, 508), 4);
    return 1;
}

/* Comparing the canonical header checks every reserved byte as well as CRC. */
int DSA_CheckSegment(const uint8_t sector[512], const uint8_t archiveId[16],
                     uint64_t segmentId, uint64_t generation, uint32_t capacity)
{
    uint8_t expected[512];
    return sector && DSA_SegmentHeader(expected, archiveId, segmentId, generation, capacity) &&
           memcmp(sector, expected, 512) == 0;
}

/* Start a new RAM buffer; the firmware writer will later supply location values. */
int DSA_Begin(uint8_t sector[512], uint64_t segmentId,
              uint64_t generation, uint32_t sectorIndex)
{
    if (!sector || !generation || !sectorIndex) return 0;
    memset(sector, 0, 512); memcpy(sector, "DSD1", 4); Put(sector+4, 1, 2);
    Put(sector+12, segmentId, 8); Put(sector+20, generation, 8);
    Put(sector+28, sectorIndex, 4);
    return 1;
}

/* Structural validation is also used before sealing an in-RAM sector.
 * CRC is handled by the public sealed-sector functions. */
static int Shape(const uint8_t *s)
{
    if (!s || memcmp(s, "DSD1", 4) || Get(s+4, 2) != 1 || Get(s+10, 2) ||
        !Get(s+20, 8) || !Get(s+28, 4)) return 0;
    size_t used = (size_t)Get(s+8, 2), pos = 32;
    if (used > 476) return 0;
    for (uint16_t i = 0; i < Get(s+6, 2); ++i) {
        if (pos+4 > 32+used) return 0;
        size_t len = (size_t)Get(s+pos, 2);
        OutgoingRecord_t record;
        if (len > 32+used-pos || !DSA_Decode(s+pos, len, &record)) return 0;
        pos += len;
    }
    if (pos != 32+used) return 0;
    for (; pos < 508; ++pos) if (s[pos]) return 0;
    return 1;
}

/* Append only while constructing a new buffer, never to an on-card sector.
 * Insufficient remaining room returns zero without changing the buffer. */
int DSA_Add(uint8_t sector[512], const OutgoingRecord_t *record)
{
    if (!Shape(sector)) return 0;
    size_t used = (size_t)Get(sector+8, 2);
    size_t length = DSA_Encode(record, sector+32+used, 476-used);
    if (!length) return 0;
    Put(sector+8, used+length, 2); Put(sector+6, Get(sector+6, 2)+1, 2);
    return 1;
}

/* Seal a nonempty sector. Successful sealing is NOT proof of SD persistence. */
int DSA_Seal(uint8_t sector[512])
{
    if (!Shape(sector) || !Get(sector+6, 2)) return 0;
    Put(sector+508, DSA_Crc32(sector, 508), 4);
    return 1;
}

/* Check expected address and generation before accepting data left on a card. */
int DSA_CheckData(const uint8_t sector[512], uint64_t segmentId,
                  uint64_t generation, uint32_t sectorIndex)
{
    return Shape(sector) && Get(sector+6, 2) &&
           Get(sector+12, 8) == segmentId && Get(sector+20, 8) == generation &&
           Get(sector+28, 4) == sectorIndex &&
           Get(sector+508, 4) == DSA_Crc32(sector, 508);
}

/* Extract from a validated sector; caller separately verifies expected identity.
 * A bounded scan of at most six records avoids a RAM index for every record. */
int DSA_Get(const uint8_t sector[512], uint16_t recordIndex, OutgoingRecord_t *out)
{
    if (!Shape(sector) || !out || recordIndex >= Get(sector+6, 2) ||
        Get(sector+508, 4) != DSA_Crc32(sector, 508)) return 0;
    size_t pos = 32;
    for (uint16_t i = 0; i < recordIndex; ++i) pos += (size_t)Get(sector+pos, 2);
    return DSA_Decode(sector+pos, (size_t)Get(sector+pos, 2), out);
}
