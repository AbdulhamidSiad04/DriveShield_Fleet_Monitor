#include "driving_events.h"
#include "obd2.h"
#include "system_time.h"

//Initial bench-test limits for the time BETWEEN two Samples.
//A very short interval makes the integet speed changes produce
//Large calculated rates, so intervals below 50 ms are rejected.

//A very long interval does not provide the short-term detail 
//we want for this detector, so intervals above 500ms are rejected.

//These are initial settings to validate against actual samling behaviour
//not universal vehicle requirements.

#define SPEED_MIN_INTERVAL_MS  50U
#define SPEED_MAX_INTERVAL_MS 500U

//This differs from the interval between samples
//Interval: time separating two measurements.
//Age : time from a measurement to the current time.
#define SPEED_MAX_AGE_MS      500U

//Project thresholds in km/h per second
//Acceleration: rate must be greater than +15.
//Braking:      rate must be less than -17.

#define ACCELERATION_THRESHOLD_KMH_S 15.0f
#define BRAKING_THRESHOLD_KMH_S      17.0f

//Public stats and current result
volatile DrivingEventsStats_t drivingEventsStats = {0};

//Private baseline for the next calculation
static OBD2_SpeedSample_t previousSample;

static uint8_t havePreviousSample = {0};

/**
 * @brief 
 * Clear the current calculation and candidate
 * 
 */
static void InvalidateCalculation(void)
{
    drivingEventsStats.CalculationValid = 0U;
    drivingEventsStats.Candidate = DRIVING_CANDIDATE_NONE;

    drivingEventsStats.SpeedChangeKmhPerSec = 0.0f;
    drivingEventsStats.AccelerationMps2 = 0.0f;

}

void DrivingEvents_Init(void)
{
    havePreviousSample = 0U;

    drivingEventsStats.SamplesProcessed = 0U;
    drivingEventsStats.Calculations = 0U;
    drivingEventsStats.RejectedPairs = 0U;
    drivingEventsStats.LastIntervalMs = 0U;
    drivingEventsStats.AccelerationCandidatePairs = 0U;
    drivingEventsStats.BrakingCandidatePairs = 0U;
    InvalidateCalculation();
}

void DrivingEvents_Update(void)
{
    //Local copy of one queued sample.
    OBD2_SpeedSample_t currentSample;

    //Attempt to remove the oldest queued sample
    if(OBD2_PopSpeedSample(&currentSample) == 0U)
    {
        uint32_t nowMs = SystemTime_GetMs();

         /*
         * Even with no new samples, the last result must
         * eventually expire if the ECU stops responding.
         *
         * Unsigned subtraction handles counter rollover
         * for elapsed intervals shorter than a full wrap.
         */
        if(havePreviousSample != 0U && 
            (uint32_t)(nowMs - previousSample.ReceivedMs) > SPEED_MAX_AGE_MS)
        {
            havePreviousSample = 0U;
            InvalidateCalculation();
        }
        return;
    }

    //Count every sample removed from the queue, including rejected ones
    drivingEventsStats.SamplesProcessed++;

    //Read time after obtaining the sample
    uint32_t nowMs = SystemTime_GetMs();

    //Reject an invalid sample or one that waited too long
    //before being processed.
    if (currentSample.Valid == 0U ||
        (uint32_t)(nowMs - currentSample.ReceivedMs) >
            SPEED_MAX_AGE_MS)
    {
        havePreviousSample = 0U;
        InvalidateCalculation();
        return;
    }

    // One speed measurement cannot tell us acceleration.
    if (havePreviousSample == 0U)
    {
        previousSample = currentSample;
        havePreviousSample = 1U;

        InvalidateCalculation();
        return;
    }
    //Use the samples' original reception timestamps.

    uint32_t elapsedMs = currentSample.ReceivedMs - previousSample.ReceivedMs;
    
    //Consecutive samples have a sequence difference of 1.
    //A larger difference indicates missing samples, such
    //as samples discarded while the queue was full.
    uint32_t sequenceStep = currentSample.Sequence - previousSample.Sequence;

    drivingEventsStats.LastIntervalMs = elapsedMs;

     if (sequenceStep != 1U ||
        elapsedMs < SPEED_MIN_INTERVAL_MS ||
        elapsedMs > SPEED_MAX_INTERVAL_MS)
    {
        drivingEventsStats.RejectedPairs++;

        //This sample is fresh, but the pair is unsuitable.
        //Keep the current sample as the next baseline.
        previousSample = currentSample;

        InvalidateCalculation();
        return;
    }
    float speedDifferenceKmh =
        (float)currentSample.SpeedKmh -
        (float)previousSample.SpeedKmh;

    float speedChangeKmhPerSec =
        speedDifferenceKmh * 1000.0f / (float)elapsedMs;

    float accelerationMps2 =
        speedChangeKmhPerSec / 3.6f;

    drivingEventsStats.SpeedChangeKmhPerSec =
        speedChangeKmhPerSec;
    
    drivingEventsStats.AccelerationMps2 =
    accelerationMps2;

    drivingEventsStats.Calculations++;
    drivingEventsStats.CalculationValid = 1U;

    if (speedChangeKmhPerSec >
        ACCELERATION_THRESHOLD_KMH_S)
    {
        drivingEventsStats.Candidate =
            DRIVING_CANDIDATE_ACCELERATION;
        drivingEventsStats.AccelerationCandidatePairs++;
    }
    else if (speedChangeKmhPerSec <
             -BRAKING_THRESHOLD_KMH_S)
    {
        drivingEventsStats.Candidate =
            DRIVING_CANDIDATE_BRAKING;
        drivingEventsStats.BrakingCandidatePairs++;
    }
    else
    {
        drivingEventsStats.Candidate =
            DRIVING_CANDIDATE_NONE;
    }
    //Advance the baseline
    //i.e., with samples A, B, C:
    //first calculate A -> B, then calculate B -> C.
    previousSample = currentSample;
}