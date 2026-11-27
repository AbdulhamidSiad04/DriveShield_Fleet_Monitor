#include "stm32g0b1xx.h"
#include "obd2.h"
#include "fdcan_driver.h"
#include "gpio.h"
#include "system_time.h"
#include "stdio.h"

volatile OBD2_Telemetry_t vehicleData = {0}; // Initialize all to 0
volatile OBD2_Diagnostics_t vehicleDiagnostics = {0};
volatile uint32_t speedResponseCount = 0;
static volatile uint32_t responseCounts[OBD2_RESPONSE_COUNT] = {0};
static volatile OBD2_SpeedSample_t latestSpeedSample = {0};

#define SPEED_QUEUE_CAPACITY 16U
static volatile OBD2_SpeedSample_t speedQueue[SPEED_QUEUE_CAPACITY];

//Next position to write and next positon to read
static volatile uint8_t speedQueueWrite = 0U;
static volatile uint8_t speedQueueRead = 0U;

//Number of samples currently waiting
static volatile uint8_t speedQueueCount = 0U;
static volatile uint32_t speedQueueDrops = 0U;

//This is a circular queue: after slot 15, the index returns to slot 0

//Called only from the CAN receive interrupt.
//If full, preserve the existing queued samples and discard this new sample. Count the loss so it is observable

static void OBD2_PushSpeedSample(const OBD2_SpeedSample_t *sample)
{
    if(speedQueueCount >= SPEED_QUEUE_CAPACITY)
    {
        speedQueueDrops++;
        return;
    }

    speedQueue[speedQueueWrite] = *sample;

    speedQueueWrite++;
    if(speedQueueWrite >= SPEED_QUEUE_CAPACITY)
    {
        speedQueueWrite = 0U;
    }
    speedQueueCount++;

}

//Called from the main-loop code. Protech the copy and queue updates from the receive ISR.
uint8_t OBD2_PopSpeedSample(OBD2_SpeedSample_t *sample)
{
    if(sample == NULL)
    {
        return 0U;
    }
    uint32_t previousMask = __get_PRIMASK();
    __disable_irq();

    if (speedQueueCount == 0U)
    {
        __set_PRIMASK(previousMask);
        return 0U;
    }

    *sample = speedQueue[speedQueueRead];
    speedQueueRead++;
    if(speedQueueRead >= SPEED_QUEUE_CAPACITY)
    {
        speedQueueRead = 0U;
    }
    speedQueueCount--;

    __set_PRIMASK(previousMask);
    return 1U;
}

uint32_t OBD2_GetSpeedQueueDrops(void)
{
    return speedQueueDrops;
}

uint8_t OBD2_RequestPID(uint8_t pid)
{
    CAN_Frame_t txFrame;
    txFrame.Identifier = 0x7DF; //Standard OBD-II Request ID
    txFrame.DLC = 8;

    //ISO 15765-4 Standard Request Payload
    txFrame.Data[0] = 0x02; //number of additional data bytes
    txFrame.Data[1] = 0x01; //Mode 01: Show Current Data
    txFrame.Data[2] = pid; // 0x0C for RPM, 0x0D for Speed
    txFrame.Data[3] = 0x00;
    txFrame.Data[4] = 0x00;
    txFrame.Data[5] = 0x00;
    txFrame.Data[6] = 0x00;
    txFrame.Data[7] = 0x00;

    return FDCAN_Transmit(&txFrame);
    //using the return [1, 0]
    //1 means requested to can controller
    //0 means transmitter busy, request not submitted
}

void OBD2_ParseResponse(CAN_Frame_t *frame)
{
    // Validate pointer, expected ECU identifier and actual byte count.
    if (frame == NULL ||
        frame->Identifier != 0x7E8 ||
        frame->DLC < 2 ||
        frame->DLC > 8)
    {
        return;
    }

    uint8_t payloadLength = frame->Data[0];

    // Accept only single-frame payloads that fit in the received bytes.
    if (payloadLength < 1 ||
        payloadLength > 7 ||
        (payloadLength + 1U) > frame->DLC)
    {
        return;
    }
    
    // Mode 04 positive response
    if(frame->Data[1] == 0x44)
    {
      if(payloadLength != 1U)
      {
        return;
      }

      vehicleDiagnostics.ClearResponseCount++;

      responseCounts[OBD2_RESPONSE_CLEAR]++;
      return;

    }
    // Mode 03 positive response: stored diagnostic trouble codes.
    if (frame->Data[1] == 0x43)
    {
        // Require service byte and code count.
        if (payloadLength < 2)
        {
            return;
        }

        uint8_t count = frame->Data[2];

        // Payload: service + count + two bytes per code.
        if (count > OBD2_MAX_STORED_DTCS ||
            payloadLength != (2U + 2U * count))
        {
            return;
        }

        for (uint8_t i = 0; i < OBD2_MAX_STORED_DTCS; i++)
        {
            if (i < count)
            {
                uint8_t offset = 3U + 2U * i;

                vehicleDiagnostics.Codes[i] =
                    (uint16_t)(
                        ((uint16_t)frame->Data[offset] << 8) |
                        frame->Data[offset + 1U]
                    );
            }
            else
            {
                // Clear slots no longer present in the latest reply.
                vehicleDiagnostics.Codes[i] = 0;
            }
        }

        vehicleDiagnostics.Count = count;
        vehicleDiagnostics.ResponseCount++;
        
        responseCounts[OBD2_RESPONSE_STORED_DTCS]++;
        return;
    }

    // Mode 01 telemetry requires service, PID and at least one value.
    if (frame->DLC < 4)
    {
        return;
    }

    if (frame->Data[1] == 0x41)
    {
        uint8_t pid = frame->Data[2];

        switch (pid)
        {
            case 0x00:
            {
                // Payload: 41, 00, A, B, C, D.
                if (payloadLength != 0x06U)
                {
                    return;
                }

                // For now, acknowledge this valid response.
                // Decoding the supported-PID bitmap can follow separately.
                responseCounts[OBD2_RESPONSE_SUPPORTED_PIDS]++;
                break;
            }
            case 0x01: // Monitor status since diagnostics were cleared
            {
              //Payload: 41, 01, A, B, C, D.
              if(payloadLength != 0x06 || frame->DLC < 7)
              {
                return;
              }

              uint8_t a = frame->Data[3];

              vehicleDiagnostics.MilOn =  (uint8_t)((a >> 7) & 0x01U);
              vehicleDiagnostics.ReportedStoredCount =
                                                       (uint8_t)(a & 0x7FU);

              vehicleDiagnostics.ReadinessB = frame->Data[4];
              vehicleDiagnostics.ReadinessC = frame->Data[5];
              vehicleDiagnostics.ReadinessD = frame->Data[6];
              vehicleDiagnostics.StatusResponseCount++;
              responseCounts[OBD2_RESPONSE_STATUS]++;
              break;
            }
            case 0x0C: // Engine RPM
            {
                if (frame->DLC < 5 || payloadLength != 0x04)
                {
                    return;
                }

                // RPM = ((A * 256) + B) / 4.
                vehicleData.EngineRPM =
                    (((uint32_t)frame->Data[3] << 8) |
                     frame->Data[4]) / 4U;

                responseCounts[OBD2_RESPONSE_RPM]++;
                break;
            }

            case 0x0D: // Vehicle speed
            {
                if (payloadLength != 0x03)
                {
                    return;
                }
                OBD2_SpeedSample_t sample;


                uint32_t receivedMs = SystemTime_GetMs();
                uint32_t speedKmh = frame->Data[3];

                vehicleData.Speed_kmh = speedKmh;
                

                sample.SpeedKmh = speedKmh;
                sample.ReceivedMs = receivedMs;
                sample.Sequence = latestSpeedSample.Sequence+1U;
                sample.Valid = 1U;

                //Capture the latest timestamped speed sample
                latestSpeedSample = sample;
                
                //Queue: preserves samples for sequential processing
                OBD2_PushSpeedSample(&sample);

                speedResponseCount++;
                  
                responseCounts[OBD2_RESPONSE_SPEED]++;
                break;
            }

            case 0x04: // Calculated engine load
            {
                if (payloadLength != 0x03)
                {
                    return;
                }

                // Load (%) = (A * 100) / 255.
                vehicleData.EngineLoad_pct =
                    (uint8_t)((frame->Data[3] * 100U) / 255U);

                responseCounts[OBD2_RESPONSE_LOAD]++;
                break;

            }

            case 0x05: // Engine coolant temperature
            {
                if (payloadLength != 0x03)
                {
                    return;
                }

                // Temperature (°C) = A - 40.
                vehicleData.CoolantTemp_C =
                    (int16_t)((int)frame->Data[3] - 40);

                responseCounts[OBD2_RESPONSE_COOLANT]++;
                break;

            }

            default:
                // Unsupported PID: leave existing values unchanged.
                break;
        }
    }
}

uint32_t OBD2_GetRPM(void)
{
    return vehicleData.EngineRPM;
}

uint32_t OBD2_GetSpeed(void)
{
    return vehicleData.Speed_kmh;
}

uint8_t OBD2_RequestStoredDTCs(void)
{
  CAN_Frame_t frame = {
                      .Identifier = 0x7DF, 
                      .DLC = 8,
                      .Data = {0x01, 0x03, 0, 0, 0, 0, 0, 0}};

  return FDCAN_Transmit(&frame);
}


uint8_t OBD2_RequestClearDiagnostics(void)
{
    CAN_Frame_t frame = {
        .Identifier = 0x7DF,
        .DLC = 8,
        .Data = {0x01, 0x04, 0, 0, 0, 0, 0, 0}
    };

    return FDCAN_Transmit(&frame);
}



uint32_t OBD2_GetResponseCount(OBD2_ResponseType_t response)
{
    if ((unsigned int)response >=
        (unsigned int)OBD2_RESPONSE_COUNT)
    {
        return 0U;
    }

    return responseCounts[response];
}

void OBD2_GetSpeedSample(OBD2_SpeedSample_t *sample)
{
    if(sample == NULL)
    {
        return;
    }

    //CAN interrupt updates this structure
    //Prevent it form changing halfway through
    uint32_t previousMask = __get_PRIMASK();
    __disable_irq();

    *sample = latestSpeedSample;
    __set_PRIMASK(previousMask);
}