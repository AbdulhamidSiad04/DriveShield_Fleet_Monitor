#include <stdint.h>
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
#include "event_tags.h"


/* Latest original completed event, available in the debugger. */
static volatile DrivingEvent_t lastDrivingEvent;

/* Latest completed event with start, confirmation, and end tags. */
static volatile TaggedDrivingEvent_t lastTaggedDrivingEvent;

/* Number of completed events removed from the detector queue. */
static volatile uint32_t drivingEventRecords = 0U;

/* Number of speed samples discarded by the OBD queue. */
static volatile uint32_t speedQueueDropCount = 0U;

/* Records whether the GPS driver initialized successfully. */
static volatile uint8_t gpsInitOK = 0U;


/*
 * One telemetry snapshot.
 *
 * UTC and position describe CapturedMs.
 * OBD values are the latest received values; this structure does not
 * currently track individual RPM/load/coolant sample ages.
 */
typedef struct
{
    /* Record number within this application run. */
    uint32_t Sequence;

    /* Monotonic SysTick timestamp of this capture. */
    uint32_t CapturedMs;

    /* Estimated whole-second UTC obtained through the tag history. */
    RTC_DateTime_t Utc;

    /* Check this before using Utc. */
    uint8_t UtcValid;

    /* Latest OBD telemetry values. */
    uint32_t EngineRPM;
    uint32_t SpeedKmh;
    uint8_t EngineLoadPct;
    int16_t CoolantTempC;

    /* Signed coordinates in degrees multiplied by 10^7. */
    int32_t LatitudeE7;
    int32_t LongitudeE7;

    /* GPS receiver's horizontal accuracy estimate in millimetres. */
    uint32_t HorizontalAccuracyMm;

    /* Age of the selected GPS observation at CapturedMs. */
    uint32_t GpsAgeMs;

    /* Check this before using the coordinates. */
    uint8_t PositionValid;

} TelemetryRecord_t;


/* Latest telemetry snapshot for debugger inspection. */
static volatile TelemetryRecord_t lastTelemetryRecord;

/* Number of telemetry snapshots captured during this run. */
static volatile uint32_t telemetryRecords = 0U;


int main(void)
{
    /* Configure the system clock before calculating UART baud divisors. */
    Clock_InitPll(PLL_64MHZ);

    /* Enable GPIOA for debug UART pins and GPIOC for button/GPS pins. */
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN |
                   RCC_IOPENR_GPIOCEN;

    /* Enable the USART2 peripheral clock. */
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    /* PC13 is active-low: released = 1, pressed = 0. */
    GPIO_InitInputPullUp(GPIOC, 13);

    /* Configure your existing USART2 debug pins. */
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    /* Initialize debug UART using your existing library. */
    UART_Init(USART2, 115200, 0);

    /* Startup messages are printed once, outside the main loop. */
    UART_TxStr(USART2, "BOOT: UART ready\r\n");

    /*
     * Configure the existing 1 ms application timebase.
     * Keep your existing SysTick_Handler; do not add another handler here.
     */
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        UART_TxStr(USART2, "SysTick configuration failed\r\n");
        return 1;
    }

    /* Initialize the existing CAN peripheral driver. */
    UART_TxStr(USART2, "BOOT: entering FDCAN_Init\r\n");
    FDCAN_Init();

    /* Apply your existing 500 kbit/s CAN configuration. */
    UART_TxStr(USART2, "BOOT: setting CAN bitrate\r\n");
    FDCAN_SetBaudRate();

    /* Accept the simulator/ECU's standard response identifier. */
    FDCAN_SetStandardFilter(0x7E8);

    /* Configure CAN receive interrupts. */
    FDCAN_Interrupt_Config();

    /* Start CAN communication. */
    UART_TxStr(USART2, "BOOT: entering FDCAN_Start\r\n");
    FDCAN_Start();

    UART_TxStr(USART2, "BOOT: CAN started\r\n");

    /* Get the current monotonic time for application initialization. */
    uint32_t nowMs = SystemTime_GetMs();

    /* Initialize the existing cooperative application modules. */
    CAN_App_Init(nowMs);
    DebugOutput_Init(nowMs);
    DrivingEvents_Init();

    /*
     * Initialize tag history BEFORE recording any observations.
     * Call this once at startup, not inside the main loop.
     */
    EventTags_Init();

    /* Preserve the GPS pin configuration from your working application. */
    GPIO_InitAlternateF(GPIOC, 10, 0);
    GPIO_InitAlternateF(GPIOC, 11, 0);

    /*
     * Initialize the existing GPS UART/DMA driver.
     * This retains your current clock argument.
     */
    gpsInitOK = NEO_M8_Init(USART3, SystemCoreClock);

    /* Report initialization failure once, without stopping CAN operation. */
    if (gpsInitOK == 0U)
    {
        UART_TxStr(USART2, "BOOT: GPS initialization failed\r\n");
    }

    /* Refresh time after peripheral initialization. */
    nowMs = SystemTime_GetMs();

    /*
     * Start the RTC synchronization state machine.
     * RTC_GPS_Update() will advance it inside the main loop.
     */
    RTC_GPS_Start(nowMs);

    /* Read the initial active-low button state. */
    uint8_t buttonRaw =
        (GPIO_Read(GPIOC, 13) != 0U) ? 1U : 0U;

    /* Initially, the debounced state matches the sampled state. */
    uint8_t buttonStable = buttonRaw;

    /*
     * If held at startup, require a release before accepting a press.
     * If released at startup, the next press may be accepted.
     */
    uint8_t buttonArmed = buttonRaw;

    /* Timestamp of the most recent raw button transition. */
    uint32_t buttonChangedMs = nowMs;

    /* Timestamp of the most recent telemetry capture. */
    uint32_t lastTelemetryMs = nowMs;

    /* Timestamp of the most recent RTC history observation. */
    uint32_t lastUtcHistoryMs = nowMs;

    /* Previous RTC synchronization state, used to detect transitions. */
    uint8_t lastRtcSync = 0U;

    /* Force an initial RTC history entry, even if UTC is invalid. */
    uint8_t firstUtcObservation = 1U;

    UART_TxStr(USART2, "BOOT: entering main loop\r\n");

    while (1)
    {
        /* Read the current monotonic application time. */
        nowMs = SystemTime_GetMs();

        /* Default to no newly decoded GPS message this iteration. */
        uint8_t newPvt = 0U;

        /* Service the GPS driver only if initialization succeeded. */
        if (gpsInitOK != 0U)
        {
            /* Drain GPS input and process received UBX messages. */
            newPvt = NEO_M8_Process(nowMs);
        }

        /*
         * Advance RTC synchronization without waiting.
         * Once synchronized, the RTC continues independently of GPS.
         */
        RTC_GPS_Update(nowMs, newPvt);

        /*
         * Record each newly published PVT in the position history.
         * Record invalid fixes too, so an older fix cannot hide them.
         */
        if (newPvt != 0U)
        {
            EventTags_RecordGps(
                NEO_M8_Stats.LastPvtMs,      /* Parser timestamp. */
                NEO_M8_PVT.lat,             /* Latitude × 10^7. */
                NEO_M8_PVT.lon,             /* Longitude × 10^7. */
                NEO_M8_PVT.hAcc,            /* Accuracy estimate, mm. */
                NEO_M8_Stats.PositionValid  /* Position validity. */
            );
        }

        /* Associate this RTC observation with a fresh monotonic time. */
        uint32_t historyMs = SystemTime_GetMs();

        /* Normalize RTC synchronization state to zero or one. */
        uint8_t syncNow =
            (rtcSynchronized != 0U) ? 1U : 0U;

        /*
         * Record RTC history:
         *   - once initially;
         *   - when synchronization validity changes;
         *   - otherwise approximately once per second.
         */
        if (firstUtcObservation != 0U ||
            syncNow != lastRtcSync ||
            (uint32_t)(historyMs - lastUtcHistoryMs) >= 1000U)
        {
            /* Initialize calendar fields for an invalid observation. */
            RTC_DateTime_t utc = {0};

            /* Unsynchronized RTC data must not be considered valid UTC. */
            uint8_t utcOK = 0U;

            if (syncNow != 0U)
            {
                /* Read a consistent calendar using the existing library. */
                utcOK = RTC_GPS_Read(&utc);
            }

            /* Retain the observation and its validity. */
            EventTags_RecordUtc(historyMs, &utc, utcOK);

            /* Schedule the next periodic observation from this time. */
            lastUtcHistoryMs = historyMs;

            /* Remember the synchronization state just observed. */
            lastRtcSync = syncNow;

            /* The initial observation is now complete. */
            firstUtcObservation = 0U;
        }

        /* Refresh scheduling time after GPS/RTC servicing. */
        nowMs = SystemTime_GetMs();

        /* Sample the active-low diagnostics-clear button. */
        uint8_t sample =
            (GPIO_Read(GPIOC, 13) != 0U) ? 1U : 0U;

        /* A raw transition restarts the debounce interval. */
        if (sample != buttonRaw)
        {
            buttonRaw = sample;
            buttonChangedMs = nowMs;
        }

        /* Accept a transition after 30 ms without another raw change. */
        if (buttonRaw != buttonStable &&
            (uint32_t)(nowMs - buttonChangedMs) >= 30U)
        {
            /* Publish the newly debounced state. */
            buttonStable = buttonRaw;

            if (buttonStable != 0U)
            {
                /* Stable release: permit the next press. */
                buttonArmed = 1U;
            }
            else if (buttonArmed != 0U)
            {
                /* Stable press: generate exactly one clear request. */
                buttonArmed = 0U;
                CAN_App_RequestClear();
            }
        }

        /* Advance CAN polling and diagnostics scheduling. */
        CAN_App_Update(nowMs);

        /* Process the next queued speed sample through your detector. */
        DrivingEvents_Update();

        /* Local destination for a completed detector event. */
        DrivingEvent_t completed;

        /* Keep this as the sole consumer of the completed-event queue. */
        if (DrivingEvents_PopEvent(&completed) != 0U)
        {
            /* Build the annotated event locally. */
            TaggedDrivingEvent_t tagged;

            /* Current time determines which history is still retained. */
            uint32_t taggedAtMs = SystemTime_GetMs();

            /* Match history against the event's original timestamps. */
            EventTags_Build(&completed, taggedAtMs, &tagged);

            /* Preserve the existing untagged debugger snapshot. */
            lastDrivingEvent = completed;

            /* Publish the event and its three UTC/location tags. */
            lastTaggedDrivingEvent = tagged;

            /* Count this completed event once. */
            drivingEventRecords++;
        }

        /* Expose speed-queue overflow information in the debugger. */
        speedQueueDropCount = OBD2_GetSpeedQueueDrops();

        /* Refresh time before checking the telemetry capture interval. */
        nowMs = SystemTime_GetMs();

        /* Capture approximately one telemetry record per second. */
        if ((uint32_t)(nowMs - lastTelemetryMs) >= 1000U)
        {
            /* Start with deterministic values for all record fields. */
            TelemetryRecord_t record = {0};

            /* Capture the monotonic timestamp for this record. */
            uint32_t captureMs = SystemTime_GetMs();

            /* Number records within this application run. */
            record.Sequence = telemetryRecords + 1U;

            /* Store the capture time separately from UTC. */
            record.CapturedMs = captureMs;

            /*
             * Preserve the previous interrupt state.
             * CAN receive interrupts can update vehicleData.
             */
            uint32_t savedPrimask = __get_PRIMASK();

            /* Prevent an interrupt from modifying fields during this copy. */
            __disable_irq();

            /* Copy only the shared OBD fields while interrupts are masked. */
            record.EngineRPM = vehicleData.EngineRPM;
            record.SpeedKmh = vehicleData.Speed_kmh;
            record.EngineLoadPct = vehicleData.EngineLoad_pct;
            record.CoolantTempC = vehicleData.CoolantTemp_C;

            /* Restore the previous state instead of unconditionally enabling. */
            __set_PRIMASK(savedPrimask);

            /* Local destination for this capture's UTC and GPS information. */
            EventTag_t tag;

            /*
             * Match the capture timestamp against retained observations.
             * This avoids a second direct RTC calendar read.
             */
            EventTags_Get(captureMs, captureMs, &tag);

            /* Copy the UTC estimate and its independent validity flag. */
            record.Utc = tag.Utc;
            record.UtcValid = tag.UtcValid;

            /* Copy the position selected for this capture timestamp. */
            record.LatitudeE7 = tag.LatitudeE7;
            record.LongitudeE7 = tag.LongitudeE7;

            /* Preserve accuracy, age, and validity metadata. */
            record.HorizontalAccuracyMm = tag.HorizontalAccuracyMm;
            record.GpsAgeMs = tag.GpsAgeMs;
            record.PositionValid = tag.PositionValid;

            /* Publish the finished snapshot for debugger inspection. */
            lastTelemetryRecord = record;

            /* Count the completed telemetry capture. */
            telemetryRecords++;

            /* Schedule the next capture from the actual capture time. */
            lastTelemetryMs = captureMs;
        }

        /* Continue your existing periodic debug output. */
        DebugOutput_Update(SystemTime_GetMs());
    }
}