#ifndef DRIVING_EVENTS_H
#define DRIVING_EVENTS_H

#include <stdint.h>

//Classification of the latest accepted acceleration calculation
//A candidate means one sample pair crossed a threshold.
//Not yet a confirmed or recorded driving event.
typedef enum
{
    DRIVING_CANDIDATE_NONE = 0,
    DRIVING_CANDIDATE_ACCELERATION,
    DRIVING_CANDIDATE_BRAKING
} DrivingCandidate_t;

//Results and counters used to inpect the dectector
//This struct is updated by main-loop code through
//DrivingEvents_Update()
typedef struct 
{
    //Number of samples removed from the speed queue
    uint32_t SamplesProcessed;

    //Number of sample pairs accepted for calculation
    uint32_t Calculations;

    //Number of examined pairs rejected due to their sequence numbers were not consecutive
    //or their time interval was too short or their time interval was too long
    uint32_t RejectedPairs;

    //Number of accepted sample pairs that crossed each threshold.

    uint32_t AccelerationCandidatePairs;
    uint32_t BrakingCandidatePairs;
    
    //Timer between most recent examined sample pair
    uint32_t LastIntervalMs;
    
    //Rate of speed change in km/h per second
    float SpeedChangeKmhPerSec;

    //Same acceleration in metres per second squared
    float AccelerationMps2; // SpeedChangeKmpPerSec / 3.6

    //1 : Calculation passed our checks and remains fresh
    //0 : No usable current calculation is available 
    uint8_t CalculationValid;

    //Threshold classification for the current calculation
    DrivingCandidate_t Candidate;
}DrivingEventsStats_t;

extern volatile DrivingEventsStats_t drivingEventsStats;

/**
 * @brief 
 * Reset detector counters and discard its previous-sample behaviour
 * 
 * Call once during the startup before DrivingEvents_Update()
 * 
 */
void DrivingEvents_Init(void);


/**
 * @brief 
 * Process at most one queued speed sample.
 * If no sample is available, check whether the previous input has become
 * stable, then return.
 */
void DrivingEvents_Update(void);
#endif