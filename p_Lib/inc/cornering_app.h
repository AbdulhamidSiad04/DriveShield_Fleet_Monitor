#ifndef CORNERING_APP_H
#define CORNERING_APP_H
#include "imu_acquisition.h"
#include "record_types.h"
/* Counters describe real work/errors, never fabricated success scenarios. */
typedef struct
{
    ImuHealth Imu;
    uint32_t Events, Queued, EventDrops, Pending, CommandsAccepted, CommandsRejected;
    uint32_t CommandDrops, CaptureDrops, MaxServiceGapMs, RigPhase, SweepId;
    TaggedCornerEvent LastEvent;
} CornerAppDebug;
extern volatile CornerAppDebug cornerAppDebug;
/* Initialize after blocking startup work; call Update once every main-loop pass. */
void CornerApp_Init(uint32_t now);
void CornerApp_Update(uint32_t now);
/* CAN ISR only copies a bounded frame. No sensor work or event fabrication here. */
void CornerApp_OnCanISR(const uint8_t *bytes, uint8_t length);
#endif
