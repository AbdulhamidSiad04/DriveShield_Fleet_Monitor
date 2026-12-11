#include "esp32_at.h"
#include "gpio.h"
#include "timer.h"
#include "system_time.h"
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

/* Reconfigure only the MCU side. Preserve the interrupt-driven RX setup.
 * Assert RTS on both profiles so an already-flow-controlled ESP can answer. */
#if DS_ESP_RESET_PC12
/* Select open drain and preload LOW before enabling the output driver. */
void ESP32_ResetAssert(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOCEN;
    (void)RCC->IOPENR;
    GPIOC->OTYPER |= 1U << 12;
    GPIOC->BRR = 1U << 12;
    GPIOC->MODER = (GPIOC->MODER & ~(3U << 24)) | (1U << 24);
}

void ESP32_ResetRelease(void) { GPIOC->BSRR = 1U << 12; }
#endif

uint8_t ESP32_TxComplete(void) { return (USART1->ISR & USART_ISR_TC) != 0U; }

static void SetUartProfile(uint32_t baud, uint8_t useCts)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    USART1->CR1 &= ~USART_CR1_UE;
    USART1->CR3 |= USART_CR3_RTSE;
    if (useCts) USART1->CR3 |= USART_CR3_CTSE;
    else USART1->CR3 &= ~USART_CR3_CTSE;
    USART1->BRR = SystemCoreClock / baud;
    USART1->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;
    USART1->RQR = USART_RQR_RXFRQ;
    USART1->CR1 |= USART_CR1_UE;
    __set_PRIMASK(mask);
}

void ESP32_SetProbeProfile(uint8_t fast)
{
    SetUartProfile(fast ? ESP32_HIGH_SPEED_BAUD : ESP32_DEFAULT_BAUD, fast);
}

/* Poll TX and RX together during startup so echo at 921600 cannot fill RDR.
 * One deadline covers blocked CTS, transmission, and the complete reply line. */
static uint8_t BootCommand(const char *command)
{
    const uint32_t started = SystemTime_GetMs();
    char line[3];
    unsigned used = 0U;
    uint8_t byte;
    USART1->RQR = USART_RQR_RXFRQ;
    USART1->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;

    while ((uint32_t)(SystemTime_GetMs() - started) < 500U) {
        if (*command && UART_TryTxByte(USART1, (uint8_t)*command))
            ++command;

        if (USART1->ISR & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE))
            return 0U;
        if (!UART_RxByte(USART1, &byte))
            continue;

        if (byte == '\n') {
            if (!*command && ESP32_TxComplete() && used == 3U &&
                memcmp(line, "OK\r", 3U) == 0)
                return 1U;
            used = 0U;
        } else if (used < sizeof(line)) {
            line[used++] = (char)byte;
        } else {
            used = sizeof(line) + 1U; /* Ignore the rest of a longer line. */
        }
    }
    return 0U;
}

void ESP32_WaitForLink(void)
{
    UART_TxStr(USART2, "[ESP32] Waiting for the USART1 startup handshake\r\n");
    for (unsigned i = 0; i < 40U; ++i)
        Timer_Delay_us(TIM3, 50000U);

    for (;;) {
        SetUartProfile(ESP32_DEFAULT_BAUD, 0U);
        if (BootCommand("\r\nAT\r\n")) {
            /* The baud-change reply can arrive at either speed. The next AT
             * exchange is the proof that the transition actually succeeded. */
            (void)BootCommand("AT+UART_CUR=921600,8,1,0,0\r\n");
            Timer_Delay_us(TIM3, 50000U);
        }

        /* Also covers a warm ESP32 already at 921600. Keep MCU RTS active
         * and postpone gating MCU TX on CTS until the ESP enables its RTS. */
        SetUartProfile(ESP32_HIGH_SPEED_BAUD, 0U);
        if (!BootCommand("\r\nAT\r\n")) {
            UART_TxStr(USART2, "[ESP32] No verified 921600 link; retrying\r\n");
        } else if (!BootCommand("AT+UART_CUR=921600,8,1,0,3\r\n")) {
            UART_TxStr(USART2, "[ESP32] RTS/CTS setup not acknowledged; retrying\r\n");
        } else {
            ESP32_SetProbeProfile(1U);
            if (BootCommand("AT\r\n")) {
                UART_TxStr(USART2, "[ESP32] USART1 link verified: 921600, RTS/CTS\r\n");
                return;
            }
            UART_TxStr(USART2, "[ESP32] Final AT with RTS/CTS failed; retrying\r\n");
        }
        for (unsigned i = 0; i < 20U; ++i)
            Timer_Delay_us(TIM3, 50000U);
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
  return ESP32_SendCommandDataDebug(command, NULL, 0U, timeout_ms);
}
/*
 * Fixed-size receive buffer.
 *
 * One slot is deliberately left unused so:
 *   read index == write index
 * always means "empty".
 *
 * Therefore, 512 slots hold up to 511 unread bytes.
 */
#define ESP32_RX_CAPACITY 512U

/*
 * Limit the amount of work done during one interrupt entry.
 *
 * If more input remains, the peripheral can request another interrupt.
 */
#define ESP32_RX_IRQ_BUDGET 16U


/*
 * The interrupt writes this buffer; the main loop reads it.
 *
 * Volatile ensures these shared accesses are performed as written.
 * The main-loop removal function also uses a short critical section.
 */
static volatile uint8_t espRxBuffer[ESP32_RX_CAPACITY];

/* Slot where the interrupt will place the next byte. */
static volatile uint32_t espRxWrite = 0U;

/* Slot containing the oldest unread byte. */
static volatile uint32_t espRxRead = 0U;

/* Debugger-visible reception counters. */
volatile ESP32_RxStats_t ESP32_RxStats;


void ESP32_RxStart(void)
{
    /* Prevent this UART interrupt from running during initialization. */
    NVIC_DisableIRQ(USART1_IRQn);

    /*
     * Disable receive/error interrupt sources while resetting state.
     * This function is for startup, not repeated use during commands.
     */
    USART1->CR1 &= ~(USART_CR1_RXNEIE_RXFNEIE |
                     USART_CR1_PEIE);

    USART1->CR3 &= ~USART_CR3_EIE;

    /* Mark the RAM buffer empty without clearing every byte. */
    espRxWrite = 0U;
    espRxRead = 0U;

    /* Reset statistics for this initialization. */
    ESP32_RxStats.BytesReceived = 0U;
    ESP32_RxStats.BytesQueued = 0U;
    ESP32_RxStats.BufferDrops = 0U;
    ESP32_RxStats.ErrorEvents = 0U;
    ESP32_RxStats.LastErrors = 0U;

    /* Clear error flags left over from startup. */
    USART1->ICR = USART_ICR_ORECF |
                  USART_ICR_FECF  |
                  USART_ICR_NECF  |
                  USART_ICR_PECF;

    /* Remove an old pending interrupt request in the interrupt controller. */
    NVIC_ClearPendingIRQ(USART1_IRQn);

    /*
     * Give USART1 interrupt priority 2.
     * Smaller numerical values represent higher interrupt priorities.
     */
    NVIC_SetPriority(USART1_IRQn, 2U);

    /* Enable framing, noise, and overrun error interrupt handling. */
    USART1->CR3 |= USART_CR3_EIE;

    /* Request interrupts for incoming bytes and parity errors. */
    USART1->CR1 |= USART_CR1_RXNEIE_RXFNEIE |
                  USART_CR1_PEIE;

    /* Allow the interrupt controller to dispatch USART1 interrupts. */
    NVIC_EnableIRQ(USART1_IRQn);
}


/*
 * USART1 interrupt handler.
 *
 * There must be only ONE definition of USART1_IRQHandler in the project.
 * If another source file already defines it, merge this implementation
 * there instead of creating a second definition.
 *
 * No printing, delays, string parsing, or SD operations belong here.
 */
void USART1_IRQHandler(void)
{
    /* Process a bounded number of hardware observations per interrupt. */
    for (uint32_t handled = 0U;
         handled < ESP32_RX_IRQ_BUDGET;
         handled++)
    {
        /* Read the UART status once for this iteration. */
        uint32_t status = USART1->ISR;

        /* Extract only the receive-error flags. */
        uint32_t errors =
            status & (USART_ISR_ORE |
                      USART_ISR_FE  |
                      USART_ISR_NE  |
                      USART_ISR_PE);

        if (errors != 0U)
        {
            /* Record the error for debugging and future parser recovery. */
            ESP32_RxStats.ErrorEvents++;
            ESP32_RxStats.LastErrors = errors;

            /*
             * Discard the current byte when an error is present.
             * We cannot treat the received stream as intact after an error.
             */
            if ((status & USART_ISR_RXNE_RXFNE) != 0U)
            {
                (void)USART1->RDR;
            }

            /* Clear the observed error flags. */
            USART1->ICR =
                ((errors & USART_ISR_ORE) ? USART_ICR_ORECF : 0U) |
                ((errors & USART_ISR_FE)  ? USART_ICR_FECF  : 0U) |
                ((errors & USART_ISR_NE)  ? USART_ICR_NECF  : 0U) |
                ((errors & USART_ISR_PE)  ? USART_ICR_PECF  : 0U);

            /* Recheck hardware status on the next bounded iteration. */
            continue;
        }

        /* Leave immediately when no received byte is available. */
        if ((status & USART_ISR_RXNE_RXFNE) == 0U)
        {
            break;
        }

        /* Reading RDR removes one byte from the UART receive storage. */
        uint8_t received = (uint8_t)USART1->RDR;

        /* Count error-free bytes, including any later dropped by our buffer. */
        ESP32_RxStats.BytesReceived++;

        /* Calculate the position following our current write slot. */
        uint32_t nextWrite =
            (espRxWrite + 1U) % ESP32_RX_CAPACITY;

        /*
         * If advancing would reach the reader, the buffer is full.
         * Preserve already-queued bytes and discard this new byte.
         */
        if (nextWrite == espRxRead)
        {
            ESP32_RxStats.BufferDrops++;
        }
        else
        {
            /* Store the byte before publishing the new write position. */
            espRxBuffer[espRxWrite] = received;

            /* Make the newly stored byte visible to the main-loop reader. */
            espRxWrite = nextWrite;

            /* Count bytes successfully retained. */
            ESP32_RxStats.BytesQueued++;
        }
    }
}


uint8_t ESP32_RxPop(uint8_t *out)
{
    /* A missing destination cannot receive a byte. */
    if (out == 0)
    {
        return 0U;
    }

    /* Preserve the application's current interrupt masking state. */
    uint32_t savedPrimask = __get_PRIMASK();

    /*
     * Protect this very short shared-buffer operation.
     * There are no waits or peripheral transfers in this section.
     */
    __disable_irq();

    /* Matching indices mean no unread byte is available. */
    if (espRxRead == espRxWrite)
    {
        /* Restore interrupt state before returning. */
        __set_PRIMASK(savedPrimask);
        return 0U;
    }

    /* Copy the oldest unread byte into the caller's destination. */
    *out = espRxBuffer[espRxRead];

    /* Advance the read position, wrapping at the end of the array. */
    espRxRead = (espRxRead + 1U) % ESP32_RX_CAPACITY;

    /* Restore the previous interrupt state. */
    __set_PRIMASK(savedPrimask);

    /* Report that one byte was returned. */
    return 1U;
}

//Replica of ESP32_SendCommandDebug
int ESP32_SendCommandDataDebug(const char *command,
                               const uint8_t *payload,
                               uint32_t payloadLength,
                               uint32_t timeout_ms)
{
    // Store the raw ESP32 response for later printing
    static char response[4096];
    char line[64];

    uint16_t count = 0;
    uint8_t index = 0;

    // -1 = waiting, 0 = ERROR, 1 = OK
    int result = -1;
    uint8_t payloadSent = 0;

    // Reject invalid payload arguments before sending anything
    if ((payload == NULL && payloadLength != 0U) ||
        (payload != NULL && payloadLength == 0U))
    {
        return 0;
    }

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
                // ESP32 is ready to receive the exact payload length
                if (received == '>' && payload != NULL && !payloadSent)
                {
                    if (count < sizeof(response) - 1U)
                    {
                        response[count++] = '>';
                    }
                    for (uint32_t i = 0; i < payloadLength; i++)
                    {
                        UART_TxByte(USART1, payload[i]);
                    }

                    while (!(USART1->ISR & USART_ISR_TC));

                    payloadSent = 1;
                    index = 0;

                    // Start a fresh receive window after transmitting the payload
                    TIM3->CNT = 0;

                    continue;
                }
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
                    {
                       // Ordinary command: OK means complete.
                        // Payload command: accept OK only after sending the data.
                        if (payload == NULL || payloadSent)
                        {
                            result = 1;
                        }
                    }
                    else if (strcmp(line, "ERROR") == 0)
                    {
                        result = 0;
                    }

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

    return (result == 1) &&
       (payload == NULL || payloadSent);
}