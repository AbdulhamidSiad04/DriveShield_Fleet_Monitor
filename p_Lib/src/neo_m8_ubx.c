#include "neo_m8_ubx.h"
#include <string.h>
#include "gpio.h"
#include "stm32g0b1xx.h"
//100 byte frame = 2 sync bytes, 1 class, 1 ID, 2 length, 92 payload, and 2 checksum bytes 
uint8_t rx_buffer[UBX_PVT_FRAME_LEN];

//Instantiating the PVT structure to store decode binary fixed offsets.
UBX_NAV_PVT_t NEO_M8_PVT = {0};

//dma tracking variable
static volatile uint16_t rx_len = 0;
static volatile uint8_t process_flag = 0;
static USART_TypeDef* gps_uart;

static void Process_UBX_Packet(uint8_t* buffer, uint16_t len);

void NEO_M8_Init(USART_TypeDef* uart)
{
  gps_uart = uart;

  //Configure the UART baud rate.(roughly 8.68ms framerate)
  UART_Init(uart, 115200, 0);

  //Diable uart
  uart->CR1 &= ~USART_CR1_UE;

  //Clear RTO configs
  uart->RTOR &= ~USART_RTOR_RTO_Msk;

  //RTO timeout value
  uart->RTOR |= 100;

  //Enable RTO
  uart->CR2 |= USART_CR2_RTOEN;

  //Enable RTO interuppt
  uart->CR1 |= USART_CR1_RTOIE;

  //Enable DMA Rx Request 
  uart->CR3 |= USART_CR3_DMAR;

  //Re Enable the USART interface
  uart->CR1 |= USART_CR1_UE;

  //Enable the clock for the DMA1 
  RCC->AHBENR |= RCC_AHBENR_DMA1EN;

  //Route the UART RX request to DMA channel through DMAMUX
  if(uart == USART1)
  {
    DMAMUX1_Channel1->CCR = 50;
  }
  else if(uart == USART2)
  {
    DMAMUX1_Channel1->CCR = 52;
  }
  
  //Disable DMA channel
  DMA1_Channel2->CCR &= ~DMA_CCR_EN;

  //Set DMA peripheral address to the USART Receive Data Register.
  DMA1_Channel2->CPAR = (uint32_t)&uart->RDR;

  //Set DMA memory address to the linear buffer.
  DMA1_Channel2->CMAR = (uint32_t)rx_buffer;

  //Configure The DMA transfer len to exact 100-byte frame length
  DMA1_Channel2->CNDTR = UBX_PVT_FRAME_LEN;

  //Disable circular mode as binary packet boundaries are better handled in linear mode with hardware timeouts.
  DMA1_Channel2->CCR &= ~DMA_CCR_CIRC;

  //Enables memory increment so each received byte shifts down the array, creating fixed byte offsets.
  DMA1_Channel2->CCR |= DMA_CCR_MINC;

  //Clear legacy global DMA interrupt flag before intiating transfers.
  DMA1->IFCR = DMA_IFCR_CGIF2;

  //Engage the DMA channel to begin capturing the binary stream
  DMA1_Channel2->CCR |= DMA_CCR_EN;

  //Enable NVIC interrupt Vector
  if(uart == USART1) 
  {
    NVIC_EnableIRQ(USART1_IRQn);
  }
  else if(uart == USART2) 
  {
    NVIC_EnableIRQ(USART2_LPUART2_IRQn);
  }
}

void NEO_M8_Timeout_IRQHandler(void)
{
  //Receiver Timeout Flag triggered the interrupt
  if(gps_uart->ISR & USART_ISR_RTOF)
  {
    //Clear the flag
    gps_uart->ICR |= USART_ICR_RTOCF;

    //calculate bytes transfered
    rx_len = UBX_PVT_FRAME_LEN - DMA1_Channel2->CNDTR;

    //flag for main loop, (completed binary navigation epoch captureed.
    process_flag = 1;

    //Disable DMA Channel to reset for next packet.
    DMA1_Channel2->CCR &= ~DMA_CCR_EN;

    //Reload the transfer counter with 100-byte frame length.
    DMA1_Channel2->CNDTR = UBX_PVT_FRAME_LEN;

    //Re enable the DMA channel
    DMA1_Channel2->CCR |= DMA_CCR_EN;
  }


}

uint8_t NEO_M8_Process(void)
{
  //if dma timeout interrupt has not flagged a new packet, exit.
  if(!process_flag) return 0;

  process_flag = 0;

  //Len check
  if(rx_len == UBX_PVT_FRAME_LEN)
  {
  //put it in the parser.
    Process_UBX_Packet(rx_buffer, rx_len);
    return 1;
  }
  return 0;
}

static void Process_UBX_Packet(uint8_t* buffer, uint16_t len)
{
  //Validate the two sync bytes defining the start of a UBX Frame Structure
  if(buffer[0] != 0xB5 || buffer[1] != 0x62) return;

  //Validate UBX Class ID
  if(buffer[2] != 0x01) return;

  //Validate the UBX Message ID
  if(buffer[3] != 0x07) return;

  //Validate the Length
  uint16_t payload_len = buffer[4] | (buffer[5] << 8);
  if (payload_len != 92) return;

  uint8_t CK_A = 0;
  uint8_t CK_B = 0;

  for(int i = 2; i < len-2; i++)
  {
    //8 bit fletcher algorith
    CK_A = CK_A + buffer[i];
    CK_B = CK_B + CK_A;

  }

  //Validate calculated checksum
  if(CK_A != buffer[len -2] || CK_B != buffer[len-1]) return ;

  memcpy(&NEO_M8_PVT, &buffer[6], sizeof(UBX_NAV_PVT_t));

}
