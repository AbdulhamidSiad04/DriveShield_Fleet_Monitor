#include "esp32_at.h"
#include "gpio.h"
#include "timer.h"
#include "string.h"
volatile uint32_t esp3_status_after_test;
volatile uint32_t esp3_clock_source;
volatile uint32_t esp3_system_clock;


void ESP32_UART_Init(void)
{
  //Enable GPIOA and USART1 Clocks
  RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
  RCC->APBENR2 |= RCC_APBENR2_USART1EN;

  // PA9 = USART1_TX, AF1
  // PA10 = USART1_RX, AF1
  GPIO_InitAlternateF(GPIOA, 9, 1);
  GPIO_InitAlternateF(GPIOA, 10, 1);
  // USART1 Hardware Flow Control Pins
  GPIO_InitAlternateF(GPIOA, 11, 1);  // PA11 = CTS
  GPIO_InitAlternateF(GPIOA, 12, 1);  // PA12 = RTS

  // Disable before config
  USART1->CR1 &= ~USART_CR1_UE;

  // Use oversamping by 16 
  /*
  Reason 
   At 921600 baud, each bit lasts app = 1.085us
   STM32 receiver must indentify the correct bit values within these short invervals.
   Therefore with 16x oversampling, usart divides eacht bit period into 16 timing intervals
   And this helps tolerate small timing differences.
  */ 
  USART1->CR1 &= ~USART_CR1_OVER8;

  // Explicitly disable hardware flow control
  USART1->CR3 &= ~(USART_CR3_RTSE | USART_CR3_CTSE);

  UART_Init(USART1, 115200, 0);

 // Clear any USART receive errors left over from startup/noise
  USART1->ICR =
      USART_ICR_ORECF |
      USART_ICR_FECF  |
      USART_ICR_NECF  |
      USART_ICR_PECF;

    // Flush any old byte already sitting in RDR
    /*
    Reason
      RDR is Receive Data Register
      We dont want old data there
    */
  while (USART1->ISR & USART_ISR_RXNE_RXFNE)
  {
    (void)USART1->RDR;
  }

}

void ESP32_SetHighSpeedBaud(void)
{
  // Transmit the AT command using your string transmission function
  // Ask ESP32 to Switch to 921600
  // baud rate 921600 ,
  // data bits = 8,
  // stop bits = 1,
  // parity = 0 ,
  // flow control 0 disabled for now (testing purposes)
  // 
  UART_TxStr(USART1, "AT+UART_CUR=921600,8,1,0,0\r\n");

  // Wait for Transmission Complete so the command fully clears the line
  while (!(USART1->ISR & USART_ISR_TC));

  // 50ms delay
  // Just Some time to process the requested change 
  Timer_Delay_us(TIM3, 50000);

  USART1->CR1 &= ~USART_CR1_UE;
  
  //Keep the 16x oversampling 
  //And hardware flow disabled for now 
  USART1->CR1 &= ~USART_CR1_OVER8;
  USART1->CR3 &= ~(USART_CR3_RTSE | USART_CR3_CTSE);

  // Re-initialize the STM32 UART to the new high speed
  UART_Init(USART1, ESP32_HIGH_SPEED_BAUD, 0);
  
  //Clear USART receive errors
    USART1->ICR =
        USART_ICR_ORECF |
        USART_ICR_FECF  |
        USART_ICR_NECF  |
        USART_ICR_PECF;

  // Discard any bytes received during the baud transition
  while (USART1->ISR & USART_ISR_RXNE_RXFNE)
  {
      (void)USART1->RDR;
  }
  


}


/*
Reused the TESTAT() because it sends AT\r\n 
Receives the response through USART1
Searches for OK
Returns success or failure
*/
uint8_t ESP32_TestHighSpeed(uint8_t attempts)
{
  uint8_t successCount = 0;

  //Repeat the AP Communication test
  for(uint8_t i = 0; i < attempts; i++)
  { 
    if(ESP32_TestAT())
    {
      successCount++;
    }
  }
  return successCount;
}

int ESP32_WaitForOK(void) {
    char prev = 0;
    char curr = 0;
    
    // Continuously read characters until "OK" or "ERROR" is found
    while(1) {
        curr = (char)UART_RxByteB(USART1); 
        
        if (prev == 'O' && curr == 'K') {
            return 1; // Success
        }
        if (prev == 'R' && curr == 'R') { 
            // Catching the end of "ERROR"
            return 0; // Failure
        }
        prev = curr;
    }
}


int ESP32_EnableFlowControl(void)
{
  //Wait for USART1 transmission to complete
  while(!(USART1->ISR & USART_ISR_TC));

  //Disable USART1 before modifying CR3
  USART1->CR1 &= ~USART_CR1_UE;

  //Enable RTS only PA12
  USART1->CR3 |= USART_CR3_RTSE;

  //Keep CTS disabled for now
  USART1->CR3 &= ~USART_CR3_CTSE;
  //Reason 
  //if we enable CTSE while RTS pin is not asserting permission to transmit
  //stm32 may stop transmitting entirly(AI) which will result in lost communication
  USART1->CR1 |= USART_CR1_UE;
  
  // Clear old errors and unread data
  USART1->ICR = USART_ICR_ORECF |
                USART_ICR_FECF  |
                USART_ICR_NECF  |
                USART_ICR_PECF;

  while (USART1->ISR & USART_ISR_RXNE_RXFNE)
  {
      (void)USART1->RDR;
  }

  //Configure ESP32 for RTS + CTS at 921600
  UART_TxStr(USART1, "AT+UART_CUR=921600,8,1,0,3\r\n");

  while(!(USART1->ISR & USART_ISR_TC));

  //Look for OK with a 500 ms timeout
  uint8_t previous = 0;

  for(uint16_t window = 0; window < 10; window++)
  {
    TIM3->CNT = 0;

    while(TIM3->CNT < 50000)
    {
      uint32_t status = USART1->ISR;

      if(status & (USART_ISR_ORE |
                   USART_ISR_FE  | 
                   USART_ISR_NE  |
                   USART_ISR_PE))
      {
        USART1->ICR = USART_ICR_ORECF |
                      USART_ICR_FECF  |
                      USART_ICR_NECF  |
                      USART_ICR_PECF;
        previous = 0;
        continue;
      }
      if(status & USART_ISR_RXNE_RXFNE)
      {
        uint8_t received = (uint8_t)USART1->RDR;

        if(previous == 'O' && received == 'K')
        {
          //ESP32 has acknowledged the flow control command.
          
          //Some spae for final cr/lf byte
          Timer_Delay_us(TIM3, 1000);

          //Check PA11 (CTS input)
          //Low means ESP32 is allowing us to transmit.
          if(GPIOA->IDR & (1U << 11))
          {
            return 0; //ESP32 RTS is not asserting readiness
          }
          //3.3 V means ESP32 is asking STM32 to pause transmission

          //Ensure STM32 transmission is complete
          while(!(USART1->ISR & USART_ISR_TC));

          //Disable USART1 before modifying
          USART1->CR1 &= ~USART_CR1_UE;
          
          //Enable CTS
          USART1->CR3 |= USART_CR3_CTSE;

          //Re enable USAR1
          USART1->CR1 |= USART_CR1_UE;

          return 1;  
        }
        previous = received;
      }
    }
  }
  return 0;
}

int ESP32_TestAT(void)
{
    uint8_t received;
    uint8_t previous = 0;

    /*
     * Give ESP32 time to finish startup.
     * TIM3 should already be configured in main().
     */
    for (uint16_t i = 0; i < 40; i++)
    {
        Timer_Delay_us(TIM3, 50000);
    }

    /*
     * Clear old USART errors.
     */
    USART1->ICR =
        USART_ICR_ORECF |
        USART_ICR_FECF  |
        USART_ICR_NECF  |
        USART_ICR_PECF;

    /*
     * Flush any startup garbage.
     */
    while (USART1->ISR & USART_ISR_RXNE_RXFNE)
    {
        volatile uint8_t junk = (uint8_t)USART1->RDR;
        (void)junk;
    }

    /*
     * Send AT command.
     */
    UART_TxStr(USART1, "AT\r\n");

    /*
     * Wait until all bytes have physically transmitted.
     */
    while (!(USART1->ISR & USART_ISR_TC))
    {
    }

    /*
     * Wait up to 500 ms for response.
     */
    for (uint16_t window = 0; window < 10; window++)
    {
        TIM3->CNT = 0;

        while (TIM3->CNT < 50000)
        {
            /*
             * Clear USART errors.
             */
            if (USART1->ISR & USART_ISR_ORE)
            {
                USART1->ICR = USART_ICR_ORECF;
            }

            if (USART1->ISR & USART_ISR_FE)
            {
                USART1->ICR = USART_ICR_FECF;
            }

            if (USART1->ISR & USART_ISR_NE)
            {
                USART1->ICR = USART_ICR_NECF;
            }

            /*
             * Check for received byte.
             */
            if (UART_RxByte(USART1, &received))
            {
                /*
                 * Optional: show ESP32 response in TeraTerm.
                 */
                UART_TxByte(USART2, received);

                /*
                 * Detect the sequence "OK".
                 */
                if ((previous == 'O') && (received == 'K'))
                {
                    return 1;
                }

                previous = received;
            }
        }
    }

    /*
     * Timed out without finding "OK".
     */
    return 0;
}

 static void PrintHexByte(uint8_t value)
{
    const char hex[] = "0123456789ABCDEF";

    UART_TxByte(USART2, hex[(value >> 4) & 0x0F]);
    UART_TxByte(USART2, hex[value & 0x0F]);
    UART_TxByte(USART2, ' ');
}

void ESP32_AT_Test(void)
{
    uint8_t rx[64];
    uint8_t received;
    uint32_t count = 0;

    /*
     * Temporary startup delay:
     * 50 ms x 40 = 2000 ms
     */
    for (uint16_t i = 0; i < 40; i++)
    {
        Timer_Delay_us(TIM3, 50000);
    }

    /*
     * Clear old USART errors.
     */
    USART1->ICR =
        USART_ICR_ORECF |
        USART_ICR_FECF  |
        USART_ICR_NECF  |
        USART_ICR_PECF;

    /*
     * Flush anything received during ESP32 startup.
     */
    while (USART1->ISR & USART_ISR_RXNE_RXFNE)
    {
        volatile uint8_t junk = (uint8_t)USART1->RDR;
        (void)junk;
    }

    UART_TxStr(USART2, "\r\nSending AT to ESP32...\r\n");

    /*
     * Send exactly one AT command.
     */
    UART_TxStr(USART1, "AT\r\n");

    /*
     * Wait until final byte physically leaves USART1.
     */
    while (!(USART1->ISR & USART_ISR_TC))
    {
    }

    /*
     * Give ESP32 up to 500 ms to respond.
     * Ten windows x 50 ms.
     */
    for (uint16_t window = 0; window < 10; window++)
    {
        TIM3->CNT = 0;

        while (TIM3->CNT < 50000)
        {
            /*
             * Clear receive errors.
             */
            if (USART1->ISR & USART_ISR_ORE)
            {
                USART1->ICR = USART_ICR_ORECF;
            }

            if (USART1->ISR & USART_ISR_FE)
            {
                USART1->ICR = USART_ICR_FECF;
            }

            if (USART1->ISR & USART_ISR_NE)
            {
                USART1->ICR = USART_ICR_NECF;
            }

            /*
             * Capture incoming ESP32 bytes.
             */
            if (UART_RxByte(USART1, &received))
            {
                if (count < sizeof(rx))
                {
                    rx[count++] = received;
                }
            }
        }
    }

    /*
     * Print received bytes as hexadecimal.
     */
    UART_TxStr(USART2, "Received bytes (hex): ");

    for (uint32_t i = 0; i < count; i++)
    {
        const char hex[] = "0123456789ABCDEF";

        UART_TxByte(USART2, hex[(rx[i] >> 4) & 0x0F]);
        UART_TxByte(USART2, hex[rx[i] & 0x0F]);
        UART_TxByte(USART2, ' ');
    }

    /*
     * Print received bytes as ASCII.
     */
    UART_TxStr(USART2, "\r\nASCII response: ");

    for (uint32_t i = 0; i < count; i++)
    {
        UART_TxByte(USART2, rx[i]);
    }

    if (count == 0)
    {
        UART_TxStr(USART2,
                   "\r\n[NO BYTES RECEIVED]\r\n");
    }
    else
    {
        UART_TxStr(USART2,
                   "\r\n[CAPTURE COMPLETE]\r\n");
    }
}


int ESP32_SendCommand(const char *command, uint32_t timeout_ms)
{
  char line[64];
  uint8_t index = 0;

  // Clear previous USART receive errors
  USART1->ICR = USART_ICR_ORECF |
                USART_ICR_FECF  |
                USART_ICR_NECF  |
                USART_ICR_PECF;

  //Discard any leftover received bytes
  while(USART1->ISR & USART_ISR_RXNE_RXFNE)
  {
    (void)USART1->RDR;
  }

  //Send AT commamd, followed by CR+LF(as the esp32-at recognize these ch as end of an AT command.
  UART_TxStr(USART1, command);
  UART_TxStr(USART1, "\r\n");

  //wait untill transmission is complete
  while(!(USART1->ISR & USART_ISR_TC));

  //Timer-based response output
  //Reason :
  /*
  What if the esp32 disconnects and crashes. or the command is invalid 
  or the intialization takes longer than expected.
  Might happen that esp32 never sends a response.

  using while (!(USART1->ISR & USART_ISR_RXNE_RXFNE)) is just traping stm32
  Thats why a timer based response out put is necessary
  */
  while(timeout_ms > 0)
  {
    /*
    limiting each waiting period to max of 50ms because At 1MHz 
    the Tim3 (16 bit counter does not wrap before comlpleting its one measurement (0-65535)
    max it could go before wrapping 65.536ms
    */
    uint32_t window = (timeout_ms > 50) ? 50: timeout_ms;

    TIM3->CNT = 0;

    while(TIM3->CNT < window *1000U) //*1000 is just converion from ms to us
    {
      //Continuous polling of USART1 Interrupt and Status Register
      uint32_t status = USART1->ISR;

      //Check for USART RECEIVE ERRORS
      if (status & (USART_ISR_ORE | // Check Overrun Error.
                        USART_ISR_FE  | // Check Framing Error.
                        USART_ISR_NE  | // Check Noise Error.
                        USART_ISR_PE))  // Check Parity Error.
     {
        //Discard an received data present while an error
        if(status & USART_ISR_RXNE_RXFNE)
        {
          (void)USART1->RDR;
        }
        USART1->ICR = USART_ICR_ORECF | // Clear Overrun Error.
                              USART_ICR_FECF  | // Clear Framing Error.
                              USART_ICR_NECF  | // Clear Noise Error.
                              USART_ICR_PECF;   // Clear Parity Error.

                index = 0; // Discard the partially collected response line.

                continue;
      
     }
     //read the successfully received ch
     if(status & USART_ISR_RXNE_RXFNE)
     {
      char received = (char)USART1->RDR;
      
      //Ignore the carriage returns
      if(received == '\r')
      {
        continue;
      }
      if(received == '\n') //leed line ch marks the end of the current line
      {
        //terminate the collected chars
        line[index] = '\0';

        if(strcmp(line, "OK") == 0)
        {
          return 1;
        }
        if(strcmp(line, "ERROR") == 0)
        {
          return 0;
        }
        //If not those 2, it can be anything
        index = 0;
      }
      else if (index < sizeof(line)-1) //Ensuring there is space for that '\0'
      {
        line[index++] = received;
      } 

     }

    }
    //update the time window
    timeout_ms -=window;
    
  }
  return 0;//No error or oK received in the timewindow. failure

}



int ESP32_SendCommandDebug(const char *command, uint32_t timeout_ms)
{
    // Store the raw ESP32 response for later printing
    static char response[4096];
    char line[64];

    uint16_t count = 0;
    uint8_t index = 0;

    // -1 = waiting, 0 = ERROR, 1 = OK
    int result = -1;

    // Clear USART1 receive errors
    USART1->ICR = USART_ICR_ORECF |
                  USART_ICR_FECF  |
                  USART_ICR_NECF  |
                  USART_ICR_PECF;

    // Discard old unread bytes
    while (USART1->ISR & USART_ISR_RXNE_RXFNE)
    {
        (void)USART1->RDR;
    }

    // Send command and terminate with CR+LF
    UART_TxStr(USART1, command);
    UART_TxStr(USART1, "\r\n");

    // Wait for transmission complete
    while (!(USART1->ISR & USART_ISR_TC));

    // Receive until OK, ERROR, or timeout
    while (timeout_ms > 0 && result == -1)
    {
        uint32_t window = (timeout_ms > 50) ? 50 : timeout_ms;

        TIM3->CNT = 0;

        while (TIM3->CNT < window * 1000U && result == -1)
        {
            uint32_t status = USART1->ISR;

            // Discard errored characters
            if (status & (USART_ISR_ORE |
                          USART_ISR_FE  |
                          USART_ISR_NE  |
                          USART_ISR_PE))
            {
                if (status & USART_ISR_RXNE_RXFNE)
                    (void)USART1->RDR;

                USART1->ICR = USART_ICR_ORECF |
                              USART_ICR_FECF  |
                              USART_ICR_NECF  |
                              USART_ICR_PECF;
                index = 0;
                continue;
            }

            if (status & USART_ISR_RXNE_RXFNE)
            {
                char received = (char)USART1->RDR;

                // Save received data without printing yet
                if (count < sizeof(response) - 1)
                {
                    response[count++] = received;
                }

                // Build complete lines for OK/ERROR detection
                if (received == '\r')
                    continue;

                if (received == '\n')
                {
                    line[index] = '\0';

                    if (strcmp(line, "OK") == 0)
                        result = 1;
                    else if (strcmp(line, "ERROR") == 0)
                        result = 0;

                    index = 0;
                }
                else if (index < sizeof(line) - 1)
                {
                    line[index++] = received;
                }
            }
        }

        timeout_ms -= window;
    }

    // Convert stored characters into a C string
    response[count] = '\0';

    // Print only after the high-speed reception has ended
    UART_TxStr(USART2, "\r\n--- ESP32 Response ---\r\n");
    UART_TxStr(USART2, response);

    if (result == -1)
        UART_TxStr(USART2, "\r\n[RESPONSE TIMEOUT]\r\n");

    if (count == sizeof(response) - 1)
        UART_TxStr(USART2, "\r\n[CAPTURE BUFFER FULL]\r\n");

    return (result == 1);
}
