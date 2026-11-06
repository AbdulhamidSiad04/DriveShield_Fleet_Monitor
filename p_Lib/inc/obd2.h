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

// Expose the global telemetry struct
extern volatile OBD2_Telemetry_t vehicleData;
extern volatile OBD2_Diagnostics_t vehicleDiagnostics;
extern volatile uint32_t speedResponseCount;

uint8_t OBD2_RequestPID(uint8_t pid);
void OBD2_ParseResponse(CAN_Frame_t *frame);
uint32_t OBD2_GetRPM(void);
uint32_t OBD2_GetSpeed(void);
uint8_t OBD2_RequestStoredDTCs(void);
void PrintDiagnostics(void);
uint8_t OBD2_RequestClearDiagnostics(void);
#endif