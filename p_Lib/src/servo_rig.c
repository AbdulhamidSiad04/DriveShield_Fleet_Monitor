#include "servo_rig.h"
#include <string.h>
/* A check byte detects accidental malformed test frames; not authentication. */
uint8_t Rig_Check(const uint8_t *p, unsigned n)
{
    uint8_t c = 0;
    while (n--)
    {
        c ^= *p++;
        for (unsigned i = 0; i < 8; i++)
            c = (uint8_t)((c & 128) ? (c << 1) ^ 7 : c << 1);
    }
    return c;
}
/* Center is the neutral pulse, not a proven mechanical center on every servo. */
void Rig_Init(ServoRig *r)
{
    memset(r, 0, sizeof(*r));
    r->Position = 1500;
    r->Target = 1500;
}
/* Profile IDs advance modulo 16 bits; STOP bypasses the ordering check. */
int Rig_Command(ServoRig *r, const uint8_t f[8], uint8_t ready)
{
    if (!r || !f || f[0] != 0xd5 || f[1] != 1 || f[2] > 4 || f[5] || f[6] ||
        Rig_Check(f, 7) != f[7])
        return 0;
    if (!f[2])
    {
        r->Phase = RIG_RETURN;
        r->Target = 1500;
        r->MaxStep = 18;
        r->Acceleration = 6;
        r->Ticks = 0;
        r->Stopped = 1;
        return 1;
    }
    uint16_t id = (uint16_t)((uint16_t)f[3] | ((uint16_t)f[4] << 8));
    uint16_t delta = (uint16_t)(id - r->LastId);
    if (!ready || r->Phase != RIG_IDLE || (r->HaveId && (!delta || delta >= 32768)))
        return 0;
    r->LastId = r->SweepId = id;
    r->HaveId = 1;
    r->Stopped = 0;
    r->Ticks = 0;
    r->Target = (f[2] == 1 || f[2] == 3) ? 600 : 2400;
    r->MaxStep = 18;
    r->Acceleration = 6;
    r->Hold = (f[2] <= 2) ? 72 : 18;
    r->Phase = RIG_POSITION;
    return 1;
}
/* Acceleration-limited discrete profile; braking distance controls deceleration.
 * Clamp the endpoint so rounding never commands beyond 600..2400 us. */
static int Move(ServoRig *r)
{
    int32_t distance = r->Target - r->Position, sign = distance >= 0 ? 1 : -1;
    int32_t absolute = distance >= 0 ? distance : -distance;
    int32_t speed = r->Velocity >= 0 ? r->Velocity : -r->Velocity;
    int32_t desired = sign * r->MaxStep;
    if (absolute <= speed * speed / (2 * r->Acceleration) + speed)
        desired = 0;
    if (r->Velocity < desired)
    {
        r->Velocity += r->Acceleration;
        if (r->Velocity > desired)
            r->Velocity = desired;
    }
    else if (r->Velocity > desired)
    {
        r->Velocity -= r->Acceleration;
        if (r->Velocity < desired)
            r->Velocity = desired;
    }
    if (!r->Velocity && absolute)
    {
        r->Velocity = sign * r->Acceleration;
    }
    int32_t step = r->Velocity;
    if ((step >= 0 ? step : -step) >= absolute && step * sign >= 0)
    {
        r->Position = r->Target;
        r->Velocity = 0;
        return 1;
    }
    r->Position += step;
    if (r->Position < 600)
        r->Position = 600;
    if (r->Position > 2400)
        r->Position = 2400;
    return 0;
}
/* One tick is exactly one timer update. Main-loop jitter does not stretch sweeps. */
uint16_t Rig_Tick(ServoRig *r)
{
    if (r->Phase == RIG_IDLE)
        return (uint16_t)r->Position;
    if (++r->Ticks > 500 && r->Phase != RIG_RETURN)
    {
        r->Phase = RIG_RETURN;
        r->Target = 1500;
        r->MaxStep = 18;
        r->Acceleration = 6;
        r->Stopped = 1;
    }
    switch (r->Phase)
    {
    case RIG_POSITION:
        if (Move(r))
        {
            r->Phase = RIG_SETTLE;
            r->Ticks = 0;
        }
        break;
    case RIG_SETTLE:
        if (r->Ticks >= 75)
        {
            r->Target = r->Position == 600 ? 2400 : 600;
            r->MaxStep = (int32_t)r->Hold;
            r->Acceleration = r->MaxStep == 72 ? 18 : 6;
            r->Phase = RIG_SWEEP;
            r->Ticks = 0;
        }
        break;
    case RIG_SWEEP:
        if (Move(r))
        {
            r->Phase = RIG_HOLD;
            r->Ticks = 0;
        }
        break;
    case RIG_HOLD:
        if (r->Ticks >= 75)
        {
            r->Phase = RIG_RETURN;
            r->Target = 1500;
            r->MaxStep = 18;
            r->Acceleration = 6;
        }
        break;
    case RIG_RETURN:
        if (Move(r))
        {
            r->Phase = RIG_IDLE;
            ++r->Completed;
        }
        break;
    default:
        Rig_Init(r);
        break;
    }
    return (uint16_t)r->Position;
}
