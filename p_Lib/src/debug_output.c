#include <stdio.h>
#include <stdint.h>

#include "stm32g0b1xx.h"
#include "debug_output.h"
#include "can_app.h"
#include "obd2.h"
#include "gpio.h"
#include "system_time.h"
#include "driving_events.h"

#define DEBUG_REPORT_INTERVAL_MS 1000U
#define DEBUG_BUFFER_SIZE 768U

//static storage keeps the report alive
//while its bytes are transmitted across many main-loop iterations
static char txBuffer[DEBUG_BUFFER_SIZE];

static uint32_t txLength;
static uint32_t txPosition;
static uint32_t lastReportMs;

void DebugOutput_Init(uint32_t nowMs)
{
    txLength = 0;
    txPosition = 0;
    lastReportMs = 0;
}

void DebugOutput_Update(uint32_t nowMs)
{
    //If a report is pending, try to send one byte.
    if(txPosition < txLength)
    {
        if((USART2->ISR & USART_ISR_TXE_TXFNF) != 0U)
        {
            USART2->TDR = (uint8_t)txBuffer[txPosition];
            txPosition++;
        }
        //Return even when UART is busy.
        return;
    }

    //The previous report has been handed to UART
    //Do not create another untill the reporting interval expires
    if((uint32_t )(nowMs - lastReportMs ) < DEBUG_REPORT_INTERVAL_MS)
    {
        return;
    }
    lastReportMs = nowMs;

    OBD2_Telemetry_t telemetry;
    OBD2_Diagnostics_t diagnostics;
    CAN_AppStats_t stats;
    uint32_t speedReplies;


    //CAN reception can update telemetery and diagnostics,
    //copy them while interrupts cannot change those values.

    uint32_t previousMask = __get_PRIMASK();
    __disable_irq();

    telemetry = vehicleData;
    diagnostics = vehicleDiagnostics;
    speedReplies = speedResponseCount;

    __set_PRIMASK(previousMask);

    //CAN app stats are updated only by mainloop code
    //so an interrupt-protected copy is not needed for them.
    stats = canAppStats;
    OBD2_SpeedSample_t speedSample;
    OBD2_GetSpeedSample(&speedSample);

    //Read time after taking the snapshot
    uint32_t sampleCheckMs = SystemTime_GetMs();

    uint32_t speedAgeMs = 0;

    if(speedSample.Valid != 0U)
    {
        speedAgeMs = sampleCheckMs - speedSample.ReceivedMs;
    }
    

    DrivingEventsStats_t driving = drivingEventsStats; //As detector runs sequentionally in main so interrupt masking req

    //Display acceleration as an integer in millimeters/second^2
    long accelerationMmps2 = (long)(driving.AccelerationMps2 * 1000.0f);

    //Format a bounded report
    //snprintf returns how many characters it wanted to produce excluding the terminating('/0')
    int written = snprintf(txBuffer, sizeof(txBuffer),
    "\r\n"
    "Uptime: %lu ms\r\n"
    "RPM: %lu | Speed: %lu km/h\r\n"
    "Load: %u %% | Coolant: %d C\r\n"
    "Speed replies: %lu\r\n"
    "CAN submitted: %lu | Completed: %lu\r\n"
    "Response timeouts: %lu | Submit timeouts: %lu\r\n"
    "Clear completed: %lu\r\n"
    "MIL: %u | Stored DTC count: %u\r\n"
    "Speed valid: %u | Sample: %lu\r\n"
    "Speed sample age: %lu ms\r\n"
    "Driving valid: %u | dt: %lu ms\r\n"
    "Acceleration: %ld mm/s2 | Candidate: %u\r\n"
    "Candidate pairs: accel=%lu brake=%lu\r\n"
    "Calculations: %lu | Rejected pairs: %lu\r\n"
    "-------------------------------\r\n",
    (unsigned long)nowMs,
        (unsigned long)telemetry.EngineRPM,
        (unsigned long)telemetry.Speed_kmh,
        (unsigned int)telemetry.EngineLoad_pct,
        (int)telemetry.CoolantTemp_C,
        (unsigned long)speedReplies,
        (unsigned long)stats.Submitted,
        (unsigned long)stats.Completed,
        (unsigned long)stats.ResponseTimeouts,
        (unsigned long)stats.SubmitTimeouts,
        (unsigned long)stats.ClearCompleted,
        (unsigned int)diagnostics.MilOn,
        (unsigned int)diagnostics.Count,
        (unsigned int)speedSample.Valid,
        (unsigned long)speedSample.Sequence,
        (unsigned long)speedAgeMs,
        (unsigned int)driving.CalculationValid,
        (unsigned long)driving.LastIntervalMs,
        accelerationMmps2,
        (unsigned int)driving.Candidate,
        (unsigned long)driving.AccelerationCandidatePairs,
        (unsigned long)driving.BrakingCandidatePairs,
        (unsigned long)driving.Calculations,
        (unsigned long)driving.RejectedPairs
    );

    txPosition = 0;
    if(written < 0)
    {
        //Formatting failed
        txLength = 0;

    }
    else if((uint32_t)written >= sizeof(txBuffer))
    {
        txLength = sizeof(txBuffer)-1U;
    }
    else
    {
        txLength = (uint32_t)written;
    }
}
void PrintDiagnostics(void)
{
    char buffer[100];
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