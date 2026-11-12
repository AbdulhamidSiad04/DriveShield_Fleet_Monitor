#ifndef OBD2_H
#define OBD2_H

#include <stdint.h>
#include "fdcan_driver.h"

#define OBD2_MAX_STORED_DTCS 2U

typedef struct 
{
    uint32_t EngineRPM;
    uint32_t Speed_kmh;
    uint8_t  EngineLoad_pct;
    int16_t  CoolantTemp_C;
    
} OBD2_Telemetry_t;

typedef struct
{
    uint16_t Codes[OBD2_MAX_STORED_DTCS];
    uint8_t Count;
    uint32_t ResponseCount;
    uint8_t MilOn;
    uint8_t ReportedStoredCount;
    uint8_t ReadinessB;
    uint8_t ReadinessC;
    uint8_t ReadinessD;
    uint32_t StatusResponseCount;
    uint32_t ClearResponseCount;
} OBD2_Diagnostics_t;

typedef struct 
{
    uint32_t SpeedKmh;

    //Systick time when the valid response was processed.
    uint32_t ReceivedMs;

    //Increases for every valid speed response
    uint32_t Sequence;

    //Zero untill first valid speed response arrives.
    uint8_t Valid;
}OBD2_SpeedSample_t;

typedef enum
{
    OBD2_RESPONSE_SUPPORTED_PIDS = 0,
    OBD2_RESPONSE_STATUS,
    OBD2_RESPONSE_RPM,
    OBD2_RESPONSE_SPEED,
    OBD2_RESPONSE_LOAD,
    OBD2_RESPONSE_COOLANT,
    OBD2_RESPONSE_STORED_DTCS,
    OBD2_RESPONSE_CLEAR,
    OBD2_RESPONSE_COUNT
} OBD2_ResponseType_t;

uint32_t OBD2_GetResponseCount(OBD2_ResponseType_t response);
// Expose the global telemetry struct
extern volatile OBD2_Telemetry_t vehicleData;
extern volatile OBD2_Diagnostics_t vehicleDiagnostics;
extern volatile uint32_t speedResponseCount;

uint8_t OBD2_RequestPID(uint8_t pid);
void OBD2_ParseResponse(CAN_Frame_t *frame);
uint32_t OBD2_GetRPM(void);
uint32_t OBD2_GetSpeed(void);
uint8_t OBD2_RequestStoredDTCs(void);
uint8_t OBD2_RequestClearDiagnostics(void);

/**
 * @brief 
 * Return a consistent copy of the latest speed sample.
 * Call for main-loop code. 
 * @param sample 
 */
void OBD2_GetSpeedSample(OBD2_SpeedSample_t *sample);

/**
 * @brief 
 * Copy and remove the oldest queued speed sample.
 * Returns 1 when a sample was available, otherwise 0
 * 
 * Only the acquisition/event-processing code should consume this queue
 * Debug output uses OBD2_GetSpeedSample().
 * @param sample 
 * @return uint8_t 
 */
uint8_t OBD2_PopSpeedSample(OBD2_SpeedSample_t *sample);

/**
 * @brief 
 * Number of new samples discarded because the queue was full
 * @return uint32_t 
 */
uint32_t OBD2_GetSpeedQueueDrops(void);
#endif