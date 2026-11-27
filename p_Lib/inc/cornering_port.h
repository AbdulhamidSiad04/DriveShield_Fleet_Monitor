#ifndef CORNERING_PORT_H
#define CORNERING_PORT_H
#include <stdint.h>
#include "servo_rig.h"
void CornerPort_Init(void);
int CornerPort_Transfer(void *, uint8_t, uint8_t *, uint8_t, uint8_t, uint32_t);
void CornerPort_Abort(void *);
/* Critical-section wrappers own shared timer/main state. */
int CornerPort_Command(const uint8_t frame[8], uint8_t ready);
void CornerPort_RigSnapshot(ServoRig *out);
#endif
