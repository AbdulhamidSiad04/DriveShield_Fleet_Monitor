#include <stdio.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "timer.h"


const uint8_t pids[] = {0x0C, 0x0D, 0x04, 0x05};
int main(void)
{
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    GPIO_InitInput(GPIOA,5);
    GPIO_Toggle(GPIOA,5);
    
    // 1. Initialize system clock
    Clock_InitPll(PLL_64MHZ);

    // 2. Initialize FDCAN
    FDCAN_Init();
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200 , 0);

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

    UART_TxStr(USART2,"\r\n");
    UART_TxStr(USART2,"===============================\r\n");
    UART_TxStr(USART2,"      CAN RX TEST STARTED      \r\n");
    UART_TxStr(USART2,"===============================\r\n");
    UART_TxStr(USART2, "Waiting for CAN ID 0x7E8...\r\n");
    char buffer[100];
    while (1)
    {
    
        for (int p = 0; p < 4; p++)
        {
          if(OBD2_RequestPID(pids[p]) == 0)
          {
            sprintf(buffer,"TX busy: PID 0x%02X not submitted\r\n",
                  (unsigned int)pids[p]);
            UART_TxStr(USART2,buffer);
          }
          Timer_Delay_us(TIM3, 50000);   // 50 ms: gives the ECU time to reply
        }

        sprintf(buffer,"Engine RPM  : %lu RPM\r\n",
              (unsigned long)vehicleData.EngineRPM);
        UART_TxStr(USART2,buffer);

        sprintf(buffer,"Speed       : %lu km/h\r\n",
              (unsigned long)vehicleData.Speed_kmh);
        UART_TxStr(USART2,buffer);

        sprintf(buffer,"Engine Load : %u %%\r\n",
              (unsigned int)vehicleData.EngineLoad_pct);
        UART_TxStr(USART2,buffer);

        sprintf(buffer,"Coolant Temp: %d C\r\n",
              (int)vehicleData.CoolantTemp_C);
        UART_TxStr(USART2,buffer);

        sprintf(buffer,"Speed replies: %lu\r\n",
              (unsigned long)speedResponseCount);
        UART_TxStr(USART2,buffer);

        sprintf(buffer,"-------------------------------\r\n");
        UART_TxStr(USART2,buffer);

        

     
    }
}