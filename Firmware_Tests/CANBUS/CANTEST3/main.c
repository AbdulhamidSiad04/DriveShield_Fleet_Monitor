#include <stdio.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "timer.h"

const uint8_t pids[] = {0x0C, 0x0D, 0x04, 0x05};
int main(void)
{
  //GPIO_EnablePortClock(GPIOA);
  GPIO_InitInput(GPIOA,5);
  GPIO_Toggle(GPIOA,5);
//diagnostic ddc code.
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
    
        for (int p = 0; p < 4; p++)
        {
            OBD2_RequestPID(pids[p]);
            Timer_Delay_us(TIM3, 50000);   // 50 ms: gives the ECU time to reply
        }

        printf("Engine RPM  : %lu RPM\r\n", 
              vehicleData.EngineRPM);
        printf("Speed       : %lu km/h\r\n",
              vehicleData.Speed_kmh);
        printf("Engine Load : %u %%\r\n", 
              vehicleData.EngineLoad_pct);
        printf("Coolant Temp: %u C\r\n",
              vehicleData.CoolantTemp_C);
        printf("-------------------------------\r\n");

        for (int i = 0; i < 6; i++) 
        {
        Timer_Delay_us(TIM3, 50000);
        }

        ////just rmp
        //OBD2_RequestPID(0x0C); //asks for rmp
        //printf("Engine RPM  : %lu RPM\r\n",
        //       vehicleData.EngineRPM);

        //printf("Speed       : %lu km/h\r\n",
        //       vehicleData.Speed_kmh);

        //printf("Engine Load : %u %%\r\n",
        //       vehicleData.EngineLoad_pct);

        //printf("Coolant Temp: %u C\r\n",
        //       vehicleData.CoolantTemp_C);

        //printf("-------------------------------\r\n");

        //// Print every 500 ms
        //for (int i = 0; i < 10; i++)
        //{
        //    Timer_Delay_us(TIM3, 50000);
        //}
    }
}