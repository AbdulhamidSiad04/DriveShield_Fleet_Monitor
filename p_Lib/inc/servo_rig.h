#ifndef SERVO_RIG_H
#define SERVO_RIG_H
#include <stdint.h>
enum
{
    RIG_IDLE,
    RIG_POSITION,
    RIG_SETTLE,
    RIG_SWEEP,
    RIG_HOLD,
    RIG_RETURN
};
typedef struct
{
    uint32_t Phase, Ticks, Hold, Completed, Stopped;
    uint16_t SweepId, LastId;
    int32_t Position, Velocity, Target, MaxStep, Acceleration;
    uint8_t HaveId;
} ServoRig;
/* CRC-8 polynomial 0x07, initial zero, covers bytes 0..6. */
uint8_t Rig_Check(const uint8_t *, unsigned length);
/* Call before enabling the 20 ms timer. All profile units are PWM microseconds. */
void Rig_Init(ServoRig *);
/* Main-loop call must hold a short critical section against the timer ISR.
 * STOP is valid regardless of ID/calibration; duplicates cannot restart motion.
 * Returns 1 accepted, 0 malformed/stale/busy/unready. */
int Rig_Command(ServoRig *, const uint8_t frame[8], uint8_t ready);
/* Timer ISR only: bounded integer work, no I2C/SD/UART/CAN; returns pulse width.
 * Deadline recovery works even when main-loop servicing is stalled. */
uint16_t Rig_Tick(ServoRig *);
#endif
