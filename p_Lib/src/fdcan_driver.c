#include "stm32g0b1xx.h"
#include "fdcan_driver.h"
#include "gpio.h"

// Global telemetry variables

// STM32G0B1 FDCAN Message RAM Base Address
#define FDCAN_MSG_RAM_BASE  (SRAMCAN_BASE + 0x350UL)

// Hardcoded STM32G0 Message RAM Offsets
#define FILTER_OFFSET  0x0000 // Standard Filters fixed at 0x0000
#define RXFIFO0_OFFSET 0x002C // Rx FIFO 0 fixed at 0x00B0
#define TXBUF_OFFSET   0x009E // Tx Buffers fixed at 0x0278
#define ELEMENT_SIZE   72     // Fixed 72 bytes (18 words) per Tx/Rx element

volatile uint32_t speedResponseCount = 0;
//To send an OBD-II PID, we need to copy the struct into specific 32-bit Tx Buffer memory addresses,
//then set the corresponding bit in the FDCAN_TXBAR register to notify the hardware it is ready to send.
uint8_t FDCAN_Transmit(CAN_Frame_t *frame)
{
    //Buffer 0 still has a pending transmission
    if(FDCAN2->TXBRP & (1UL << 0))
    {
      return 0;
    }
    // Cast to 32-bit pointer and add the word offset
    uint32_t *ramBase = (uint32_t *)FDCAN_MSG_RAM_BASE;
    volatile uint32_t *txElement = ramBase + TXBUF_OFFSET;

    // T0: standard id is shifted by 18 bits
    txElement[0] = (frame->Identifier << 18);

    // T1: data length code is shifted by 16 bits
    txElement[1] = (frame->DLC << 16);

    // T2: data bytes 0 to 3
    txElement[2] = ((uint32_t)frame->Data[3] << 24) 
                  | ((uint32_t)frame->Data[2] << 16) 
                  | ((uint32_t)frame->Data[1] << 8) 
                  | (uint32_t)frame->Data[0];

    // T3: data bytes 4 to 7
    txElement[3] = ((uint32_t)frame->Data[7] << 24) |
                   ((uint32_t)frame->Data[6] << 16) |
                   ((uint32_t)frame->Data[5] << 8) |
                    (uint32_t)frame->Data[4];

    // Trigger Transmission for Buffer 0
    FDCAN2->TXBAR = (1UL << 0);
    return 1;
}

//Extract the raw 32-bit words from the Message Ram get back into the struck.
//utilizing the FDCAN_RXF0S register to find the current Get Index location of the new message. 
//Acknowledge the read via FDCAN_RXF0A so the hardware advances the FIFO read index
void FDCAN_Read_RxFIFO0(CAN_Frame_t *frame)
{
    // Read the get index from FDCAN_RXF0S
    uint8_t getIndex = (FDCAN2->RXF0S >> 8) & 0x3F;

    uint32_t *ramBase = (uint32_t *)FDCAN_MSG_RAM_BASE;
    
    // CRITICAL: Multiply by 18 words (72 bytes) per element
    volatile uint32_t *rxElement = ramBase + RXFIFO0_OFFSET + (getIndex * 18);

    // Extract Word R0: Shift ID right by 18 bits
    frame->Identifier = (rxElement[0] >> 18) & 0x7FF;

    // Extract Word R1: Shift right by 16 bits to get DLC
    frame->DLC = (rxElement[1] >> 16) & 0xF;

    // Extract Word R2 (Data 0-3) and Word R3 (Data 4-7)
    frame->Data[0] = (rxElement[2] >> 0)  & 0xFF;
    frame->Data[1] = (rxElement[2] >> 8)  & 0xFF;
    frame->Data[2] = (rxElement[2] >> 16) & 0xFF;
    frame->Data[3] = (rxElement[2] >> 24) & 0xFF;
    
    frame->Data[4] = (rxElement[3] >> 0)  & 0xFF;
    frame->Data[5] = (rxElement[3] >> 8)  & 0xFF;
    frame->Data[6] = (rxElement[3] >> 16) & 0xFF;
    frame->Data[7] = (rxElement[3] >> 24) & 0xFF;

    // Acknowledge the FIFO read
    FDCAN2->RXF0A = getIndex;
}
//This function enables the clocks for GPIOD and FDCAN peripheral,
//routes PD12 and PD13 to their FDCAN AFs(AF3), and configures the FDCAN_CCR register
//to lock the controller into Classical CAN 2.0 mode.
void FDCAN_Init(void)
{
    // Enable Clocks for GPIOB and FDCAN
    RCC->IOPENR |= RCC_IOPENR_GPIOBEN;
    RCC->APBENR1 |= RCC_APBENR1_FDCANEN; 

    // PB12 and PB13 as AF3
    GPIO_InitAlternateF(GPIOB, 12, 3);
    GPIO_InitAlternateF(GPIOB, 13, 3);

    // Enter Initialization Mode
    FDCAN2->CCCR |= FDCAN_CCCR_INIT;
    
    // Wait until hardware acknowledges INIT mode
    while ((FDCAN2->CCCR & FDCAN_CCCR_INIT) == 0);

    // Enable Configuration Change
    FDCAN2->CCCR |= FDCAN_CCCR_CCE;

    // Enforce Classical CAN 2.0 Mode for OBD-II
    FDCAN2->CCCR &= ~FDCAN_CCCR_FDOE; // Clear FD Operation Enable
    FDCAN2->CCCR &= ~FDCAN_CCCR_BRSE; // Clear Bit Rate Switch Enable 

    // --- RESTORED: Configure Message RAM Allocation ---
    FDCAN2->RXGFC = (2UL << FDCAN_RXGFC_ANFE_Pos) | // Reject non-matching Extended
                    (2UL << FDCAN_RXGFC_ANFS_Pos) | // Reject non-matching Standard
                    (1UL << FDCAN_RXGFC_LSS_Pos);   // Use 1 Standard Filter        
    
    // Set Rx FIFO 0 Start Address and Size (4 elements is plenty)
    //FDCAN2->RXF0C = (RXFIFO0_OFFSET << FDCAN_RXF0C_F0SA_Pos) | 
   //                 (4UL << FDCAN_RXF0C_F0S_Pos);          

    // Set Tx Buffer Start Address
    //FDCAN2->TXBC = (TXBUF_OFFSET << FDCAN_TXBC_TBSA_Pos); 

    
    
    
}

//More on Configuration of Message Ram Allocation
/**Older Can controllers had dedicated hardware registers for transmitting and receiving
(e.g., Mailbox1, Mailbox2). The FDCAN controller does not. It is attached to completely blank
1-Kbyte SRAM Block (256 words of 32 bits )

At power-up, the controller does not know where to put incoming messages and where to look for 
outgoing messages, or where to store ID filters. If we dont draw boundaries, it will default everything to
memory address 0x0000.

For Classical CAN 2.0 (8-byte payloads) memory elements consume
for ID Filter = 1 word per filter
for Rx FIFO Element = 4 words per message (2 for id, 2 for 8 data bytes)
for Tx Buffer = 4 words per message

Above we allocated 64 elements for RxFIFO 0,
RXGFC tells hardware what to do with CAN frames that do not match the OBD-II filters
We set ANFS and ANFE to 2 cause that means reject.
Bit Position:   [ 31 ....... 6 ] [ 5     4 ] [ 3     2 ] [ 1 ]  [ 0 ]
Field Name:     [   Reserved   ] [  ANFS   ] [  ANFE   ] [RRFS] [RRFE]

RXF0C
Bit Position:   [ 31 ..... 23 ] [ 22 .... 16 ] [ 15 ......... 2 ] [ 1  0 ]
Field Name:     [  Reserved   ] [ F0S (Size) ] [ F0SA (Start)   ] [ Rsvd ]

Rx FIFO 0 start - where to put the incoming message, and size means, the size allowed at once
Tx start - where to look to tranmit a message

*/

void FDCAN_Enable_Loopback(void)
{
    //Note, FDCAN must be in INIT and CCE mode

    //Unlock the TEST register
    FDCAN2->CCCR |= FDCAN_CCCR_TEST;

    //Activate Loop Back Mode
    FDCAN2->TEST |= FDCAN_TEST_LBCK;

    //Disconnects physical RX pin, routing TX to RX internally
    FDCAN2->CCCR |= FDCAN_CCCR_MON;

    //Exit Init Mode to start the Controller
    FDCAN2->CCCR &= ~FDCAN_CCCR_INIT;

    //Wait for hardware to synchronize to the bus
    while((FDCAN2->CCCR & FDCAN_CCCR_INIT) != 0);
}

//CAN bust network generally works at 500kbps 
/* 64MHz clock, 500 kbps target rate = 128 clock cycles per CAN biy */
void FDCAN_SetBaudRate(void)
{
    //Note, FDCAN must be in INIT and CCE mode

    //CAN bit is constructed from smaller slices called Time Quanta. For Classical
    //Can networks, highly reliable bit length is 16 TQ per bit.
    //To get 16TQ out of 128 clock cycles = 128 / 16 => 8 clock cycles per TQ and that is what we write to the PRESCALER
    //Clear the existing NBTP (Nominal Bit Timing & Prescaler) register
    FDCAN2->NBTP = 0;

    //Prescaler(NBRP); 8-1 = 7 
    FDCAN2->NBTP |= (7UL << FDCAN_NBTP_NBRP_Pos);

    //The hardware divides these 16TQ into three distinct segments to determince exactly when to 'read' the voltage on the wire.
    //Sync Segment = Always 1TQ.
    //Because vehicle wiring harnesses are long and electrically noisy, 
    //OBD-II networks typically wait to sample the bit until about the 80% mark to ensure the voltage has settled.

    //Time Segment 1 (NTSEG1) : 12- 1 = 11 ( time before the read happens)
    FDCAN2->NBTP |= (11UL << FDCAN_NBTP_NTSEG1_Pos);

    // Time Segment 2 (NTSEG2): 3 - 1 = 2 (time after the read happens)
    FDCAN2->NBTP |= (2UL << FDCAN_NBTP_NTSEG2_Pos);

    //Your STM32 clock and the car ECU's clock are never perfectly identical;
    //one will drift slightly due to temperature or manufacturing tolerances. 
    //The NSJW field tells your FDCAN controller how many Time Quanta it is allowed to artificially stretch or shrink a bit to stay in sync with the car. 
    //We set this to 3 TQ (written as 2), which gives the controller plenty of flexibility to absorb clock drift.
   
    // Sync Jump Width (NSJW): 3 - 1 = 2 (Allows the clock to flex by 3 TQ to stay in sync)
    FDCAN2->NBTP |= (2UL << FDCAN_NBTP_NSJW_Pos);

}

void FDCAN_SetStandardFilter(uint16_t filter_id)
{
    //Cast the physical message ram address for the filter to 32-bit pointer
    //volatile uint32_t *filterRAM = (volatile uint32_t *)(SRAMCAN_BASE + (FILTER_OFFSET * 4));
    volatile uint32_t *filterRAM = (volatile uint32_t *)(FDCAN_MSG_RAM_BASE + (FILTER_OFFSET * 4));
    //Constuct the 32-bit Filter Element Word
    uint32_t filterElement = 0;

    filterElement |= (2UL << 30); //SFT: Classic Filter
    filterElement |= (1UL << 27); //SFEC: Store in Rx FIFO 0
    filterElement |= (filter_id << 16); //SFID1: 0x7E8
    filterElement |= (0x7FFUL); //SFID2: Classic 0x7FF (Exact Match Mask)

    //Write it into the Message RAM
    filterRAM[0] = filterElement;

    /*
    Standard Filter Type
    Bits 31 and 30 define the type of filter you are using.
    The Value 2 configures it as a Classic Filter, which tells that we are gonna provide 
    Specific ID to look for and a mask to define which bits of that ID we need.

    Standard Filter Element Configuration
    Bits 29, 28, and 27 define the action hardware should take if an incoming message matches the filter
    The Value 1 commands the hardware to drop the matching message into Rx FIFO 0

    Standard Filter ID 
    Bits 26 to 16 hold the actual 11-bit CAN ID we search for.
    passing 0x7E8 (the ECU Response ID) and shifting it  by 16 bits to sit in that block

    Standard Filter ID2/ Mask = 0x7FFUL
    bits 10 to 0 hold the mask, 
    0x7FF means eleven 1s in binary
    so that we mean that we need a 100% match to the asked ID.
     */
    
}

void FDCAN_Interrupt_Config(void)
{
    //Enable Rx FIFO 0 New Message Interrupt
    FDCAN2->IE |= (1UL << 0); //IE = Interrupt Register

    //Route to Interrupt Line 0 (EINT0)
    FDCAN2->ILS &= ~(1UL << 0); //ILS = Interrupt Line  Select Register 

    //Enable Interrupt Line 0
    FDCAN2->ILE |= (1UL << 0);  //ILE = Interrupt Line Enable Register

    //Enable in Cotex-M0+ NVIC
    NVIC_EnableIRQ(TIM16_FDCAN_IT0_IRQn);
}

void TIM16_FDCAN_IT0_IRQHandler(void)
{
    //if interrupt caused by Rx FIFO 0
    if(FDCAN2->IR & FDCAN_IR_RF0N)
    {
      //Clear the interrup flag
      FDCAN2->IR = FDCAN_IR_RF0N;
      
      // Take a snapshot of how many frames are waiting.
      // and tells us how many frames needs to be read during this interrupt
      // so that incoming would not get missed and be read in next rather than leaving 2 frames
      // waiting, without another notification to make us read them.
      uint32_t pending =
          (FDCAN2->RXF0S & FDCAN_RXF0S_F0FL_Msk)
          >> FDCAN_RXF0S_F0FL_Pos;

      while(pending > 0)
      {
      
        CAN_Frame_t rxFrame;
        FDCAN_Read_RxFIFO0(&rxFrame); //Extract the frame

        //Pass the frame to OBD-II parser
        OBD2_ParseResponse(&rxFrame);

        pending--;
      }
        
    }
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




volatile OBD2_Telemetry_t vehicleData = {0}; // Initialize all to 0
volatile OBD2_Diagnostics_t vehicleDiagnostics = {0};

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
void FDCAN_Start(void)
{
    // Ensure test mode and bus monitoring are turned OFF
    FDCAN2->CCCR &= ~FDCAN_CCCR_TEST;
    FDCAN2->CCCR &= ~FDCAN_CCCR_MON;
    FDCAN2->TEST &= ~FDCAN_TEST_LBCK;

    // Leave Initialization mode to connect to the physical bus
    FDCAN2->CCCR &= ~FDCAN_CCCR_INIT;
    while ((FDCAN2->CCCR & FDCAN_CCCR_INIT) != 0);
}