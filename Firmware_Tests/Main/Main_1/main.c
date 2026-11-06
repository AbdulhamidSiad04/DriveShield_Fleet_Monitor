#include <stdio.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "timer.h"
static volatile uint32_t systemMs = 0;
volatile uint8_t clearDiagnosticsRequested = 0;

char buffer[100];
void SysTick_Handler(void)
{
  systemMs++;
}
static uint8_t OBD2_RequestStoredDTCs(void)
{
  CAN_Frame_t frame = {
                      .Identifier = 0x7DF, 
                      .DLC = 8,
                      .Data = {0x01, 0x03, 0, 0, 0, 0, 0, 0}};

  return FDCAN_Transmit(&frame);
}

static void PrintDiagnostics(void)
{
    static uint32_t lastResponseCount = 0;
    OBD2_Diagnostics_t snapshot;

    // Copy shared data while the receive interrupt cannot update it.
    // Why copy first? Your receive interrupt can update vehicleDiagnostics 
    // while main() is reading it. The short interrupt-protected copy gives us one consistent response.
    // Interrupts are restored before printing.

    uint32_t previousMask = __get_PRIMASK();
    __disable_irq();

    snapshot = vehicleDiagnostics;

    __set_PRIMASK(previousMask);

    // Print only when a new Mode 03 response has arrived.
    if (snapshot.ResponseCount == lastResponseCount)
    {
        return;
    }

    lastResponseCount = snapshot.ResponseCount;

    sprintf(buffer, "Stored DTCs: %u\r\n", (unsigned)snapshot.Count);
    UART_TxStr(USART2, buffer);
    for (uint8_t i = 0; i < snapshot.Count; i++)
    {
        uint16_t code = snapshot.Codes[i];

        // Top two bits select P, C, B or U.
        const char systems[] = {'P', 'C', 'B', 'U'};

        sprintf(buffer,"  %c%u%03X\r\n",
               systems[(code >> 14) & 0x03U],
               (unsigned)((code >> 12) & 0x03U),
               (unsigned)(code & 0x0FFFU));
        UART_TxStr(USART2, buffer);
    }
}

static uint8_t OBD2_RequestClearDiagnostics(void)
{
    CAN_Frame_t frame = {
        .Identifier = 0x7DF,
        .DLC = 8,
        .Data = {0x01, 0x04, 0, 0, 0, 0, 0, 0}
    };

    return FDCAN_Transmit(&frame);
}
const uint8_t pids[] = {0x00, 0x01, 0x0C, 0x0D, 0x04, 0x05};
int main(void)
{
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    RCC->IOPENR |= RCC_IOPENR_GPIOCEN;
    GPIO_InitInputPullUp(GPIOC, 13);
    uint8_t clearButtonArmed = 1U;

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

    UART_TxStr(USART2,"\r\n");
    UART_TxStr(USART2,"===============================\r\n");
    UART_TxStr(USART2,"     MAIN TEST STARTED      \r\n");
    UART_TxStr(USART2,"===============================\r\n");
    UART_TxStr(USART2, "Waiting for CAN ID ...\r\n");
    
    while (1)
    {
        //Just for testing purposes.
        int buttonState = GPIO_Read(GPIOC, 13);
        if (buttonState == 0 && clearButtonArmed)
        {
            clearDiagnosticsRequested = 1U;
            clearButtonArmed = 0U;
            UART_TxStr(USART2, "Button detected\r\n");
        }
        else if (buttonState == 1)
        {
            clearButtonArmed = 1U;
        }
        PrintDiagnostics();

        for (unsigned int p = 0; p < sizeof(pids) ; p++)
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

        sprintf(buffer,"Uptime: %lu ms\r\n",
              (unsigned long)systemMs);
        UART_TxStr(USART2,buffer);

        
        sprintf(buffer,"-------------------------------\r\n");
        UART_TxStr(USART2,buffer);

        for (int i = 0; i < 6; i++) 
        {
          Timer_Delay_us(TIM3, 50000);
        }

        if (clearDiagnosticsRequested != 0U)
        {
          UART_TxStr(USART2, "Attempting diagnostic clear\r\n");
          uint8_t submitted = OBD2_RequestClearDiagnostics();
          if (submitted != 0U)
          {
            clearDiagnosticsRequested = 0U;
            UART_TxStr(USART2,"Diagnostic clear request submitted\r\n");
                   
          }
         
        }

        else if(OBD2_RequestStoredDTCs()==0U)
        {
            UART_TxStr(USART2 ,"DTC request: TX busy\r\n");
        }

        
     
    }
}