#include "stm32g0b1xx.h"
#include <stdio.h>
#include "gpio.h"
#include "usart.h"
#include "i2c.h"
#include "ASM330LHB.h"

#define PRINT_EVERY  10    //1 = all 104/s (logging), 10 = ~10 lines/s (to read)
#define CAL_TRIES    5     //give up on gyro cal after this many bumped attempts

char buf[96];   //sprintf builds the line here, then USART sends it

int main(void)
{
    _USART_Init_USART2(SystemCoreClock, 115200);

    //I2C1 pins: PB8 = SCL (D15), PB9 = SDA (D14), AF6, open-drain
    _GPIO_ClockEnable(GPIOB);
    GPIO_InitAlternateF(GPIOB, 8, 6);
    GPIO_InitAlternateF(GPIOB, 9, 6);
    GPIO_SetOpenDrain(GPIOB, 8);
    GPIO_SetOpenDrain(GPIOB, 9);

    I2C_Init(I2C1, I2C_Standard);
    utiDelay(50);                       //IMU turn-on time 35 ms

    if (!IMU_Init())
    {
        _USART_TxString(USART2, "IMU init FAILED\r\n");
        while (1) { }
    }
    _USART_TxString(USART2, "IMU init OK\r\n");
    //Gyro bias calibration: 208 samples = 2 s at 104 Hz, DON'T touch the board
    _USART_TxString(USART2, "Keep board still, calibrating gyro...\r\n");

    int tries = 0;
    int calOK = 0;
    while (tries < CAL_TRIES)
    {
        if (IMU_CalibrateGyro(208))
        {
            calOK = 1;
            break;
        }
        tries++;
        _USART_TxString(USART2, "Board moved, retrying...\r\n");
    }

    if (!calOK)
    {
        //bias stays 0 (cal resets it before measuring), keep running anyway
        _USART_TxString(USART2, "Gyro cal FAILED, running with no bias correction\r\n");
    }

    int32_t bx, by, bz;
    IMU_GetGyroBias(&bx, &by, &bz);
    sprintf(buf, "Gyro bias (mdps): x=%ld y=%ld z=%ld\r\n", (long)bx, (long)by, (long)bz);
    _USART_TxString(USART2, buf);

    _USART_TxString(USART2, "n,ax_mg,ay_mg,az_mg,gx_mdps,gy_mdps,gz_mdps\r\n");

    IMU_Data d;
    unsigned long n = 0;

    while (1)
    {
        if (IMU_DataReady() && IMU_Read(&d))
        {
            n++;
            if (n % PRINT_EVERY == 0)
            {
                        sprintf(buf, "ACC ax=%ld ay=%ld az=%ld  |  GYRO gx=%ld gy=%ld gz=%ld\r\n",
                        (long)d.ax, (long)d.ay, (long)d.az,
                        (long)d.gx, (long)d.gy, (long)d.gz);

                //sprintf(buf, "%lu,%ld,%ld,%ld,%ld,%ld,%ld\r\n", n,
                //        (long)d.ax, (long)d.ay, (long)d.az,
                //        (long)d.gx, (long)d.gy, (long)d.gz);
                _USART_TxString(USART2, buf);
            }
        }
    }
}