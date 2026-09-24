#include "stm32g0b1xx.h"
#include "fdcan_driver.h"
#include "gpio.h"

// Global telemetry variables
volatile uint32_t vehicle_rpm = 0;
volatile uint32_t vehicle_speed_kmh = 0;

// STM32G0B1 FDCAN Message RAM Base Address
#define FDCAN_MSG_RAM_BASE 0x4000B400UL 

// Hardcoded STM32G0 Message RAM Offsets
#define FILTER_OFFSET  0x0000 // Standard Filters fixed at 0x0000
#define RXFIFO0_OFFSET 0x002C // Rx FIFO 0 fixed at 0x00B0
#define TXBUF_OFFSET   0x009E // Tx Buffers fixed at 0x0278
#define ELEMENT_SIZE   72     // Fixed 72 bytes (18 words) per Tx/Rx element

//To send an OBD-II PID, we need to copy the struct into specific 32-bit Tx Buffer memory addresses,
//then set the corresponding bit in the FDCAN_TXBAR register to notify the hardware it is ready to send.
void FDCAN_Transmit(CAN_Frame_t *frame)
{
    // Cast to 32-bit pointer and add the word offset
    uint32_t *ramBase = (uint32_t *)FDCAN_MSG_RAM_BASE;
    volatile uint32_t *txElement = ramBase + TXBUF_OFFSET;

    // T0: standard id is shifted by 18 bits
    txElement[0] = (frame->Identifier << 18);

    // T1: data length code is shifted by 16 bits
    txElement[1] = (frame->DLC << 16);

    // T2: data bytes 0 to 3
    txElement[2] = (frame->Data[3] << 24) | (frame->Data[2] << 16) | (frame->Data[1] << 8) | frame->Data[0];

    // T3: data bytes 4 to 7
    txElement[3] = (frame->Data[7] << 24) | (frame->Data[6] << 16) | (frame->Data[5] << 8) | frame->Data[4];

    // Trigger Transmission for Buffer 0
    FDCAN1->TXBAR = (1 << 0);
}

//Extract the raw 32-bit words from the Message Ram get back into the struck.
//utilizing the FDCAN_RXF0S register to find the current Get Index location of the new message. 
//Acknowledge the read via FDCAN_RXF0A so the hardware advances the FIFO read index
void FDCAN_Read_RxFIFO0(CAN_Frame_t *frame)
{
    // Read the get index from FDCAN_RXF0S
    uint8_t getIndex = (FDCAN1->RXF0S >> 8) & 0x3F;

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
    FDCAN1->RXF0A = getIndex;
}
//This function enables the clocks for GPIOD and FDCAN peripheral,
//routes PD12 and PD13 to their FDCAN AFs(AF3), and configures the FDCAN_CCR register
//to lock the controller into Classical CAN 2.0 mode.
void FDCAN_Init(void)
{
    // Enable Clocks for GPIOD and FDCAN
    RCC->IOPENR |= RCC_IOPENR_GPIODEN;
    RCC->APBENR1 |= RCC_APBENR1_FDCANEN; 

    // PD12 and PD13 as AF3
    GPIO_InitAlternateF(GPIOD, 12, 3);
    GPIO_InitAlternateF(GPIOD, 13, 3);

    // Enter Initialization Mode
    FDCAN1->CCCR |= FDCAN_CCCR_INIT;
    
    // Wait until hardware acknowledges INIT mode
    while ((FDCAN1->CCCR & FDCAN_CCCR_INIT) == 0);

    // Enable Configuration Change
    FDCAN1->CCCR |= FDCAN_CCCR_CCE;

    // Enforce Classical CAN 2.0 Mode for OBD-II
    FDCAN1->CCCR &= ~FDCAN_CCCR_FDOE; // Clear FD Operation Enable
    FDCAN1->CCCR &= ~FDCAN_CCCR_BRSE; // Clear Bit Rate Switch Enable 

    // --- RESTORED: Configure Message RAM Allocation ---
    FDCAN1->RXGFC = (2UL << FDCAN_RXGFC_ANFE_Pos) | // Reject non-matching Extended
                    (2UL << FDCAN_RXGFC_ANFS_Pos) | // Reject non-matching Standard
                    (1UL << FDCAN_RXGFC_LSS_Pos);   // Use 1 Standard Filter        
    
    // Set Rx FIFO 0 Start Address and Size (4 elements is plenty)
    //FDCAN1->RXF0C = (RXFIFO0_OFFSET << FDCAN_RXF0C_F0SA_Pos) | 
   //                 (4UL << FDCAN_RXF0C_F0S_Pos);          

    // Set Tx Buffer Start Address
    //FDCAN1->TXBC = (TXBUF_OFFSET << FDCAN_TXBC_TBSA_Pos); 

    
    
    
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
    FDCAN1->CCCR |= FDCAN_CCCR_TEST;

    //Activate Loop Back Mode
    FDCAN1->TEST |= FDCAN_TEST_LBCK;

    //Disconnects physical RX pin, routing TX to RX internally
    FDCAN1->CCCR |= FDCAN_CCCR_MON;

    //Exit Init Mode to start the Controller
    FDCAN1->CCCR &= ~FDCAN_CCCR_INIT;

    //Wait for hardware to synchronize to the bus
    while((FDCAN1->CCCR & FDCAN_CCCR_INIT) != 0);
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
    FDCAN1->NBTP = 0;

    //Prescaler(NBRP); 8-1 = 7 
    FDCAN1->NBTP |= (7UL << FDCAN_NBTP_NBRP_Pos);

    //The hardware divides these 16TQ into three distinct segments to determince exactly when to 'read' the voltage on the wire.
    //Sync Segment = Always 1TQ.
    //Because vehicle wiring harnesses are long and electrically noisy, 
    //OBD-II networks typically wait to sample the bit until about the 80% mark to ensure the voltage has settled.

    //Time Segment 1 (NTSEG1) : 12- 1 = 11 ( time before the read happens)
    FDCAN1->NBTP |= (11UL << FDCAN_NBTP_NTSEG1_Pos);

    // Time Segment 2 (NTSEG2): 3 - 1 = 2 (time after the read happens)
    FDCAN1->NBTP |= (2UL << FDCAN_NBTP_NTSEG2_Pos);

    //Your STM32 clock and the car ECU's clock are never perfectly identical;
    //one will drift slightly due to temperature or manufacturing tolerances. 
    //The NSJW field tells your FDCAN controller how many Time Quanta it is allowed to artificially stretch or shrink a bit to stay in sync with the car. 
    //We set this to 3 TQ (written as 2), which gives the controller plenty of flexibility to absorb clock drift.
   
    // Sync Jump Width (NSJW): 3 - 1 = 2 (Allows the clock to flex by 3 TQ to stay in sync)
    FDCAN1->NBTP |= (2UL << FDCAN_NBTP_NSJW_Pos);

}

void FDCAN_SetStandardFilter(uint16_t filter_id)
{
    //Cast the physical message ram address for the filter to 32-bit pointer
    volatile uint32_t *filterRAM = (volatile uint32_t *)(SRAMCAN_BASE + (FILTER_OFFSET * 4));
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
    FDCAN1->IE |= (1UL << 0); //IE = Interrupt Register

    //Route to Interrupt Line 0 (EINT0)
    FDCAN1->ILS &= ~(1UL << 0); //ILS = Interrupt Line  Select Register 

    //Enable Interrupt Line 0
    FDCAN1->ILE |= (1UL << 0);  //ILE = Interrupt Line Enable Register

    //Enable in Cotex-M0+ NVIC
    NVIC_EnableIRQ(TIM16_FDCAN_IT0_IRQn);
}

void TIM16_FDCAN_IT0_IRQHandler(void)
{
    //if interrupt caused by Rx FIFO 0
    if(FDCAN1->IR & (1UL << 0))
    {
        CAN_Frame_t rxFrame;
        FDCAN_Read_RxFIFO0(&rxFrame); //Extract the frame

        //Pass the frame to OBD-II parser
        OBD2_ParseResponse(&rxFrame);

        //Clear the interrup flag
        FDCAN1->IR = (1UL << 0);

    }
}

void OBD2_RequestPID(uint8_t pid)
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
}



void OBD2_ParseResponse(CAN_Frame_t *frame)
{
    //Verify it is an ECU response (0x7E8) for Mode 01 (0x41)
    if(frame->Identifier == 0x7E8 && frame->Data[1] == 0x41)
    {
        uint8_t pid = frame->Data[2];
        
        if(pid == 0x0C)
        {
            //RPM formula: ((A * 256 ) + B) / 4
            vehicle_rpm = ((frame->Data[3] << 8) | frame->Data[4]) / 4; 
        }
        else if(pid == 0x0D)
        {
            vehicle_speed_kmh = frame->Data[3]+1;
        }
    }
}

uint32_t OBD2_GetRPM(void) { 
    return vehicle_rpm; 
}

uint32_t OBD2_GetSpeed(void) { 
    return vehicle_speed_kmh;
}