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
#include "neo_m8_ubx.h"
#include "rtc_gps.h"


static volatile DrivingEvent_t lastDrivingEvent;
static volatile uint32_t drivingEventRecords = 0U;
static volatile uint32_t speedQueueDropCount = 0U;
char buffer[100];

typedef struct
{
    uint32_t Sequence;       // Record number within this application run.
    uint32_t CapturedMs;     // Main application's SysTick time.

    RTC_DateTime_t Utc;      // Whole-second UTC from the running RTC.
    uint8_t UtcValid;        // 1 only when RTC_GPS_Read() succeeded.

    uint32_t EngineRPM;
    uint32_t SpeedKmh;
    uint8_t EngineLoadPct;
    int16_t CoolantTempC;

    int32_t LatitudeE7;      // Latitude in degrees multiplied by 10^7.
    int32_t LongitudeE7;     // Longitude in degrees multiplied by 10^7.
    uint32_t HorizontalAccuracyMm;

    uint32_t GpsAgeMs;       // Time since the accepted PVT was processed.
    uint8_t PositionValid;   // Position passed the GPS validity checks.

} TelemetryRecord_t;
static volatile TelemetryRecord_t lastTelemetryRecord;
static volatile uint32_t telemetryRecords = 0U;
static volatile uint8_t gpsInitOK = 0U;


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
    UART_TxStr(USART2, "BOOT: UART ready\r\n");
    if(SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
      UART_TxStr(USART2,"SysTick configuration failed\r\n");
      return 1;
    }
    UART_TxStr(USART2, "BOOT: entering FDCAN_Init\r\n");
    FDCAN_Init();
    

    // 4. Configure CAN
    //    CANdevStudio/Kali = 500 kbit/s
    UART_TxStr(USART2, "BOOT: setting CAN bitrate\r\n");
    FDCAN_SetBaudRate();

    // 5. Only accept standard CAN ID 0x7E8
    FDCAN_SetStandardFilter(0x7E8);

    // 6. Enable CAN receive interrupts
    FDCAN_Interrupt_Config();

    // 7. Start physical CAN communication
    UART_TxStr(USART2, "BOOT: entering FDCAN_Start\r\n");
    FDCAN_Start();
    
    UART_TxStr(USART2, "BOOT: CAN started\r\n");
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
    GPIO_InitAlternateF(GPIOC, 10, 0);
    GPIO_InitAlternateF(GPIOC, 11, 0);
    
    gpsInitOK = NEO_M8_Init(USART3, SystemCoreClock);
    nowMs = SystemTime_GetMs();
    RTC_GPS_Start(nowMs);
    uint32_t lastTelemetryMs = nowMs;
    UART_TxStr(USART2, "BOOT: entering main loop\r\n");
    while(1)
    {
      
      nowMs = SystemTime_GetMs();
      
      //Continuously drain the GPS DMA buffer.
      uint8_t newPvt = NEO_M8_Process(nowMs);
      //After synchronization, the RTC continues running independently.
      RTC_GPS_Update(nowMs, newPvt);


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
      uint32_t captureMs = SystemTime_GetMs();
      // Produce one snapshot per second without delaying the main loop.
      if ((uint32_t)(captureMs - lastTelemetryMs) >= 1000U)
      {
          lastTelemetryMs = captureMs;

          /*
           * Initialize every field, including validity flags, to zero.
           * Invalid fields therefore cannot retain values from an older record.
           */
          TelemetryRecord_t record = {0};

          // Assign an identity within this run.
          record.Sequence = telemetryRecords + 1U;
          record.CapturedMs = captureMs;

          /*
           * Capture UTC now, rather than when the record is eventually uploaded.
           * This call returns 0 until RTC synchronization has completed.
           */
          record.UtcValid = RTC_GPS_Read(&record.Utc);

          /*
           * CAN interrupts update vehicleData.
           * Briefly mask interrupts so the four fields are copied together.
           *
           * Preserve the previous interrupt state rather than blindly enabling
           * interrupts afterward.
           */
          uint32_t previousPrimask = __get_PRIMASK();
          __disable_irq();

          record.EngineRPM = vehicleData.EngineRPM;
          record.SpeedKmh = vehicleData.Speed_kmh;
          record.EngineLoadPct = vehicleData.EngineLoad_pct;
          record.CoolantTempC = vehicleData.CoolantTemp_C;

          __set_PRIMASK(previousPrimask);

          /*
           * GPS parsing runs in this same main-loop context, so it cannot
           * replace NEO_M8_PVT halfway through this block.
           *
           * Start with a sentinel meaning no usable packet age is available.
           */
          record.GpsAgeMs = UINT32_MAX;

          if (NEO_M8_Stats.HasPvt != 0U)
          {
              // Processing age—not the receiver's measurement-to-arrival latency.
              record.GpsAgeMs =
                  (uint32_t)(captureMs - NEO_M8_Stats.LastPvtMs);

              /*
               * Recheck age at capture time, in addition to the parser's
               * position-valid flag.
               */
              if (NEO_M8_Stats.PositionValid != 0U &&
                  record.GpsAgeMs <= NEO_M8_STALE_MS)
              {
                  record.LatitudeE7 = NEO_M8_PVT.lat;
                  record.LongitudeE7 = NEO_M8_PVT.lon;

                  record.HorizontalAccuracyMm = NEO_M8_PVT.hAcc;

                  record.PositionValid = 1U;
              }
          }

          /*
           * Retain the completed snapshot for inspection.
           * A delivery/storage queue will replace this temporary consumer later.
           */
          lastTelemetryRecord = record;
          telemetryRecords++;
      }
    } 
}