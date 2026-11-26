#define DSA_STM32_TEST 1
#include "ds_archive_format.h"
#include <stdio.h>
#include <string.h>
#ifdef DSA_STM32_TEST
#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#endif

/* Static buffers keep the test's stack small on the STM32. */
static uint8_t sector[512], altered[512], header[512];
static uint8_t frame[DSA_MAX_RECORD_SIZE], encoded[DSA_MAX_RECORD_SIZE];
static OutgoingRecord_t source, decoded;
static const uint8_t archiveId[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};

/* Route test output to USART2 on hardware, or stdout for host regression tests. */
static void Report(const char *message)
{
#ifdef DSA_STM32_TEST
    UART_TxStr(USART2, message);
#else
    fputs(message, stdout);
#endif
}

/* Use real record fields, including signed data and invalid-source sentinels.
 * These test vectors validate persistent bytes; they are not production counters.
 */
static void Telemetry(void)
{
    memset(&source, 0, sizeof(source));
    source.Type = RECORD_TYPE_TELEMETRY;
    source.QueueSequence = 7; source.Identity.Boot = 44; source.EnqueuedMs = 1234;
    for (unsigned i = 0; i < 4; ++i) source.Identity.Installation[i] = 0x12345670U+i;
    TelemetryRecord_t *t = &source.Payload.Telemetry;
    t->Sequence = 9; t->CapturedMs = 1200;
    t->Utc.Year = 2026; t->Utc.Month = 11; t->Utc.Day = 25;
    t->Utc.Hour = 22; t->Utc.Minute = 30; t->Utc.Second = 45; t->UtcValid = 1;
    t->EngineRPM = 3200; t->SpeedKmh = 85; t->EngineLoadPct = 42;
    t->CoolantTempC = -20; t->LatitudeE7 = 535461000; t->LongitudeE7 = -1134938000;
    t->HorizontalAccuracyMm = 1200; t->GpsAgeMs = UINT32_MAX; t->PositionValid = 0;
}

/* Build a different record kind with all three tags populated independently. */
static void Event(void)
{
    Telemetry(); source.Type = RECORD_TYPE_DRIVING_EVENT;
    memset(&source.Payload, 0, sizeof(source.Payload));
    source.QueueSequence = 8;
    TaggedDrivingEvent_t *t = &source.Payload.DrivingEvent;
    t->FormatVersion = 1;
    t->Event.Sequence = 12; t->Event.Type = 1; t->Event.EndReason = 2;
    t->Event.StartMs = 100; t->Event.ConfirmedMs = 200; t->Event.EndMs = 300;
    t->Event.DurationMs = 200; t->Event.StartSpeedKmh = 60; t->Event.EndSpeedKmh = 50;
    t->Event.SpeedChangeKmh = -10.125f;
    t->Event.PeakEstimatedAccelerationMps2 = -4.56789f; t->Event.Truncated = 1;
    EventTag_t *tags[] = {&t->Start, &t->Confirmed, &t->End};
    for (unsigned i = 0; i < 3; ++i) {
        EventTag_t *g = tags[i];
        g->AtMs = 100U*(i+1U); g->Utc.Year = 2026; g->Utc.Month = 11;
        g->Utc.Day = 25; g->Utc.Second = (uint8_t)i;
        g->UtcSourceAgeMs = UINT32_MAX-i; g->UtcValid = 0;
        g->UtcStatus = TAG_NO_HISTORY; g->LatitudeE7 = -12345678-(int32_t)i;
        g->LongitudeE7 = 87654321+(int32_t)i; g->HorizontalAccuracyMm = 3000+i;
        g->GpsAgeMs = 100+i; g->PositionValid = 1; g->PositionStatus = TAG_OK;
    }
}

/* Abort at the first failing invariant and identify its source line. */
#define CHECK(condition) do { if (!(condition)) { \
    char msg[96]; snprintf(msg, sizeof(msg), "FAIL: format test line %u\r\n", (unsigned)__LINE__); \
    Report(msg); return 0; } } while (0)

/* Exercise encoding, framing, stale generations, corruption and torn writes.
 * These are byte-format tests, not a claim about a real SD controller's FTL. */
static int RunTests(void)
{
    CHECK(DSA_Crc32((const uint8_t *)"123456789", 9) == UINT32_C(0xCBF43926));
    CHECK(DSA_SegmentHeader(header, archiveId, 3, 7, 4));
    CHECK(DSA_CheckSegment(header, archiveId, 3, 7, 4));
    CHECK(!DSA_CheckSegment(header, archiveId, 3, 6, 4));
    CHECK(!DSA_SegmentHeader(altered, archiveId, 3, 0, 4));
    Report("PASS: CRC reference and segment header\r\n");

    Telemetry();
    CHECK(DSA_Encode(&source, frame, sizeof(frame)) == 76);
    CHECK(frame[0] == 76 && frame[1] == 0 && frame[2] == 0 && frame[3] == 1);
    CHECK(frame[4] == 7 && frame[8] == 0x70 && frame[9] == 0x56);
    CHECK(DSA_Decode(frame, 76, &decoded));
    CHECK(decoded.Payload.Telemetry.CoolantTempC == -20);
    CHECK(decoded.Payload.Telemetry.LongitudeE7 == -1134938000);
    CHECK(decoded.Payload.Telemetry.GpsAgeMs == UINT32_MAX);
    CHECK(DSA_Encode(&decoded, encoded, sizeof(encoded)) == 76);
    CHECK(!memcmp(frame, encoded, 76));
    CHECK(!DSA_Encode(&source, encoded, 75));
    CHECK(!DSA_Decode(frame, 75, &decoded));
    frame[3] = 2; CHECK(!DSA_Decode(frame, 76, &decoded)); frame[3] = 1;
    CHECK(DSA_Begin(sector, 3, 7, 1));
    for (unsigned i = 0; i < 6; ++i) { source.QueueSequence = i+1; CHECK(DSA_Add(sector, &source)); }
    memcpy(altered, sector, 512);
    CHECK(!DSA_Add(sector, &source)); CHECK(!memcmp(altered, sector, 512));
    CHECK(DSA_Seal(sector)); CHECK(DSA_CheckData(sector, 3, 7, 1));
    CHECK(DSA_Get(sector, 5, &decoded)); CHECK(decoded.QueueSequence == 6);
    CHECK(!DSA_Get(sector, 6, &decoded));
    Report("PASS: telemetry round trip; six records per sector\r\n");

    Event();
    CHECK(DSA_Encode(&source, frame, sizeof(frame)) == 204);
    CHECK(DSA_Decode(frame, 204, &decoded));
    CHECK(DSA_Encode(&decoded, encoded, sizeof(encoded)) == 204);
    CHECK(!memcmp(frame, encoded, 204));
    CHECK(decoded.Payload.DrivingEvent.End.AtMs == 300);
    CHECK(!memcmp(&source.Payload.DrivingEvent.Event.PeakEstimatedAccelerationMps2,
                  &decoded.Payload.DrivingEvent.Event.PeakEstimatedAccelerationMps2, sizeof(float)));
    CHECK(DSA_Begin(sector, 3, 7, 1));
    CHECK(DSA_Add(sector, &source)); source.QueueSequence = 9;
    CHECK(DSA_Add(sector, &source)); CHECK(!DSA_Add(sector, &source));
    CHECK(DSA_Seal(sector)); CHECK(DSA_CheckData(sector, 3, 7, 1));
    Report("PASS: event round trip; three tags and float bits preserved\r\n");

    CHECK(!DSA_CheckData(sector, 3, 6, 1));
    CHECK(!DSA_CheckData(sector, 2, 7, 1));
    CHECK(!DSA_CheckData(sector, 3, 7, 2));
    /* Flip every individual bit, including CRC bits. Every alteration must fail. */
    for (unsigned bit = 0; bit < 4096; ++bit) {
        memcpy(altered, sector, 512);
        altered[bit/8] ^= (uint8_t)(1U << (bit%8));
        CHECK(!DSA_CheckData(altered, 3, 7, 1));
    }
    /* Model each prefix-length cut during a write to a zero-filled sector.
     * Acceptance is allowed only if the resulting bytes equal the complete write. */
    for (size_t cut = 0; cut <= 512; ++cut) {
        memset(altered, 0, 512); memcpy(altered, sector, cut);
        CHECK(!DSA_CheckData(altered, 3, 7, 1) || !memcmp(altered, sector, 512));
    }
    Report("PASS: stale locations, 4096 bit flips and 513 write cuts\r\n");
    Report("ALL FORMAT TESTS PASSED\r\n");
    return 1;
}

/* Hardware entry point initializes only the clock/UART; host mode optionally
 * writes a 4-sector sample for the independent Python validator/exporter. */
int main(void)
{
#ifdef DSA_STM32_TEST
    Clock_InitPll(PLL_64MHZ);
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    GPIO_InitAlternateF(GPIOA, 2, 1); GPIO_InitAlternateF(GPIOA, 3, 1);
    UART_Init(USART2, 115200, 0);
#endif
    Report("\r\n--- DriveShield Archive Format Test ---\r\n");
    int passed = RunTests();
#ifdef DSA_STM32_TEST
    (void)passed;
    while (1) { /* Keep the one-time report visible; no SD access occurs. */ }
#else
    if (!passed) return 1;
    FILE *sample = fopen("archive_sample.bin", "wb");
    if (!sample) return 2;
    int ok = fwrite(header, 1, 512, sample) == 512 && fwrite(sector, 1, 512, sample) == 512;
    memset(altered, 0, 512);
    ok = ok && fwrite(altered, 1, 512, sample) == 512 && fwrite(altered, 1, 512, sample) == 512;
    if (fclose(sample) != 0) ok = 0;
    return ok ? 0 : 2;
#endif
}
