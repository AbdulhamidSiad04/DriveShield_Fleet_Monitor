#include <stdio.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "timer.h"
#include "obd2.h"
#include "debug_output.h"
#include "system_time.h"
#include "can_app.h"
#include "driving_events.h"


static volatile DrivingEvent_t lastDrivingEvent;
static volatile uint32_t drivingEventRecords = 0U;
static volatile uint32_t speedQueueDropCount = 0U;
char buffer[100];

int main(void)
{
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    RCC->IOPENR |= RCC_IOPENR_GPIOCEN;
    GPIO_InitInputPullUp(GPIOC, 13);

    GPIO_InitInput(GPIOA,5);
    GPIO_Toggle(GPIOA,5);
    
    // 1. Initialize system clock
    Clock_InitPll(PLL_64MHZ);
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200 , 0);

    if(SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
      UART_TxStr(USART2,"SysTick configuration failed\r\n");
      return 1;
    }
    FDCAN_Init();
    

    // 4. Configure CAN
    //    CANdevStudio/Kali = 500 kbit/s
    FDCAN_SetBaudRate();

    // 5. Only accept standard CAN ID 0x7E8
    FDCAN_SetStandardFilter(0x7E8);

    // 6. Enable CAN receive interrupts
    FDCAN_Interrupt_Config();

    // 7. Start physical CAN communication
    FDCAN_Start();
    
    uint32_t nowMs = SystemTime_GetMs();

    CAN_App_Init(nowMs);
    DebugOutput_Init(nowMs);
    DrivingEvents_Init();

    //Read initial button state 
    uint8_t buttonRaw = (GPIO_Read(GPIOC, 13)!= 0) ? 1U : 0U;
    
    uint8_t buttonStable = buttonRaw;
    
    //if held during startup, release before accepting a press
    uint8_t buttonArmed = buttonRaw;
    
    uint32_t buttonChangedMs = nowMs;
    
    while(1)
    {
      nowMs = SystemTime_GetMs();

      //Sample the button 
      uint8_t sample = (GPIO_Read(GPIOC,13) !=0 ) ? 1U : 0U;

      if(sample != buttonRaw)
      {
        buttonRaw = sample;
        buttonChangedMs = nowMs;

      }

      //Accept a new state after 30 ms without another change
      if(buttonRaw != buttonStable && (uint32_t)(nowMs - buttonChangedMs) >= 30U)
      {
        buttonStable = buttonRaw;

        if (buttonStable != 0U)
        {
            // Stable release: allow the next press.
            buttonArmed = 1U;
        }
        else if (buttonArmed != 0U)
        {
            // Stable press: record exactly one clear request.
            buttonArmed = 0U;
            CAN_App_RequestClear();
        }
      }
      CAN_App_Update(nowMs);

      DrivingEvents_Update();

      DrivingEvent_t completed;

      if (DrivingEvents_PopEvent(&completed) != 0U)
      {
          lastDrivingEvent = completed;
          drivingEventRecords++;
      }

      speedQueueDropCount = OBD2_GetSpeedQueueDrops();

      DebugOutput_Update(nowMs);
    } 
}