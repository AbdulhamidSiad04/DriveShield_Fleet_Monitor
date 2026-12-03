#include "cornering_app.h"
#include <stdint.h>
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
#include "event_tags.h"
#include "record_types.h"
#include "record_queue.h"
#include "esp32_at.h"
#include "mqtt_app.h"
#include "boot_counter.h"
#include "record_identity.h"
#include "sd_async.h"
#include "system_time.h"
#include <string.h>
#include "archive_app.h"

/* Latest original event for debugger inspection. */
static volatile DrivingEvent_t lastDrivingEvent;

/* Latest event with start, confirmation, and end tags. */
static volatile TaggedDrivingEvent_t lastTaggedDrivingEvent;

/* Number of completed events consumed from the detector queue. */
static volatile uint32_t drivingEventRecords = 0U;

/* Number of speed samples discarded by the OBD acquisition queue. */
static volatile uint32_t speedQueueDropCount = 0U;

/* Whether the GPS driver initialized successfully. */
static volatile uint8_t gpsInitOK = 0U;

/* Latest telemetry capture for debugger inspection. */
static volatile TelemetryRecord_t lastTelemetryRecord;

/* Number of telemetry captures, including those rejected by the queue. */
static volatile uint32_t telemetryRecords = 0U;

/* Outgoing queue statistics copied for debugger inspection. */
static volatile RecordQueueStats_t recordQueueStats;

/* Whether the latest telemetry submission was accepted. */
static volatile uint8_t lastTelemetryEnqueueOK = 0U;

/* Whether the latest completed-event submission was accepted. */
static volatile uint8_t lastEventEnqueueOK = 0U;

//Snapshot of the oldest queued record's identity
static volatile struct
{
    uint8_t QueueHasRecord;
    uint8_t KeyValid;
    uint32_t Boot; 
    uint32_t QueueSequence;
    uint32_t BuildAttempts;
    uint32_t BuildFailures;

    char Key[RECORD_IDENTITY_CAPACITY];
} recordIdentityDebug;

/* Initialize peripherals once, then cooperatively service acquisition and delivery. */
int main(void)
   {
    /* Configure the system clock before initializing UART baud rates. */
    Clock_InitPll(PLL_64MHZ);

    /* Enable GPIOA for debug UART and GPIOC for button/GPS. */
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN |
                   RCC_IOPENR_GPIOCEN;

    /* Enable the USART2 debug peripheral clock. */
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    /* PC13: released = 1, pressed = 0. */
    GPIO_InitInputPullUp(GPIOC, 13);
    /* Configure the working USART2 debug pin assignments. */
    GPIO_InitAlternateF(GPIOA, 2, 1);
#define GPS_SIM 1   /* 1 = GPS simulator on ST-LINK (no Tera Term commands), 0 = real GPS + Tera Term commands */
#if !GPS_SIM
    GPIO_InitAlternateF(GPIOA, 3, 1);
#endif

    /* Initialize debug communication using your UART library. */
    UART_Init(USART2, 115200, 0);

    /* Startup messages remain outside the repeating main loop. */
    UART_TxStr(USART2, "BOOT: UART ready\r\n");

    /*
     * Configure the existing 1 ms application timebase.
     */
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        UART_TxStr(USART2, "SysTick configuration failed\r\n");
        return 1;
    }
    
    if (BootCounter_Init() == 0U)
    {
        char message[96];

        snprintf(message, sizeof message,
                 "BOOT counter failed: status=%u flash=0x%08lX\r\n",
                 (unsigned)bootCounterStatus,
                 (unsigned long)bootCounterFlashStatus);

        UART_TxStr(USART2, message);

        for (;;)
        {
            __WFI();
        }
    }
    /* Identity must exist before queue admission. Archive file validation runs
     * before CAN/GPS scheduling; all subsequent SD work is cooperative. */
    RecordQueue_Init();
    Archive_App_Init();
//#if ARCHIVE_WIPE_ON_BOOT
//    {
//        char wipe[96];
//        snprintf(wipe, sizeof wipe, "WIPE: %s, %lu sectors zeroed\r\n",
//                 archiveWipeFailed ? "FAILED" : "done",
//                 (unsigned long)archiveWipeSectors);
//        UART_TxStr(USART2, wipe);
//    }
//#endif
    /* Initialize the CAN peripheral. */
    UART_TxStr(USART2, "BOOT: entering FDCAN_Init\r\n");
    FDCAN_Init();

    /* Apply your existing 500 kbit/s configuration. */
    UART_TxStr(USART2, "BOOT: setting CAN bitrate\r\n");
    FDCAN_SetBaudRate();

    /* Accept standard CAN responses from identifier 0x7E8. */
    FDCAN_SetStandardFilter(0x7E8);

    /* Configure CAN receive interrupts. */
    FDCAN_Interrupt_Config();

    /* Start communication with the simulator/ECU. */
    UART_TxStr(USART2, "BOOT: entering FDCAN_Start\r\n");
    FDCAN_Start();

    UART_TxStr(USART2, "BOOT: CAN started\r\n");

    /* Obtain the current monotonic time for module initialization. */
    uint32_t nowMs = SystemTime_GetMs();

    /* Initialize CAN scheduling and periodic debug output. */
    CAN_App_Init(nowMs);
    DebugOutput_Init(nowMs);

    /* Initialize the driving-event detector. */
    DrivingEvents_Init();

    /* Initialize observation history before recording any GPS/RTC data. */
    EventTags_Init();

    /* Queue was initialized before archive preparation above. */

    /* Preserve the GPS pin configuration from  working application. */
    GPIO_InitAlternateF(GPIOC, 10, 0);
    GPIO_InitAlternateF(GPIOC, 11, 0);

    /* Initialize the existing GPS UART/DMA driver. */
    gpsInitOK = NEO_M8_Init(USART3, SystemCoreClock);

    /* Report failure once while allowing the rest of the application to run. */
    if (gpsInitOK == 0U)
    {
        UART_TxStr(USART2, "BOOT: GPS initialization failed\r\n");
    }

    /* Refresh time after peripheral initialization. */
    nowMs = SystemTime_GetMs();

    /* Start the nonblocking GPS-to-RTC synchronization state machine. */
    RTC_GPS_Start(nowMs);

    /* Read the initial active-low button state. */
    uint8_t buttonRaw =
        (GPIO_Read(GPIOC, 13) != 0U) ? 1U : 0U;

    /* Start with the initial sample as the stable button state. */
    uint8_t buttonStable = buttonRaw;

    /* A button held at startup must be released before accepting a press. */
    uint8_t buttonArmed = buttonRaw;

    /* Time of the most recent raw button transition. */
    uint32_t buttonChangedMs = nowMs;

    /* Time of the most recent telemetry capture. */
    uint32_t lastTelemetryMs = nowMs;

    /* Time of the most recent RTC history observation. */
    uint32_t lastUtcHistoryMs = nowMs;

    /* Previously observed RTC synchronization state. */
    uint8_t lastRtcSync = 0U;

    /* Force an initial history entry, even if RTC UTC is not valid yet. */
    uint8_t firstUtcObservation = 1U;

   /* Configure STM32 USART1 at the initial 115200 baud rate.
     * The ESP32 must also be operating at 115200 at this point. */
    ESP32_UART_Init();

    /* Prepare TIM3 for the delays . */
    Timer_SetDelay_us(TIM3);
    
    /* Allow the ESP32 time to boot.
     * This is a startup-only wait, before normal acquisition begins. */
    for (uint16_t i = 0U; i < 40U; i++)
    {
        /* Forty intervals of 50 milliseconds total two seconds. */
        Timer_Delay_us(TIM3, 50000U);
    }

    /* Confirm communication before attempting a baud-rate change.
     * This is a startup handshake, not a separate MQTT demo. */
    if (ESP32_TestAT() == 0U)
    {
        /* Stop here because the starting UART connection is not established. */
        UART_TxStr(USART2, "ESP32: initial UART handshake failed\r\n");
        return 1;
    }

    /* Use your tested helper to switch the ESP32 and STM32 to 921600.
     * Reception interrupts have not started, so the helper owns reception. */
    ESP32_SetHighSpeedBaud();

    /* Verify the resulting connection instead of assuming the switch worked. */
    if (ESP32_TestAT() == 0U)
    {
        /* Do not start MQTT when the UART speed transition failed. */
        UART_TxStr(USART2, "ESP32: high-speed UART handshake failed\r\n");
        return 1;
    }

    /* Apply the flow-control setup used by your successful demo.
     * Both sides must have compatible settings and the required wiring. */
    if (ESP32_EnableFlowControl() == 0U)
    {
        /* Do not continue with an unconfirmed flow-control configuration. */
        UART_TxStr(USART2, "ESP32: flow-control setup failed\r\n");
        return 1;
    }

    /* Hand reception over to the interrupt-driven queue.
     * From this point onward, the MQTT parser consumes ESP32 responses. */
    ESP32_RxStart();

    
    /* Initialize the cooperative Wi-Fi/MQTT state machine.
     * It will configure Wi-Fi and connect to the broker from the main loop. */
    MQTT_App_Init(SystemTime_GetMs());
    /* Start sensor calibration after the blocking ESP32 startup sequence. */
    CornerApp_Init(SystemTime_GetMs());


    UART_TxStr(USART2, "BOOT: entering main loop\r\n");
    uint8_t statusRequested = 0;
    uint8_t restartRequested = 0;
    uint32_t lastCapacityWarning = 0;
    ArchiveAppState lastArchiveState = ARCHIVE_STARTING;
    while (1)
    {
        /* Inspect the queue before the archive writer commits verified entries. */
        const OutgoingRecord_t *pendingRecord = RecordQueue_Peek();

        recordIdentityDebug.QueueHasRecord = (pendingRecord != NULL) ? 1:0;
        if(pendingRecord != NULL)
        {
            //Rebuild only when the oldest record changes or the previous
            //construction failed

            if(recordIdentityDebug.KeyValid == 0 || recordIdentityDebug.Boot != pendingRecord->Identity.Boot||
             recordIdentityDebug.QueueSequence != pendingRecord->QueueSequence)
            {
                char key[RECORD_IDENTITY_CAPACITY] = {0};
                recordIdentityDebug.BuildAttempts++;
                uint8_t keyOK = RecordIdentity_Build(
                                &pendingRecord->Identity,
                                pendingRecord->QueueSequence,
                                key,
                                sizeof key);
                //Retain the identity values even if formatting fails.
                recordIdentityDebug.Boot = pendingRecord->Identity.Boot;
                recordIdentityDebug.QueueSequence = pendingRecord->QueueSequence;
                for (size_t i = 0U; i < sizeof key; i++)
                {
                    recordIdentityDebug.Key[i] = key[i];
                }


                //Publish validity after the snapshot has been populated

                recordIdentityDebug.KeyValid = keyOK;

                if (keyOK == 0U)
                {
                    recordIdentityDebug.BuildFailures++;
                }
            }
        }
        else
        {
            recordIdentityDebug.KeyValid = 0;
        }
        /* Advance connection/publishing without waiting for a response. */
        /* Storage progresses even if Wi-Fi is down or MQTT has faulted. */
        /* Run bounded sensor work every pass, before storage/network scheduling. */
        CornerApp_Update(SystemTime_GetMs());
        Archive_App_Update(SystemTime_GetMs());
        MQTT_App_Update(SystemTime_GetMs());

        /* Announce capacity/lifecycle changes once, not on every loop pass. */
        if (archiveAppDebug.CapacityWarning != lastCapacityWarning ||
            (archiveAppDebug.State != lastArchiveState &&
             (archiveAppDebug.State == ARCHIVE_SAFE ||
              archiveAppDebug.State == ARCHIVE_STORAGE_FAULT ||
              archiveAppDebug.State == ARCHIVE_QUEUE_FAULT)))
            statusRequested = 1U;
        lastCapacityWarning = archiveAppDebug.CapacityWarning;
        lastArchiveState = archiveAppDebug.State;
        if ((USART2->ISR & USART_ISR_RXNE_RXFNE) != 0U)
        {
            uint8_t received = (uint8_t)USART2->RDR;

            /* Accept either case; terminal CR/LF characters are simply ignored. */
            if (received == 's' || received == 'S')
            {
                statusRequested = 1U;
            }
            else if (received == 'e' || received == 'E')
            {
                Archive_App_RequestEject();
                statusRequested = 1U;
            }
            else if (received == 'r' || received == 'R')
            {
                restartRequested = 1U;
            }
        }

        /* Clear a receive overrun so later status commands can still be received. */
        if ((USART2->ISR & USART_ISR_ORE) != 0U)
        {
            USART2->ICR = USART_ICR_ORECF;
        }

        /*
         * Print only on request, when no asynchronous SD transaction is active.
         * UART_TxStr is blocking, so avoid calling it during an active SD transfer.
         * A failed SD operation is already stopped, so it is safe to report that too.
         */
        if (restartRequested && Archive_App_CanReport())
        {
            restartRequested = 0U;
            if (archiveAppDebug.SafeToRemove && mqttStats.Fault == MQTT_FAULT_NONE &&
                (mqttStats.State == MQTT_ONLINE || mqttStats.State == MQTT_BACKOFF))
            {
                /* After reinsertion, a controlled restart reruns read-only card
                 * validation and advances boot identity before 
                 
                  records. */
                UART_TxStr(USART2, "Restarting to validate inserted archive...\r\n");
                NVIC_SystemReset();
            }
            else
            {
                UART_TxStr(USART2,
                    "Restart refused: need Safe=1 and idle MQTT; otherwise power-cycle the board.\r\n");
            }
        }
        if (statusRequested && Archive_App_CanReport())
        {
            RecordQueueStats_t queue;
            char message[640];
            RecordQueue_GetStats(&queue);
            /* Store counters are 64-bit internally. The prototype UART report
             * displays their low 32 bits; inspect the structure for long runs. */
            snprintf(message, sizeof message,
                "\r\n--- DriveShield archive delivery ---\r\n"
                "State=%u Ready=%lu Safe=%lu EjectBlocked=%lu PrepareFault=%lu StoreFault=%lu\r\n"
                "Recovered=%lu Pending=%lu Saved=%lu CloudAck=%lu Checkpoints=%lu Dirty=%lu\r\n"
                "Used=%lu/%lu Usage=%lu%% Warning=%lu Full=%lu BadSectors=%lu\r\n"
                "Queue=%lu Accepting=%lu TelemetryRejected=%lu EventsRejected=%lu\r\n"
                "SDErrors=%lu SDTimeouts=%lu MQTTFault=%u\r\n"
                "MQTTState=%u Published=%lu PubFail=%lu Reconnects=%lu Pings=%lu Blind=%lu\r\n",
                (unsigned)archiveAppDebug.State,
                (unsigned long)archiveAppDebug.Ready,
                (unsigned long)archiveAppDebug.SafeToRemove,
                (unsigned long)archiveAppDebug.EjectBlocked,
                (unsigned long)archiveAppDebug.PrepareFault,
                (unsigned long)archiveAppDebug.StoreFault,
                (unsigned long)archiveAppDebug.Recovered,
                (unsigned long)archiveAppDebug.Pending,
                (unsigned long)archiveAppDebug.Saved,
                (unsigned long)archiveAppDebug.CloudAcknowledged,
                (unsigned long)archiveAppDebug.Checkpoints,
                (unsigned long)archiveAppDebug.CheckpointDirty,
                (unsigned long)archiveAppDebug.UsedSectors,
                (unsigned long)archiveAppDebug.TotalSectors,
                (unsigned long)archiveAppDebug.UsagePercent,
                (unsigned long)archiveAppDebug.CapacityWarning,
                (unsigned long)archiveAppDebug.Full,
                (unsigned long)archiveAppDebug.BadSectors,
                (unsigned long)queue.Depth,(unsigned long)queue.Accepting,
                (unsigned long)queue.TelemetryRejected,(unsigned long)queue.EventsRejected,
                (unsigned long)sdAsyncDebug.Errors,(unsigned long)sdAsyncDebug.Timeouts,
                (unsigned)mqttStats.Fault,
                (unsigned)mqttStats.State,
                (unsigned long)mqttStats.Published,
                (unsigned long)mqttStats.PublishFailures,
                (unsigned long)mqttStats.Reconnects,
                (unsigned long)mqttStats.Pings,
                (unsigned long)mqttStats.BlindSends);
            UART_TxStr(USART2,message);
            /* A second bounded-size report avoids truncating the existing status.
             * Timings describe real operations; do not pause the debugger during
             * timing runs. UART printing itself contributes to ServiceGapMaxMs. */
            snprintf(message, sizeof message,
                "PrepareMs=%lu RecoveryMs=%lu RecoveryDone=%lu Scanned=%lu\r\n"
                "WriteLastMs=%lu WriteMaxMs=%lu QueueAgeMaxMs=%lu ServiceGapMaxMs=%lu\r\n",
                (unsigned long)archiveAppDebug.PrepareMs,
                (unsigned long)archiveAppDebug.RecoveryMs,
                (unsigned long)archiveAppDebug.RecoveryComplete,
                (unsigned long)archiveAppDebug.ScannedSectors,
                (unsigned long)archiveAppDebug.LastWriteMs,
                (unsigned long)archiveAppDebug.MaxWriteMs,
                (unsigned long)archiveAppDebug.MaxQueueAgeMs,
                (unsigned long)archiveAppDebug.MaxServiceGapMs);
            UART_TxStr(USART2,message);
            /* Actual acquisition/delivery counters remain visible after power cycles.
             * Request status only between raw-capture runs to avoid mixed UART lines. */
            snprintf(message, sizeof message,
                "IMU=%lu Samples=%lu BusErrors=%lu FIFOOverruns=%lu PairErrors=%lu\r\n"
                "Corners=%lu Queued=%lu Pending=%lu Drops=%lu ServiceGapMs=%lu CaptureDrops=%lu\r\n",
                (unsigned long)cornerAppDebug.Imu.State,
                (unsigned long)cornerAppDebug.Imu.Samples,
                (unsigned long)cornerAppDebug.Imu.BusErrors,
                (unsigned long)cornerAppDebug.Imu.Overruns,
                (unsigned long)cornerAppDebug.Imu.PairErrors,
                (unsigned long)cornerAppDebug.Events,
                (unsigned long)cornerAppDebug.Queued,
                (unsigned long)cornerAppDebug.Pending,
                (unsigned long)cornerAppDebug.EventDrops,
                (unsigned long)cornerAppDebug.MaxServiceGapMs,
                (unsigned long)cornerAppDebug.CaptureDrops);
            UART_TxStr(USART2,message);
            statusRequested=0U;
        }
        /* Refresh the monotonic application time. */
        nowMs = SystemTime_GetMs();

        /* Default to no new PVT message this iteration. */
        uint8_t newPvt = 0U;

        /* Only service GPS if its driver initialized successfully. */
        if (gpsInitOK != 0U)
        {
            /* Drain received GPS bytes and decode available messages. */
            newPvt = NEO_M8_Process(nowMs);
        }

        /*
         * Advance RTC synchronization.
         * After synchronization, the RTC runs independently of GPS.
         */
        RTC_GPS_Update(nowMs, newPvt);

        /* Record each newly published PVT, including invalid fixes. */
        if (newPvt != 0U)
        {
            EventTags_RecordGps(
                NEO_M8_Stats.LastPvtMs,     /* Parser observation time. */
                NEO_M8_PVT.lat,            /* Latitude × 10^7. */
                NEO_M8_PVT.lon,            /* Longitude × 10^7. */
                NEO_M8_PVT.hAcc,           /* Accuracy estimate in mm. */
                NEO_M8_Stats.PositionValid /* Position validity. */
            );
        }

        /* Timestamp associated with this potential RTC observation. */
        uint32_t historyMs = SystemTime_GetMs();

        /* Normalize synchronization state to zero or one. */
        uint8_t syncNow =
            (rtcSynchronized != 0U) ? 1U : 0U;

        /*
         * Record RTC history initially, on synchronization changes,
         * and approximately once per second thereafter.
         */
        if (firstUtcObservation != 0U ||
            syncNow != lastRtcSync ||
            (uint32_t)(historyMs - lastUtcHistoryMs) >= 1000U)
        {
            /* Invalid observations retain deterministic calendar values. */
            RTC_DateTime_t utc = {0};

            /* Unsynchronized calendar data is not valid UTC. */
            uint8_t utcOK = 0U;

            if (syncNow != 0U)
            {
                /* Read the calendar through the existing RTC library. */
                utcOK = RTC_GPS_Read(&utc);
            }

            /* Retain the calendar observation and its validity. */
            EventTags_RecordUtc(historyMs, &utc, utcOK);

            /* Schedule the next periodic observation from this time. */
            lastUtcHistoryMs = historyMs;

            /* Remember the synchronization state just observed. */
            lastRtcSync = syncNow;

            /* The initial observation has been recorded. */
            firstUtcObservation = 0U;
        }

        /* Refresh time after servicing GPS and RTC. */
        nowMs = SystemTime_GetMs();

        /* Read the active-low diagnostics-clear button. */
        uint8_t sample =
            (GPIO_Read(GPIOC, 13) != 0U) ? 1U : 0U;

        /* Restart debounce timing whenever the raw input changes. */
        if (sample != buttonRaw)
        {
            buttonRaw = sample;
            buttonChangedMs = nowMs;
        }

        /* Accept a new state after 30 ms without another raw transition. */
        if (buttonRaw != buttonStable &&
            (uint32_t)(nowMs - buttonChangedMs) >= 30U)
        {
            /* Publish the newly debounced button state. */
            buttonStable = buttonRaw;

            if (buttonStable != 0U)
            {
                /* Stable release allows the next press. */
                buttonArmed = 1U;
            }
            else if (buttonArmed != 0U)
            {
                /* Stable press creates exactly one clear request. */
                buttonArmed = 0U;
                CAN_App_RequestClear();
            }
        }

        /* Advance CAN polling and diagnostics scheduling. */
        CAN_App_Update(nowMs);

        /* Process the next queued speed sample through the detector. */
        DrivingEvents_Update();

        /* Local destination for a completed event. */
        DrivingEvent_t completed;

        /* Keep this as the only consumer of the completed-event queue. */
        if (DrivingEvents_PopEvent(&completed) != 0U)
        {
            /* Local destination for the event and its historical tags. */
            TaggedDrivingEvent_t tagged;

            /* Current time bounds the historical observation lookup. */
            uint32_t taggedAtMs = SystemTime_GetMs();

            /* Tag the original start, confirmation, and end timestamps. */
            EventTags_Build(&completed, taggedAtMs, &tagged);

            /* Preserve the original debugger snapshot. */
            lastDrivingEvent = completed;

            /* Preserve the annotated debugger snapshot. */
            lastTaggedDrivingEvent = tagged;

            /* Count produced events independently of queue acceptance. */
            drivingEventRecords++;

            /*
             * Copy the completed event into outgoing storage.
             * Queue-full rejection is counted by the queue module.
             */
            lastEventEnqueueOK =
                RecordQueue_PushEvent(&tagged, SystemTime_GetMs());
        }

        /* Expose OBD speed-queue overflow information in the debugger. */
        speedQueueDropCount = OBD2_GetSpeedQueueDrops();

        /* Refresh time before checking the telemetry capture interval. */
        nowMs = SystemTime_GetMs();

        /* Capture approximately one telemetry record per second. */
        if ((uint32_t)(nowMs - lastTelemetryMs) >= 1000U)
        {
            /* Initialize all telemetry fields to known values. */
            TelemetryRecord_t record = {0};

            /* Assign a monotonic timestamp to this capture. */
            uint32_t captureMs = SystemTime_GetMs();

            /* Number captures within this application run. */
            record.Sequence = telemetryRecords + 1U;

            /* Retain the capture timestamp separately from UTC. */
            record.CapturedMs = captureMs;

            /* Preserve the previous interrupt masking state. */
            uint32_t savedPrimask = __get_PRIMASK();

            /* Prevent CAN interrupts from changing fields during the copy. */
            __disable_irq();

            /* Keep this interrupt-masked section limited to shared data. */
            record.EngineRPM = vehicleData.EngineRPM;
            record.SpeedKmh = vehicleData.Speed_kmh;
            record.EngineLoadPct = vehicleData.EngineLoad_pct;
            record.CoolantTempC = vehicleData.CoolantTemp_C;

            /* Restore the previous interrupt state. */
            __set_PRIMASK(savedPrimask);

            /* Local destination for capture-time UTC and position. */
            EventTag_t tag;

            /* Reuse retained observations without another direct RTC read. */
            EventTags_Get(captureMs, captureMs, &tag);

            /* Copy estimated UTC and its independent validity. */
            record.Utc = tag.Utc;
            record.UtcValid = tag.UtcValid;

            /* Copy the selected position. */
            record.LatitudeE7 = tag.LatitudeE7;
            record.LongitudeE7 = tag.LongitudeE7;

            /* Preserve position quality and freshness information. */
            record.HorizontalAccuracyMm = tag.HorizontalAccuracyMm;
            record.GpsAgeMs = tag.GpsAgeMs;
            record.PositionValid = tag.PositionValid;

            /* Publish the completed capture for debugger inspection. */
            lastTelemetryRecord = record;

            /* Count captures even when outgoing storage is full. */
            telemetryRecords++;

            /*
             * Copy this telemetry record into queue-owned memory.
             * The local record can go out of scope after this call.
             */
            lastTelemetryEnqueueOK =
                RecordQueue_PushTelemetry(
                    &record,
                    SystemTime_GetMs()
                );

            /* Schedule the next capture from the actual capture time. */
            lastTelemetryMs = captureMs;
        }

        

        /* Normal local destination for the queue statistics API. */
        RecordQueueStats_t queueSnapshot;

        /* Obtain the current queue counters. */
        RecordQueue_GetStats(&queueSnapshot);

        /* Publish the counters for debugger inspection. */
        recordQueueStats = queueSnapshot;

        /* Continue the existing periodic debug output. */
        //DebugOutput_Update(SystemTime_GetMs());
    }
}