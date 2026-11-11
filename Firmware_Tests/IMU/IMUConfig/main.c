/*********************************************************************

File    : main.c
Program : CMPE2965 DriveShield
Author  : Abdulhamid Siad
Purpose : servo cornering rig, swings the stick with pwm and streams imu data
Date    : Nov-08-26

Revision History:
Nov-08-26  moved to g031k8, added servo pwm on tim3

*/

/********************************************************************
  Defines
********************************************************************/

#define PRINT_EVERY  10    // 1 = all 104/s for logging, 10 = ~10 lines/s to read
#define CAL_TRIES    5     // give up on gyro cal after this many bumped tries

// timer ticks are 1 us so all the servo numbers are straight microseconds
#define SERVO_PERIOD_US  20000   // 20 ms = 50 hz, what hobby servos expect
#define SERVO_CENTER_US  1500
#define SERVO_MIN_US     600
#define SERVO_MAX_US     2400
#define SWING_SAMPLES    104     // swing every 104 imu samples = 1 s at 104 hz
#define SWING_MS         1000    // only used if the imu is dead and it's servo only

/********************************************************************
  Default includes
********************************************************************/
#include "stm32g0b1xx.h"   
#include <stdio.h>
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
void Servo_Swing(void);
void Servo_WaitMs(int ms);
/*********************************************************************
  Global variables
*********************************************************************/

char buf[96];      // sprintf builds the line here, then usart sends it
int servoSide = 0; // which end the servo went to last, flips every swing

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
    _USART_TxString(USART2, "IMU init FAILED, servo only mode\r\n");
    while (1)   // no imu, keep swinging anyway so the motor can still be tested
    {
      Servo_Swing();
      Servo_WaitMs(SWING_MS);
    }
  }
  _USART_TxString(USART2, "IMU init OK\r\n");

  // servo is holding center here so the stick is still during the cal
  _USART_TxString(USART2, "Keep board still, calibrating gyro...\r\n");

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
    _USART_TxString(USART2, "Board moved, retrying...\r\n");
  }

  if (!calOK)
  {
    _USART_TxString(USART2, "Gyro cal FAILED, running with no bias correction\r\n");   // bias stays 0, keeps going
  }

  int32_t bx, by, bz;
  IMU_GetGyroBias(&bx, &by, &bz);
  sprintf(buf, "Gyro bias (mdps): x=%ld y=%ld z=%ld\r\n", (long)bx, (long)by, (long)bz);
  _USART_TxString(USART2, buf);

  _USART_TxString(USART2, "n,ax_mg,ay_mg,az_mg,gx_mdps,gy_mdps,gz_mdps\r\n");

  IMU_Data d;
  unsigned long n = 0;

  /********************************************************************
    Infinite Loop
  ********************************************************************/
  while(1)
  {
    if (IMU_DataReady() && IMU_Read(&d))
    {
      n++;

      if (n % SWING_SAMPLES == 0)   // timed off imu samples so the loop never blocks
      {
        Servo_Swing();
      }

      if (n % PRINT_EVERY == 0)
      {
        sprintf(buf, "ACC ax=%ld ay=%ld az=%ld  |  GYRO gx=%ld gy=%ld gz=%ld\r\n",
                (long)d.ax, (long)d.ay, (long)d.az,
                (long)d.gx, (long)d.gy, (long)d.gz);

        // csv version for logging, swap with the one above and set PRINT_EVERY to 1
        //sprintf(buf, "%lu,%ld,%ld,%ld,%ld,%ld,%ld\r\n", n,
        //        (long)d.ax, (long)d.ay, (long)d.az,
        //        (long)d.gx, (long)d.gy, (long)d.gz);
        _USART_TxString(USART2, buf);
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

  Timer_Init(TIM3, (SystemCoreClock / 1000000u) - 1u, SERVO_PERIOD_US - 1u);   // psc gives a 1 mhz tick, arr gives the 20 ms period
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

void Servo_Swing(void)
{
  servoSide = !servoSide;
  int target = servoSide ? SERVO_MAX_US : SERVO_MIN_US;
  Servo_WriteUs(target);   // jump straight to the other end = fastest swing it can do

  sprintf(buf, "# swing -> %d us\r\n", target);   // marker so you can see in the log where each swing starts
  _USART_TxString(USART2, buf);
}


void Servo_WaitMs(int ms)
{
  for (int i = 0; i < ms / 20; i++)   // tim3 overflows every 20 ms, so count those
  {
    TIM3->SR = ~TIM_SR_UIF;                 // clear the overflow flag
    while (!(TIM3->SR & TIM_SR_UIF)) { }    // wait for the next 20 ms tick
  }
}
/********************************************************************
  ISRs
********************************************************************/

// none yet

/*************************** End of file ****************************/