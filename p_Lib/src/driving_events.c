#include "driving_events.h"
#include "obd2.h"
#include "system_time.h"
#include <stddef.h>

volatile DrivingEventsStats_t drivingEventsStats = {0};

/* This history is separate from the ISR-to-main OBD queue. It retains
 * samples ALREADY consumed by this module for a time-window calculation.
 * Everything in this file is owned by main: no IRQ locks are needed. */
static OBD2_SpeedSample_t history[DRIVING_HISTORY_CAPACITY];
static uint32_t historyCount;
static OBD2_SpeedSample_t previous;
static uint8_t havePrevious;

static DrivingEvent_t active;
static uint8_t releasing;
static uint32_t releaseStartedMs;
static uint32_t eventSequence;

/* A distinct queue for completed EVENTS, not speed samples. */
static DrivingEvent_t events[DRIVING_EVENT_CAPACITY];
static uint32_t eventRead, eventWrite, eventCount;

static DrivingCandidate_t Classify(float rate)
{
    if (rate > DRIVING_ACCEL_KMH_S)
        return DRIVING_CANDIDATE_ACCELERATION;
    if (rate < -DRIVING_BRAKE_KMH_S)
        return DRIVING_CANDIDATE_BRAKING;
    return DRIVING_CANDIDATE_NONE;
}

static float Directed(float rate, DrivingCandidate_t type)
{
    return type == DRIVING_CANDIDATE_BRAKING ? -rate : rate;
}

static void ClearEstimates(void)
{
    drivingEventsStats.CalculationValid = 0U;
    drivingEventsStats.Candidate = DRIVING_CANDIDATE_NONE;
    drivingEventsStats.SpeedChangeKmhPerSec = 0.0f;
    drivingEventsStats.AccelerationMps2 = 0.0f;
    drivingEventsStats.WindowValid = 0U;
    drivingEventsStats.WindowCandidate = DRIVING_CANDIDATE_NONE;
    drivingEventsStats.WindowSlopeKmhPerSec = 0.0f;
    drivingEventsStats.WindowDeltaKmhPerSec = 0.0f;
    drivingEventsStats.WindowSpanMs = 0U;
    drivingEventsStats.WindowSamples = 0U;
}

static void FinishEvent(DrivingEventEnd_t reason)
{
    if (active.Type == DRIVING_CANDIDATE_NONE) return;

    /* EndMs/EndSpeed were retained at the last supporting sample. We do
     * not append release-wait time or an unobserved communication gap. */
    active.EndReason = reason;
    active.Truncated = (reason != DRIVING_END_NORMAL &&
                        reason != DRIVING_END_REVERSAL) ? 1U : 0U;
    active.DurationMs = active.EndMs - active.StartMs;
    active.SpeedChangeKmh = (float)active.EndSpeedKmh -
                           (float)active.StartSpeedKmh;
    drivingEventsStats.EventsFinalized++;

    if (eventCount < DRIVING_EVENT_CAPACITY) {
        events[eventWrite] = active;
        eventWrite = (eventWrite + 1U) % DRIVING_EVENT_CAPACITY;
        eventCount++;
    } else {
        /* Never block detection for a slow consumer. Preserve queued
         * records and explicitly count a discarded new event. */
        drivingEventsStats.EventQueueDrops++;
    }
    active.Type = DRIVING_CANDIDATE_NONE;
    drivingEventsStats.ActiveEvent = DRIVING_CANDIDATE_NONE;
    releasing = 0U;
}

static void ResetEvidence(DrivingEventEnd_t reason)
{
    FinishEvent(reason);
    historyCount = 0U;
    havePrevious = 0U;
    ClearEstimates();
}

void DrivingEvents_Init(void)
{
    DrivingEventsStats_t zero = {0};
    drivingEventsStats = zero;
    historyCount = 0U;
    havePrevious = 0U;
    active.Type = DRIVING_CANDIDATE_NONE;
    releasing = 0U;
    eventSequence = 0U;
    eventRead = eventWrite = eventCount = 0U;
}

uint8_t DrivingEvents_PopEvent(DrivingEvent_t *event)
{
    if (event == NULL || eventCount == 0U) return 0U;
    *event = events[eventRead];
    eventRead = (eventRead + 1U) % DRIVING_EVENT_CAPACITY;
    eventCount--;
    return 1U;
}

static void AddHistory(const OBD2_SpeedSample_t *sample)
{
    /* Keep one sample at/before the one-second boundary. Thus actual
     * span can be 1000..1500 ms; all divisions use that REAL span.
     * Work is bounded by 32 entries, independent of runtime duration. */
    uint32_t remove = 0U;
    while (remove + 1U < historyCount &&
           (uint32_t)(sample->ReceivedMs -
               history[remove + 1U].ReceivedMs) >= DRIVING_WINDOW_MS) {
        remove++;
    }
    if (remove != 0U) {
        for (uint32_t i = remove; i < historyCount; i++)
            history[i - remove] = history[i];
        historyCount -= remove;
    }
    if (historyCount >= DRIVING_HISTORY_CAPACITY) {
        drivingEventsStats.HistoryOverflows++;
        ResetEvidence(DRIVING_END_HISTORY_OVERFLOW);
    }
    history[historyCount++] = *sample;
}

static void EvaluateWindow(const OBD2_SpeedSample_t *current)
{
    uint32_t span = current->ReceivedMs - history[0].ReceivedMs;
    drivingEventsStats.WindowSpanMs = span;
    drivingEventsStats.WindowSamples = historyCount;
    drivingEventsStats.WindowValid = 0U;
    drivingEventsStats.WindowCandidate = DRIVING_CANDIDATE_NONE;
    if (span < DRIVING_WINDOW_MS || span > DRIVING_MAX_WINDOW_MS ||
        historyCount < DRIVING_MIN_WINDOW_SAMPLES) return;

    /* Linear least-squares fit using ACTUAL times. Subtract the oldest
     * timestamp before converting to float: large uptime never enters
     * the regression, and unsigned subtraction permits SysTick wrap. */
    float meanT = 0.0f, meanV = 0.0f;
    uint32_t upSteps = 0U, downSteps = 0U;
    for (uint32_t i = 0U; i < historyCount; i++) {
        meanT += (float)(uint32_t)(history[i].ReceivedMs -
                                  history[0].ReceivedMs) / 1000.0f;
        meanV += (float)history[i].SpeedKmh;
        if (i > 0U) {
            if (history[i].SpeedKmh > history[i - 1U].SpeedKmh) upSteps++;
            if (history[i].SpeedKmh < history[i - 1U].SpeedKmh) downSteps++;
        }
    }
    meanT /= (float)historyCount;
    meanV /= (float)historyCount;

    float numerator = 0.0f, denominator = 0.0f;
    for (uint32_t i = 0U; i < historyCount; i++) {
        float t = (float)(uint32_t)(history[i].ReceivedMs -
                                   history[0].ReceivedMs) / 1000.0f;
        float dt = t - meanT;
        numerator += dt * ((float)history[i].SpeedKmh - meanV);
        denominator += dt * dt;
    }
    if (denominator <= 0.0f) return;

    float slope = numerator / denominator;
    float delta = ((float)current->SpeedKmh -
                   (float)history[0].SpeedKmh) * 1000.0f / (float)span;
    drivingEventsStats.WindowSlopeKmhPerSec = slope;
    drivingEventsStats.WindowDeltaKmhPerSec = delta;
    drivingEventsStats.WindowValid = 1U;

    /* Bench confirmation policy: BOTH estimates cross the same entry
     * threshold and at least two speed-change intervals support it.
     * This rejects a single step followed by a plateau. It is not a
     * claim that two changes prove a physical manoeuvre. There is no
     * additional 300 ms dwell after this one-second evidence window. */
    DrivingCandidate_t candidate = Classify(slope);
    if (candidate != Classify(delta) ||
        (candidate == DRIVING_CANDIDATE_ACCELERATION &&
            upSteps < DRIVING_MIN_SUPPORT_STEPS) ||
        (candidate == DRIVING_CANDIDATE_BRAKING &&
            downSteps < DRIVING_MIN_SUPPORT_STEPS)) {
        candidate = DRIVING_CANDIDATE_NONE;
    }
    drivingEventsStats.WindowCandidate = candidate;

    /* A confirmed opposite direction ends the previous event; there
     * is no blind cooldown hiding the next genuine manoeuvre. */
    if (active.Type != DRIVING_CANDIDATE_NONE &&
        candidate != DRIVING_CANDIDATE_NONE && candidate != active.Type)
        FinishEvent(DRIVING_END_REVERSAL);

    if (active.Type == DRIVING_CANDIDATE_NONE) {
        if (candidate == DRIVING_CANDIDATE_NONE) return;
        DrivingEvent_t next = {0};
        next.Sequence = ++eventSequence;
        next.Type = candidate;
        /* Start is the beginning of the evidence window: an estimate.
         * Consecutive opposite events can have overlapping windows. */
        next.StartMs = history[0].ReceivedMs;
        next.StartSpeedKmh = history[0].SpeedKmh;
        next.ConfirmedMs = current->ReceivedMs;
        next.EndMs = current->ReceivedMs;
        next.EndSpeedKmh = current->SpeedKmh;
        next.PeakEstimatedAccelerationMps2 = slope / 3.6f;
        active = next;
        releasing = 0U;
        drivingEventsStats.ActiveEvent = candidate;
        if (candidate == DRIVING_CANDIDATE_ACCELERATION)
            drivingEventsStats.AccelerationEvents++;
        else drivingEventsStats.BrakingEvents++;
        return;
    }

    float threshold = active.Type == DRIVING_CANDIDATE_ACCELERATION ?
        DRIVING_ACCEL_KMH_S : DRIVING_BRAKE_KMH_S;
    float directedSlope = Directed(slope, active.Type);
    float directedDelta = Directed(delta, active.Type);
    if (directedSlope > Directed(active.PeakEstimatedAccelerationMps2 *
                                3.6f, active.Type))
        active.PeakEstimatedAccelerationMps2 = slope / 3.6f;

    /* Hysteresis + persistence: both estimates must be below half the
     * entry magnitude for 500 ms of valid samples before normal closure.
     * Silence never counts as successful release evidence. */
    if (directedSlope < threshold * DRIVING_RELEASE_FRACTION &&
        directedDelta < threshold * DRIVING_RELEASE_FRACTION) {
        if (releasing == 0U) {
            releasing = 1U;
            releaseStartedMs = current->ReceivedMs;
        } else if ((uint32_t)(current->ReceivedMs - releaseStartedMs) >=
                   DRIVING_RELEASE_MS) {
            FinishEvent(DRIVING_END_NORMAL);
        }
    } else {
        releasing = 0U;
        active.EndMs = current->ReceivedMs;
        active.EndSpeedKmh = current->SpeedKmh;
    }
}

void DrivingEvents_Update(void)
{
    OBD2_SpeedSample_t current;
    if (OBD2_PopSpeedSample(&current) == 0U) {
        if (havePrevious != 0U &&
            (uint32_t)(SystemTime_GetMs() - previous.ReceivedMs) >
                DRIVING_MAX_AGE_MS)
            ResetEvidence(DRIVING_END_DATA_GAP);
        return;
    }
    drivingEventsStats.SamplesProcessed++;
    uint32_t now = SystemTime_GetMs();
    if (current.Valid == 0U ||
        (uint32_t)(now - current.ReceivedMs) > DRIVING_MAX_AGE_MS) {
        drivingEventsStats.StaleSamples++;
        ResetEvidence(DRIVING_END_STALE_SAMPLE);
        return;
    }
    if (havePrevious != 0U) {
        uint32_t elapsed = current.ReceivedMs - previous.ReceivedMs;
        uint32_t step = current.Sequence - previous.Sequence;
        drivingEventsStats.LastIntervalMs = elapsed;
        if (step != 1U) {
            drivingEventsStats.RejectedPairs++;
            drivingEventsStats.SequenceBreaks++;
            ResetEvidence(DRIVING_END_SEQUENCE_LOSS);
        } else if (elapsed < DRIVING_MIN_INTERVAL_MS ||
                   elapsed > DRIVING_MAX_INTERVAL_MS) {
            drivingEventsStats.RejectedPairs++;
            ResetEvidence(elapsed > DRIVING_MAX_INTERVAL_MS ?
                          DRIVING_END_DATA_GAP : DRIVING_END_BAD_TIMING);
        } else {
            float rate = ((float)current.SpeedKmh -
                          (float)previous.SpeedKmh) * 1000.0f / (float)elapsed;
            drivingEventsStats.SpeedChangeKmhPerSec = rate;
            drivingEventsStats.AccelerationMps2 = rate / 3.6f;
            drivingEventsStats.Calculations++;
            drivingEventsStats.CalculationValid = 1U;
            drivingEventsStats.Candidate = Classify(rate);
            if (Classify(rate) == DRIVING_CANDIDATE_ACCELERATION)
                drivingEventsStats.AccelerationCandidatePairs++;
            else if (Classify(rate) == DRIVING_CANDIDATE_BRAKING)
                drivingEventsStats.BrakingCandidatePairs++;
        }
    }
    AddHistory(&current);
    previous = current;
    havePrevious = 1U;
    EvaluateWindow(&current);
}
