#include "stm32g0b1xx.h"
#include "obd2.h"
#include "fdcan_driver.h"
#include "gpio.h"
volatile OBD2_Telemetry_t vehicleData = {0}; // Initialize all to 0
volatile OBD2_Diagnostics_t vehicleDiagnostics = {0};
volatile uint32_t speedResponseCount = 0;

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

                break;
            }

            case 0x0D: // Vehicle speed
            {
                if (payloadLength != 0x03)
                {
                    return;
                }

                vehicleData.Speed_kmh = frame->Data[3];
                speedResponseCount++;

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