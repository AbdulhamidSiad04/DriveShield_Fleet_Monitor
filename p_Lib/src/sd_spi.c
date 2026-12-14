#include "stm32g0b1xx.h"
#include "sd_spi.h"
#include "spi.h"
#include "gpio.h"
#include "system_time.h"

volatile uint8_t sdDebugLastCommand = 0xFFU;
volatile uint8_t sdDebugLastResponse = 0xFFU;
volatile uint8_t sdDebugCMD0  = 0xFFU;
volatile uint8_t sdDebugCMD8  = 0xFFU;
volatile uint8_t sdDebugCMD55 = 0xFFU;
volatile uint8_t sdDebugACMD41 = 0xFFU;
volatile uint8_t sdDebugCMD58 = 0xFFU;

volatile uint32_t sdDebugInitAttempts = 0U;
volatile uint32_t sdDebugOCR = 0U;
volatile uint32_t sdDebugR7 = 0U;

void SD_SPI_Hardware_Init(void)
{
  //Enable Peripheral Clocks
  RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
  RCC->APBENR2 |= RCC_APBENR2_SPI1EN;

  //CS is active low, therefore High = Deselected
  GPIO_InitOutput(GPIOA, 4);
  GPIO_Set(GPIOA, 4);
  
  GPIO_InitAlternateF(GPIOA, 5, 0);
  GPIO_InitAlternateF(GPIOA, 6, 0);
  GPIO_InitAlternateF(GPIOA, 7, 0);

  //We will need the commented out code of gpio lib at last:)
  //The GPIO pins are in low speed mode, and at high speed, those square waves turn into 
  //sloppy shark fins, corrupting data
  GPIOA->OSPEEDR |= (3U << GPIO_OSPEEDR_OSPEED5_Pos) | 
                    (3U << GPIO_OSPEEDR_OSPEED6_Pos) |
                    (3U << GPIO_OSPEEDR_OSPEED7_Pos);
  
  //Initialize SPI1
  //We use Div 128 as the divisor which will put the closk to 500KHz which is close to the 400KHz limit of the modern cards
  SPI_Init(SPI1, DIV_256, 0, 0); //the 0, 0 because SDCARDS operates in SPI mode 0

}

//GPIO_Clear pa4 = Hey Sd Card, start listening.
//GPIO_Set pa4 = conversation over.

/*
Every SD card in the world wakes up in a propietary SD Bus Mode,
To Force it to speak SPI, they mandates strictm unchangable state machine, 
send 74+ dummpy clocks, send CMD0 to reset and send CMD8 to check voltage
and loop ACMD41 untill the card is ready. That is Rigig Industry standard.
*/
void SD_PowerOn_Sequence(void)
{
  //Ensure CS is High
  GPIO_Set(GPIOA, 4);

  for(int i = 0; i < 10; i++)
  {
    SPI_TxRxByte(SPI1, 0xFF);
  }
}


/*
The SD card simlified specification mandates that every single command sent to an SD card over SPI must be 
exactly 48 bits (6 bytes).

The function below will constuct a standard 48bit instruction packet, shift it out over the SPI bus, and read the card's ack.
*/
uint8_t SD_SendCommand(uint8_t cmd, uint32_t arg, uint8_t crc)
{
  uint8_t response;

  //Send the 6-byte command packet
  //the card expects a start bit, a transmission bit(1 meaning host to card), followed by a 6 bit command number. 
  //binary 01 is 0x40 in hexa, threfore, to send cmd0, we bitwise or the command number 0 with 0x40
  SPI_TxRxByte(SPI1, cmd | 0x40); 
  
  //Bytes 2,3,4,5= the block address of the command is 32-bit long. As SPI only transmits 8 bits at a time
  //we need to slice this into 4 8bit chunks using bitwise right-shifts.
  //SD protocol is Big_Endian, meaning most significant byte gets send first
  SPI_TxRxByte(SPI1, (uint8_t)(arg >> 24)); //arg msb
  SPI_TxRxByte(SPI1, (uint8_t)(arg >> 16));
  SPI_TxRxByte(SPI1, (uint8_t)(arg >> 8));
  SPI_TxRxByte(SPI1, (uint8_t)arg); //arg lsb

  //CRC is a 7 bit cyclic Redundacncy check followed by mandatory end bit
  SPI_TxRxByte(SPI1, crc); //crc + end bit 

  //Th sd card requires processing time. SPI is a synchronous shift register:
  //to receive data, the master generate clock cycles.
  //we send dumy bytes (0xFF = 1111111) to keep the MOSI line idle(high) while generating clock pulses/
  //so the card can shift its response back to us over MISO.
  for(int i = 0; i < 10; i++)
  {
    response = SPI_TxRxByte(SPI1, 0xFF);//Clock out a dummy byte, read the incoming byte.
   
    //The standard SPI response form an SD card is an "R1" response.
    //THe specification dictates that the MSB of valid R1 response is always 0
    //0x80 is binary 10000000. The condition below validates that msb is 0, meaning the card replied.
    if((response & 0x80) == 0)
    {
      break;
    }
  }
  sdDebugLastCommand = cmd;
  sdDebugLastResponse = response; 
  switch (cmd)
  {
      case 0:
          sdDebugCMD0 = response;
          break;

      case 8:
          sdDebugCMD8 = response;
          break;

      case 55:
          sdDebugCMD55 = response;
          break;

      case 41:
          sdDebugACMD41 = response;
          sdDebugInitAttempts++;
          break;

      case 58:
          sdDebugCMD58 = response;
          break;
  }
  return response; 
}

//We cant just fire data to a newly powered SD card. The specs demands a precise boot sequence.
/*
Apply power and clock bus at least 74 timers with CS held high. => This stabilizes the card's internal voltage regulators.
Asset CS low and send CMD0 to software reset the card into SPI mode.
Send CMD8 to verify the card supports 3.3V
Send ACMDP41 in loop untill the card signals its internal bootup is complete
*/
uint8_t SD_Init(void)
{
  uint8_t response;
  // A failed SPI transaction requires a clean MCU restart for now.
  // Do not let a later initialization attempt hide that failure.
  if (spiDebug.Fault != SPI_FAULT_NONE)
  {
      return 0U;
  }
  SPI_Init(SPI1, DIV_256, 0, 0);
  //Power on seq
  GPIO_Set(GPIOA, 4);
  
  // Send 80 dummy clocks (10 bytes * 8 bits == 80 clock cycles) to wake the card
  for (int i = 0; i < 10; i++) 
  {
      SPI_TxRxByte(SPI1, 0xFF);
  }
   
  //CMD0 : Software Reset.
  GPIO_Clear(GPIOA, 4); // CS Low
  response = SD_SendCommand(0, 0x00000000, 0x95); // CRC 0x95 is mandatory for CMD0

  GPIO_Set(GPIOA, 4);   // CS High (transaction over)

  //send dummy clock cycles, because cs is high, sd card ignores the 0xFF data, but uses the physical clock pulses to finish 
  //its internal tear-down and release the MISO pin.
  SPI_TxRxByte(SPI1, 0xFF); // 8 extra clocks to allow card to release MISO

  // Expecting 0x01 (In Idle State)
  if(response != 0x01)  //if not 0x01, the card is dead/absent
  {
    return 0; // Fail
  }
  GPIO_Clear(GPIOA, 4); // CS Low (transaction starts)

  //the argument 0x000001AA. 01 indicates 2.7 to 3.6 V range. AA is an arbitrary echo pattern
  //CRC - 0x87 is the hardcoded math for this specific argument.
  response = SD_SendCommand(8, 0x000001AA, 0x87); // 3.3V range + Check pattern 0xAA
    
  if(response == 0x01) 
  {
    // CMD8 returns an R7 response (R1 + 4 bytes of data)
    uint32_t r7_data = 0; //Read and shift into the 32-bit integer
    r7_data |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 24;
    r7_data |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 16;
    r7_data |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 8;
    r7_data |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU);
    
    GPIO_Set(GPIOA, 4); // CS High (transaction ends)

    SPI_TxRxByte(SPI1, 0xFF); 
    
    // Verify the check pattern echoes back correctly
    if((r7_data & 0xFFF) != 0x1AA) //mask the bottom 12 bits and it must exactly match the 01x1AA pattern we sent.
    {
      return 0; // Voltage rejected or pattern mismatch
    }
  } 
  else
  {
    GPIO_Set(GPIOA, 4); // CS High 
    SPI_TxRxByte(SPI1, 0xFF);
    return 0; // CMD8 rejected (Older SD card version)
  }
  

  //Application Specific Intitialization
  //ACMD41: Initialize Card(Loop untill ready)
  uint16_t timeout = 10000;
  uint32_t startMs = SystemTime_GetMs();
  do
  {
    //ACMD means Application Command. The spec dictates that we must send cmd55
    //to tell the card that next command is ACMD before we send an ACMD.
    GPIO_Clear(GPIOA, 4); //transaction starts
    response = SD_SendCommand(55, 0x00000000U, 0x65U); 


    GPIO_Set(GPIOA, 4); //ends
    SPI_TxRxByte(SPI1, 0xFF);

    if (spiDebug.Fault != SPI_FAULT_NONE ||
    (response != 0x01U && response != 0x00U))
    {
        return 0U;
    }

    // Send ACMD41 with HCS (High Capacity Support) bit set
    GPIO_Clear(GPIOA, 4);//starts
    // Argument  0x400000.. sets the HCS bit.
    response = SD_SendCommand(41, 0x40000000, 0x77U);
    GPIO_Set(GPIOA, 4);//ends
    SPI_TxRxByte(SPI1, 0xFF);
    if (spiDebug.Fault != SPI_FAULT_NONE)
    {
        return 0U;
    }

    if (response == 0x00U)
    {
        break;
    }
    if (response != 0x01U)
    {
        return 0U;
    }
    timeout--;
  }
  while((uint32_t)(SystemTime_GetMs() - startMs) < 2000U && timeout >0); //The loop ends ends when the response drops to 0x00 => Ready
  if (response != 0x00U)
  {
      return 0U;
  }


  //CMD58 : Read OCR( confirms SDHC/SDXC block addderssing
   /*
     * CMD58 returns the OCR register.
     * Require both initialization complete and block addressing:
     * our read/write commands use sector numbers, not byte addresses.
    */
  uint32_t ocr = 0U;
  GPIO_Clear(GPIOA, 4);//start
  response = SD_SendCommand(58, 0x00000000, 0xFFU);
  if (response == 0x00) 
  {
    //Cast before shifting so calculation uses unsigned 32-bit arithmetic
    ocr |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 24;
    ocr |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 16;
    ocr |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU) << 8;
    ocr |= (uint32_t)SPI_TxRxByte(SPI1, 0xFFU);
    // If (ocr & 0x40000000) is true, it's a high-capacity card (SDHC/SDXC).
    // Standard capacity cards (SDSC) use byte addressing instead of block addressing.
    //like cmd8, this returns multi-byte response,(R3 => 1 status byte,4 data bytes)
    //if the top bit of ocr( ocr & 40000000) is 1, it uses block addressing which means each address
    //increments by 512 bytes. if it is 0, it uses byte addressing (address increments by 1)

  }
  GPIO_Set(GPIOA, 4);
  SPI_TxRxByte(SPI1, 0xFFU);
  
  /*
    * OCR bit 31: initialization complete.
    * OCR bit 30: high-capacity block addressing.
    * Reject unsupported cards instead of addressing them incorrectly.
    */
  // Initialization is not successful if any SPI exchange failed.
  if ((response != 0x00)||
      ((ocr & 0xC0000000UL) != 0xC0000000UL) || 
      (spiDebug.Fault != SPI_FAULT_NONE))
  {
      return 0U;
  }
  //now the initialization is complete, the card no longer requires a slow 400kHz clock therfore,
  //we call SPI init with div 4 to rampt the clock speed up
  // Crank up the SPI Speed for operational mode
  SPI_Init(SPI1, DIV_32, 0, 0);
  return 1; // Card is fully initialized and ready


}


/*
Modern SDHC and SDXC card organize their flash memory into fixed 512 byte sector that means 
we cant write 12 bytes or 1000 bytes. Therfore, the goal for moving data (pushing or pulling) must be exact 
512 byte chunk accoumpanied by specific start tokens and checksums.
The write protocol
Send CMD24 with the block address
wait for the card to say ready
Send a brief gap, then a specific 'start block token' to say payload begins now
blast 512 bytes over the bus
send a 2 byte crc 
read the data response token to see if the card accepted the payload
Poll the MISO line, the card miso low while it is physcially buring the data into the flash memory
wait untill it goes high (0xFF) before allowing any new comments
*/
uint8_t SD_WriteBlock(uint32_t block_addr, const uint8_t *buffer)
{
  uint8_t response;
  uint16_t timeout = 10000;
  // Reject invalid buffers and stop immediately after a bus fault.
  if ((buffer == 0) || (spiDebug.Fault != SPI_FAULT_NONE))
  {
      return 0U;
  }
  GPIO_Clear(GPIOA, 4); //trans starts

  //Send CMD24: Write Single Block. Argument is the sector index.(e.g., sector 100)
  response = SD_SendCommand(24, block_addr, 0xFF);

  if(response != 0x00)
  {
    GPIO_Set(GPIOA, 4);
    return 0; //Card rejected the command.
  }

  //The spec requires at least an 8-clock gap between the command responseand and the data token
  SPI_TxRxByte(SPI1, 0xFF); 

  //Send the mandatory start block token(0xFE)
  SPI_TxRxByte(SPI1, 0xFE);  //tells the sd that, data is coming

  //Blast the 512 byte payload.
  //TxByte is used as it ignores the incoming MISO data.
  for(int i = 0; i < 512; i++)
  {
    SPI_TxRxByte(SPI1, buffer[i]);
  }

  //2 Dummy bytes (this fulfills the 16 bit crc requirement)
  SPI_TxRxByte(SPI1, 0xFF);
  SPI_TxRxByte(SPI1, 0xFF);


  //Read the data response token
  //the spec states that response format is "xxx0101". The bottom 5 bits(masked by 0x1F)
  // will equal 0x05 if the data was successfully accepted
  response = SPI_TxRxByte(SPI1, 0xFF) & 0x1F;
  if(response != 0x05)
  {
    GPIO_Set(GPIOA, 4);
    return 0; //card rejected the data(e.g., write-proteced or CRC error)
  }


  //The busy wait loop
  //The card pulls the miso line low while actively writing to flash memory
  //we continuously clock the bus and wait unitll miso returns high (0xFF)
  while(SPI_TxRxByte(SPI1, 0xFF) == 0x00 && timeout>0)
  {
    timeout--;
  }

  GPIO_Set(GPIOA, 4);//end transaction
  SPI_TxRxByte(SPI1, 0xFF);//sends 8 final clocks to let the card releas the MISO line

  // Both the card's busy wait and the SPI transfers must succeed.
  // Otherwise disk_write must receive failure instead of RES_OK.
  return ((timeout > 0U) &&
          (spiDebug.Fault == SPI_FAULT_NONE)) ? 1U : 0U;
}

uint8_t SD_ReadBlock(uint32_t block_addr, uint8_t *buffer) 
{
  uint8_t response;
  uint16_t timeout = 10000;
  // Reject invalid buffers and st  op immediately after a bus fault.
  if ((buffer == 0) || (spiDebug.Fault != SPI_FAULT_NONE))
  {
      return 0U;
  }
  GPIO_Clear(GPIOA, 4); //claiming the bus

  //CMD17 => Read Single Block
  response = SD_SendCommand(17, block_addr, 0xFF);

  if(response != 0x00)
  {
    GPIO_Set(GPIOA, 4);
    return 0;//card rejected the command
  }

  //Reading from raw nand flash is slow, the sd card does not send the data immediately after acknowledging the command. Instead, it holds 
  //the miso line high while it works
  //when the data is ready to stream, the card transmits a strict "Start Block Token" which is exactly 0xFE
  //Wait for the Data Start Token(0xFE)
  do
  {
    response = SPI_TxRxByte(SPI1, 0xFF);
    timeout--;
  }
  while(response != 0xFE && timeout > 0);

  if(timeout == 0)
  {
    GPIO_Set(GPIOA, 4);
    return 0;
  }

  //Extraction phase
  //Read the 512-byte payload
  for(int i = 0; i < 512; i++)
  {
    buffer[i] = SPI_TxRxByte(SPI1,0xFF);
  }

  //read 2 dummy bytes for the crc
  SPI_TxRxByte(SPI1, 0xFF);
  SPI_TxRxByte(SPI1, 0xFF);
  
  GPIO_Set(GPIOA, 4);//terminate the transaction
  SPI_TxRxByte(SPI1, 0xFF);//8 final clocks to force the card to release miso

  return (spiDebug.Fault == SPI_FAULT_NONE) ? 1U : 0U;
}