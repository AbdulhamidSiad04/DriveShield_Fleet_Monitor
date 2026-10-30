#include "stm32g0b1xx.h"
#include <stdio.h>
#include <stdarg.h>
#include "gpio.h"
#include "usart.h"
#include "i2c.h"
#include "ASM330LHB.h"

#define PRINT_EVERY  10    //1 = all 104/s (use for logging), 10 = ~10 lines/s (to read)
static void uprintf(const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    _USART_TxString(USART2, buf);
}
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
    utiDelay(10);                       //IMU turn-on time 35 ms

    if (!IMU_Init())
    {
        printf("IMU init FAILED\r\n");
        uprintf("IMU init FAILED\r\n");
        while (1) { }
    }
    printf("IMU init OK\r\n");

    uprintf("n,ax_mg,ay_mg,az_mg,gx_mdps,gy_mdps,gz_mdps\r\n");

    IMU_Data d;
    unsigned long n = 0;

    while (1)
    {
        if (IMU_DataReady() && IMU_Read(&d))
        {
            n++;
            if (n % PRINT_EVERY == 0)
            {
                uprintf("%lu,%d,%d,%d,%d,%d,%d\r\n", n,
                        (int)d.ax, (int)d.ay, (int)d.az,
                        (int)d.gx, (int)d.gy, (int)d.gz);
            }
        }
    }
}
