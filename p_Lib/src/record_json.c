#include "record_json.h"
#include <stdio.h>
#include <stdarg.h>

/* Append safely: any formatting failure invalidates the entire payload. */
static void Add(char *out, size_t cap, size_t *used, const char *fmt, ...)
{
    if (*used >= cap) return;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(out + *used, cap - *used, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= cap - *used) *used = cap;
    else *used += (size_t)n;
}

/* UTC is null when invalid, rather than an invented calendar date. */
static void Utc(char *out, size_t cap, size_t *used,
                const RTC_DateTime_t *utc, uint8_t valid)
{
    if (!valid) Add(out, cap, used, "null");
    else Add(out, cap, used, "\"%04u-%02u-%02uT%02u:%02u:%02uZ\"",
             (unsigned)utc->Year, (unsigned)utc->Month, (unsigned)utc->Day,
             (unsigned)utc->Hour, (unsigned)utc->Minute, (unsigned)utc->Second);
}

/* Serialize an event tag, preserving source age, quality, and validity. */
static void Tag(char *out, size_t cap, size_t *used, const EventTag_t *t)
{
    Add(out, cap, used, "{\"at_ms\":%lu,\"utc\":", (unsigned long)t->AtMs);
    Utc(out, cap, used, &t->Utc, t->UtcValid);
    Add(out, cap, used,
        ",\"utc_valid\":%u,\"utc_age_ms\":%lu,\"utc_status\":%u,"
        "\"lat_e7\":%ld,\"lon_e7\":%ld,\"hacc_mm\":%lu,"
        "\"gps_age_ms\":%lu,\"position_valid\":%u,\"position_status\":%u}",
        (unsigned)t->UtcValid, (unsigned long)t->UtcSourceAgeMs,
        (unsigned)t->UtcStatus, (long)t->LatitudeE7, (long)t->LongitudeE7,
        (unsigned long)t->HorizontalAccuracyMm, (unsigned long)t->GpsAgeMs,
        (unsigned)t->PositionValid, (unsigned)t->PositionStatus);
}

size_t RecordJson_Encode(const OutgoingRecord_t *r, char *out, size_t cap)
{
    if (!r || !out || cap == 0U) return 0U;
    if (r->Identity.Boot == 0U || r->QueueSequence == 0U) { out[0] = '\0'; return 0U; }
    size_t used = 0U;
    out[0] = '\0';
    Add(out, cap, &used,
        "{\"schema\":2,\"installation_id\":\"%08lx%08lx%08lx%08lx\","
        "\"boot_id\":%lu,\"queue_seq\":%lu,\"enqueued_ms\":%lu,",
        (unsigned long)r->Identity.Installation[0],
        (unsigned long)r->Identity.Installation[1],
        (unsigned long)r->Identity.Installation[2],
        (unsigned long)r->Identity.Installation[3],
        (unsigned long)r->Identity.Boot,
        (unsigned long)r->QueueSequence, (unsigned long)r->EnqueuedMs);
    if (r->Type == RECORD_TYPE_TELEMETRY)
    {
        const TelemetryRecord_t *t = &r->Payload.Telemetry;
        Add(out, cap, &used,
            "\"kind\":\"telemetry\",\"seq\":%lu,\"captured_ms\":%lu,\"utc\":",
            (unsigned long)t->Sequence, (unsigned long)t->CapturedMs);
        Utc(out, cap, &used, &t->Utc, t->UtcValid);
        Add(out, cap, &used,
            ",\"utc_valid\":%u,\"rpm\":%lu,\"speed_kmh\":%lu,"
            "\"load_pct\":%u,\"coolant_c\":%d,\"lat_e7\":%ld,\"lon_e7\":%ld,"
            "\"hacc_mm\":%lu,\"gps_age_ms\":%lu,\"position_valid\":%u}",
            (unsigned)t->UtcValid, (unsigned long)t->EngineRPM,
            (unsigned long)t->SpeedKmh, (unsigned)t->EngineLoadPct,
            (int)t->CoolantTempC, (long)t->LatitudeE7, (long)t->LongitudeE7,
            (unsigned long)t->HorizontalAccuracyMm, (unsigned long)t->GpsAgeMs,
            (unsigned)t->PositionValid);
    }
    else if (r->Type == RECORD_TYPE_DRIVING_EVENT)
    {
        const TaggedDrivingEvent_t *t = &r->Payload.DrivingEvent;
        const DrivingEvent_t *e = &t->Event;
        /* Bound conversion; comparisons also reject NaN and infinity. */
        if (!(e->SpeedChangeKmh >= -1000000.0f && e->SpeedChangeKmh <= 1000000.0f) ||
            !(e->PeakEstimatedAccelerationMps2 >= -1000000.0f &&
              e->PeakEstimatedAccelerationMps2 <= 1000000.0f)) return 0U;
        /* Fixed-point output avoids requiring printf floating-point support. */
        int32_t delta = (int32_t)(e->SpeedChangeKmh * 1000.0f);
        int32_t peak = (int32_t)(e->PeakEstimatedAccelerationMps2 * 1000.0f);
        Add(out, cap, &used,
            "\"kind\":\"event\",\"format\":%lu,\"seq\":%lu,\"type\":%u,"
            "\"start_ms\":%lu,\"confirmed_ms\":%lu,\"end_ms\":%lu,"
            "\"duration_ms\":%lu,\"start_speed_kmh\":%lu,\"end_speed_kmh\":%lu,"
            "\"speed_change_milli_kmh\":%ld,\"peak_accel_mm_s2\":%ld,"
            "\"end_reason\":%u,\"truncated\":%u,\"start\":",
            (unsigned long)t->FormatVersion, (unsigned long)e->Sequence,
            (unsigned)e->Type, (unsigned long)e->StartMs,
            (unsigned long)e->ConfirmedMs, (unsigned long)e->EndMs,
            (unsigned long)e->DurationMs, (unsigned long)e->StartSpeedKmh,
            (unsigned long)e->EndSpeedKmh, (long)delta, (long)peak,
            (unsigned)e->EndReason, (unsigned)e->Truncated);
        Tag(out, cap, &used, &t->Start);
        Add(out, cap, &used, ",\"confirmed\":");
        Tag(out, cap, &used, &t->Confirmed);
        Add(out, cap, &used, ",\"end\":");
        Tag(out, cap, &used, &t->End);
        Add(out, cap, &used, "}");
    }
    else return 0U;
    if (used >= cap) { out[0] = '\0'; return 0U; }
    return used;
}
