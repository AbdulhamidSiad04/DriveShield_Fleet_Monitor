#include "stm32g0b1xx.h"
#include <stdio.h>
#include "gpio.h"
#include "usart.h"
#include "i2c.h"

#define REG_WHO_AM_I  0x0F


int main(void)
{
    _USART_Init_USART2(SystemCoreClock, 115200);

    // I2C1 pins: PB8 = SCL, PB9 = SDA, AF6, open-drain
    _GPIO_ClockEnable(GPIOB);
    GPIO_InitAlternateF(GPIOB, 8, 6);
    GPIO_InitAlternateF(GPIOB, 9, 6);
    GPIO_SetOpenDrain(GPIOB, 8);
    GPIO_SetOpenDrain(GPIOB, 9);

    I2C_Init(I2C1, I2C_Standard);   // 100 kHz
    utiDelay(50);                   // IMU needs 35 ms after power-up

    printf("DriveShield IMU bring-up\r\n");
    I2C_ScanFirstAddr(I2C1);
    printf("scan done\r\n");

    uint8_t addrs[2] = {0x6A, 0x6B};
    for (int i = 0; i < 2; i++)
    {
        uint8_t who = 0;
        if (I2C_Readreg(I2C1, addrs[i], REG_WHO_AM_I, &who, 1))
            printf("0x%X WHO_AM_I = 0x%X :want 0x6B\r\n", addrs[i], who);
        else
            printf("0x%X no ACK\r\n", addrs[i]);
    }

    printf("done\r\n");
    while (1) { }
}