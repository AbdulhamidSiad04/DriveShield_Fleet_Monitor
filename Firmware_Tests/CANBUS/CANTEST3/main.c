#include <stdio.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "timer.h"

int main(void)
{
    // 1. Initialize system clock
    Clock_InitPll(PLL_64MHZ);

    // 2. Initialize FDCAN
    FDCAN_Init();

    // 3. Initialize TIM3
    Timer_SetDelay_us(TIM3);

    // 4. Configure CAN
    //    CANdevStudio/Kali = 500 kbit/s
    FDCAN_SetBaudRate();

    // 5. Only accept standard CAN ID 0x7E8
    FDCAN_SetStandardFilter(0x7E8);

    // 6. Enable CAN receive interrupts
    FDCAN_Interrupt_Config();

    // 7. Start physical CAN communication
    FDCAN_Start();

    printf("\r\n");
    printf("===============================\r\n");
    printf("      CAN RX TEST STARTED      \r\n");
    printf("===============================\r\n");
    printf("Waiting for CAN ID 0x7E8...\r\n");

    while (1)
    {
        printf("Engine RPM  : %lu RPM\r\n",
               vehicleData.EngineRPM);

        printf("Speed       : %lu km/h\r\n",
               vehicleData.Speed_kmh);

        printf("Engine Load : %u %%\r\n",
               vehicleData.EngineLoad_pct);

        printf("Coolant Temp: %u C\r\n",
               vehicleData.CoolantTemp_C);

        printf("-------------------------------\r\n");

        // Print every 500 ms
        for (int i = 0; i < 10; i++)
        {
            Timer_Delay_us(TIM3, 50000);
        }
    }
}