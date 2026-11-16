/*********************************************************************

File    : main.c
Program : CMPE2965 DriveShield
Author  : Abdulhamid Siad
Purpose : servo cornering rig test, sweeps the stick at set speeds and checks
          the imu against physics (a = w^2 r) and the cornering detector
          against what it should do at each speed
Date    : Nov-08-26

Revision History:
Nov-08-26  moved to g031k8, added servo pwm on tim3
Nov-15-26  controlled sweeps at 3 speeds, cornering detector on lateral + yaw,
           predicted vs measured and pass/fail printed per sweep

*/

/********************************************************************
  Defines
********************************************************************/

#define OUTPUT_MODE   0     // 0 = tera term results, 1 = csv every sample for serialplot
#define ARM_R_MM      170   // servo shaft center to imu chip center in mm, measured Nov-15-26
#define LAT_AXIS_Y    1     // 1 = lateral is ay (stick along the board's y), 0 = use ax
#define CAL_TRIES     5     // give up on gyro cal after this many bumped tries
#define ODR_HZ        104   // imu sample rate

// timer ticks are 1 us so all the servo numbers are straight microseconds
#define SERVO_PERIOD_US  20000   // 20 ms = 50 hz, what hobby servos expect
#define SERVO_CENTER_US  1500
#define SERVO_MIN_US     600
#define SERVO_MAX_US     2400
#define SERVO_RANGE_US   (SERVO_MAX_US - SERVO_MIN_US)   // 1800 us, about 180 deg
#define PAUSE_TICKS      75      // 75 x 20 ms = 1.5 s holding still between sweeps
#define SWEEPS_PER_TEST  4       // 2 each direction
#define NUM_TESTS        3

// cornering rule from the spec
#define LAT_ON_MG     400        // lateral acceleration needed to start an event
#define LAT_OFF_MG    300        // event ends when it drops below this
#define YAW_ON_MDPS   10000      // 10 dps of yaw needed, proves it's actually turning
#define MIN_SAMPLES   31         // 31 samples at 104 hz = about 300 ms

#define ABS(x)  ((x) < 0 ? -(x) : (x))

/********************************************************************
  Default includes
********************************************************************/
#include "stm32g0b1xx.h"
#include <stdio.h>
#include <stdint.h>
#include "gpio.h"
#include "usart.h"
#include "i2c.h"
#include "timer.h"
#include "ASM330LHB.h"

/*********************************************************************
  Local Prototypes
*********************************************************************/

void Servo_Init(void);
void Servo_WriteUs(int us);
void Servo_WaitMs(int ms);
int32_t ExpectedLat_mg(int32_t dps);

/*********************************************************************
  Global variables
*********************************************************************/

char buf[200];   // sprintf builds the line here, then usart sends it

// each test is one sweep speed. ticks = how many 20 ms steps to cross the full range
typedef struct
{
  const char *name;
  int ticks;
  int expectEvent;   // 1 = detector should flag it, 0 = should ignore it
} SweepTest;

SweepTest tests[NUM_TESTS] =
{
  { "SHARP ",  25, 1 },   // 0.5 s sweep, about 360 dps
  { "MEDIUM",  45, 0 },   // 0.9 s sweep, about 200 dps
  { "GENTLE", 100, 0 },   // 2.0 s sweep, about 90 dps
};

/*********************************************************************
  Main entry
*********************************************************************/

int main(void) {
/********************************************************************
 One-time Initializations
********************************************************************/
  _USART_Init_USART2(SystemCoreClock, 115200);

  Servo_Init();
  _USART_TxString(USART2, "servo ready, centered\r\n");
  Servo_WaitMs(1000);   // let it get to center before anything else

  // i2c1 pins: pb8 = scl, pb9 = sda, af6, open-drain
  _GPIO_ClockEnable(GPIOB);
  GPIO_InitAlternateF(GPIOB, 8, 6);
  GPIO_InitAlternateF(GPIOB, 9, 6);
  GPIO_SetPull(GPIOB, 8, 1);   // internal pull-up on scl
  GPIO_SetPull(GPIOB, 9, 1);   // internal pull-up on sda
  GPIO_SetOpenDrain(GPIOB, 8);
  GPIO_SetOpenDrain(GPIOB, 9);

  I2C_Init(I2C1, I2C_Standard);
  utiDelay(50);   // imu turn-on time is 35 ms

  if (!IMU_Init())
  {
    _USART_TxString(USART2, "IMU init FAILED, stopping. check wiring and reset\r\n");
    while (1) { }   // no point running the test without the imu
  }
  _USART_TxString(USART2, "IMU init OK\r\n");

  // servo is holding center here so the stick is still during the cal
  _USART_TxString(USART2, "Keep rig still, calibrating gyro...\r\n");

  int tries = 0;
  int calOK = 0;
  while (tries < CAL_TRIES)
  {
    if (IMU_CalibrateGyro(208))   // 208 samples = 2 s at 104 hz
    {
      calOK = 1;
      break;
    }
    tries++;
    _USART_TxString(USART2, "Rig moved, retrying...\r\n");
  }
  if (!calOK)
  {
    _USART_TxString(USART2, "Gyro cal FAILED, running with no bias correction\r\n");
  }

  int32_t bx, by, bz;
  IMU_GetGyroBias(&bx, &by, &bz);
  sprintf(buf, "Gyro bias (mdps): x=%ld y=%ld z=%ld\r\n", (long)bx, (long)by, (long)bz);
  _USART_TxString(USART2, buf);

  // lateral offset at rest: if the holder is tilted a bit, gravity leaks in, so subtract it
  IMU_Data d;
  int32_t latSum = 0;
  int got = 0;
  while (got < ODR_HZ)   // 1 s of samples
  {
    if (IMU_DataReady() && IMU_Read(&d))
    {
      latSum += LAT_AXIS_Y ? d.ay : d.ax;
      got++;
    }
  }
  int32_t latOff = latSum / ODR_HZ;
  sprintf(buf, "Lateral offset at rest: %ld mg (subtracted)\r\n", (long)latOff);
  _USART_TxString(USART2, buf);

  sprintf(buf, "r = %d mm, threshold %d mg + %d dps for %d ms\r\n",
          ARM_R_MM, LAT_ON_MG, YAW_ON_MDPS / 1000, MIN_SAMPLES * 1000 / ODR_HZ);
  _USART_TxString(USART2, buf);

#if OUTPUT_MODE == 1
  _USART_TxString(USART2, "n,servo_us,lat_mg,yaw_dps,expected_mg\r\n");
#endif

  // servo state
  int pos = SERVO_MIN_US;
  int target = SERVO_MAX_US;
  int step = 0;
  int sweeping = 0;            // 1 = moving, 0 = holding still
  int pauseLeft = PAUSE_TICKS;
  int firstPause = 1;          // nothing to report before the first sweep
  int done = 0;
  int testIdx = 0;
  int sweepNum = 0;
  int passCount = 0;
  int totalCount = 0;

  Servo_WriteUs(pos);          // go to the start end and settle during the first pause

  // filtered signals, smooths out servo jitter (each sample moves 1/4 of the way)
  int32_t latF = 0;
  int32_t gzF = 0;

  // per sweep results
  int32_t peakGzAbs = 0;
  int32_t peakGz = 0;
  int32_t latAtPeak = 0;
  int32_t peakLatAbs = 0;
  int runCount = 0;
  int inEvent = 0;
  int longestRun = 0;
  int eventFired = 0;

  unsigned long n = 0;

  /********************************************************************
    Infinite Loop
  ********************************************************************/
  while(1)
  {
    // ---------------- imu sample ----------------
    if (IMU_DataReady() && IMU_Read(&d))
    {
      n++;
      int32_t lat = (LAT_AXIS_Y ? d.ay : d.ax) - latOff;
      latF += (lat - latF) / 4;
      gzF += (d.gz - gzF) / 4;

      int32_t la = ABS(latF);
      int32_t ga = ABS(gzF);

      // peaks for the physics check
      if (ga > peakGzAbs)
      {
        peakGzAbs = ga;
        peakGz = gzF;
        latAtPeak = latF;   // lateral at the fastest point, compared to w^2 r
      }
      if (la > peakLatAbs)
      {
        peakLatAbs = la;
      }

      // cornering detector: high lateral AND turning AND long enough
      if (!inEvent)
      {
        if (la >= LAT_ON_MG && ga >= YAW_ON_MDPS)
        {
          inEvent = 1;
          runCount = 1;
        }
      }
      else
      {
        if (la >= LAT_OFF_MG && ga >= YAW_ON_MDPS)
        {
          runCount++;
        }
        else
        {
          if (runCount > longestRun) longestRun = runCount;
          if (runCount >= MIN_SAMPLES)
          {
            eventFired = 1;
#if OUTPUT_MODE == 0
            sprintf(buf, "#CORNER  peak lat=%ld mg, peak yaw=%ld dps, duration=%d ms\r\n",
                    (long)peakLatAbs, (long)(peakGzAbs / 1000), runCount * 1000 / ODR_HZ);
            _USART_TxString(USART2, buf);
#endif
          }
          inEvent = 0;
          runCount = 0;
        }
      }

#if OUTPUT_MODE == 1
      sprintf(buf, "%lu,%d,%ld,%ld,%ld\r\n", n, pos, (long)latF, (long)(gzF / 1000),
              (long)ExpectedLat_mg(gzF / 1000));
      _USART_TxString(USART2, buf);
#endif
    }

    // ---------------- servo, every 20 ms tick ----------------
    if (TIM3->SR & TIM_SR_UIF)
    {
      TIM3->SR = ~TIM_SR_UIF;   // clear the overflow flag

      if (done)
      {
        // finished, just hold center
      }
      else if (sweeping)
      {
        pos += step;
        if ((step > 0 && pos >= target) || (step < 0 && pos <= target))
        {
          pos = target;
          sweeping = 0;
          pauseLeft = PAUSE_TICKS;   // hold still so the event can finish before reporting
        }
        Servo_WriteUs(pos);
      }
      else if (--pauseLeft <= 0)
      {
        if (!firstPause)
        {
          // close an event that was still open, shouldn't happen after 1.5 s still
          if (inEvent)
          {
            if (runCount > longestRun) longestRun = runCount;
            if (runCount >= MIN_SAMPLES) eventFired = 1;
            inEvent = 0;
            runCount = 0;
          }

          SweepTest *t = &tests[testIdx];
          int32_t cmdDps = 180L * 1000 / (t->ticks * 20);   // assumes 600 to 2400 us = 180 deg
          int32_t gzDps = peakGzAbs / 1000;
          int32_t physics = ExpectedLat_mg(gzDps);
          int32_t errPct = physics ? (ABS(latAtPeak) - physics) * 100 / physics : 0;
          int pass = (eventFired == t->expectEvent);

          totalCount++;
          if (pass) passCount++;

#if OUTPUT_MODE == 0
          sprintf(buf, "%s #%d to %dus | cmd %ld dps pred %ld mg | gz peak %ld dps, lat there %ld mg, physics %ld mg (%+ld%%)\r\n",
                  t->name, sweepNum + 1, pos, (long)cmdDps, (long)ExpectedLat_mg(cmdDps),
                  (long)(peakGz / 1000), (long)latAtPeak, (long)physics, (long)errPct);
          _USART_TxString(USART2, buf);
          sprintf(buf, "        peak lat %ld mg, longest above thr %d ms | event %s, expected %s -> %s\r\n",
                  (long)peakLatAbs, longestRun * 1000 / ODR_HZ,
                  eventFired ? "YES" : "no ", t->expectEvent ? "YES" : "no ",
                  pass ? "PASS" : "FAIL");
          _USART_TxString(USART2, buf);
#endif

          sweepNum++;
          if (sweepNum >= SWEEPS_PER_TEST)
          {
            sweepNum = 0;
            testIdx++;
          }
        }
        firstPause = 0;

        if (testIdx >= NUM_TESTS)
        {
          done = 1;
          Servo_WriteUs(SERVO_CENTER_US);
#if OUTPUT_MODE == 0
          sprintf(buf, "#DONE  %d of %d sweeps passed. reset to run again\r\n", passCount, totalCount);
          _USART_TxString(USART2, buf);
#endif
        }
        else
        {
          // start the next sweep toward the other end
          target = (pos == SERVO_MIN_US) ? SERVO_MAX_US : SERVO_MIN_US;
          step = SERVO_RANGE_US / tests[testIdx].ticks;
          if (target < pos) step = -step;

          peakGzAbs = 0;
          peakGz = 0;
          latAtPeak = 0;
          peakLatAbs = 0;
          longestRun = 0;
          eventFired = 0;
          sweeping = 1;
        }
      }
    }
  }
}

/********************************************************************
  Functions
********************************************************************/

void Servo_Init(void)
{
  _GPIO_ClockEnable(GPIOA);
  GPIO_InitAlternateF(GPIOA, 6, 1);   // pa6 = tim3_ch1 on af1, servo signal wire goes here

  Timer_Init(TIM3, (SystemCoreClock / 1000000u) - 1u, SERVO_PERIOD_US - 1u);   // 1 mhz tick, 20 ms period
  Timer_SetupChannel(TIM3, TimCCR1, Pwm1);   // pin stays high for ccr ticks then goes low
  Timer_WriteCCR(TIM3, TimCCR1, SERVO_CENTER_US);   // start in the middle so it doesn't slam on power up
  Timer_SetEnable(TIM3, 1);
}

void Servo_WriteUs(int us)
{
  if (us < SERVO_MIN_US) us = SERVO_MIN_US;   // clamp so a bad number can't drive it into the end stop
  if (us > SERVO_MAX_US) us = SERVO_MAX_US;
  Timer_WriteCCR(TIM3, TimCCR1, (uint32_t)us);
}

void Servo_WaitMs(int ms)
{
  for (int i = 0; i < ms / 20; i++)   // tim3 overflows every 20 ms, so count those
  {
    TIM3->SR = ~TIM_SR_UIF;                 // clear the overflow flag
    while (!(TIM3->SR & TIM_SR_UIF)) { }    // wait for the next 20 ms tick
  }
}

// a = w^2 r, in mg, from yaw in dps and r in mm
// w (rad/s) = dps * pi/180, a (mg) = w^2 * r_mm / 9.81, so a = dps^2 * r_mm / 32204
int32_t ExpectedLat_mg(int32_t dps)
{
  int64_t v = (int64_t)dps * dps * ARM_R_MM;
  return (int32_t)(v / 32204);
}

/********************************************************************
  ISRs
********************************************************************/

// none yet

/*************************** End of file ****************************/