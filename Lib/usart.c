// LIBNAME Library Implementation (Template Version 1.0)
//
// AUTHOR : Abdulhamid Siad
//
//
// implementation specific details are included here
// assumptions, configurations, pin connections, etc..
//
// < other details (history) are maintained in the header >
//
///////////////////////////////////////////////////////////////////////

// always include your own header
#include "usart.h"
#include "gpio.h"
//#include "stm32g031xx.h"
#include <stdio.h>
#include <ctype.h>

#define BUFFERSIZE 256
#define ROWVALUE 28
#define COLVALUE 80




// *required* system/user includes go here

// local (service) declarations go here

//Turns on the GPIOA clock if any other gpio is needed just add it.
//Turns on USART2 clock
//It sets PA2 and PA3 to Alternative function not input or output
//Sets the baud rate for the terminal
//It Enables Tranmit and Recieve for the USART
//It Enables USART
//Ex can be Used as : _USART_Init_USART2(SystemCoreClock, 38400);

void _USART_Init_USART2 (long bus_rate, long baud_rate)
{
//Ensure that the port clock is turned on for GPIOA
_GPIO_ClockEnable(GPIOA);
//Ensure that the peripheral clock is enabled for USART2 (RCC_APBENR1 (RM::5.4.15))
RCC->APBENR1 |= RCC_APBENR1_USART2EN;
//Set pins PA2 and PA3
GPIO_InitAlternateF(GPIOA,2,1);
GPIO_InitAlternateF(GPIOA,3,1);
USART2 -> CR1 &= ~USART_CR1_UE;
//Set the BAUD rate for the UART, using 10x fixed point arithmetic conversion with the provided bus rate and desired BAUD rate in the calculation. (USART_BRR (RM::33.8.5))
USART2->BRR =((bus_rate * 10l) / baud_rate + 5l) / 10; 
//Turn on the transmitter and receiver for the USART (USART_CR1 (RM::33.8.1))
USART2 -> CR1 |= USART_CR1_TE | USART_CR1_RE; 
//CLEAR receiving flag, just in case: RXFRQ in the RQR
USART2 -> RQR = USART_RQR_RXFRQ;
//Turn on the USART (USART_CR1 (RM::33.8.1)) (must be done after configuration) 
USART2->CR1 |= USART_CR1_UE;
}

void _USART_Init_USART1 (long bus_rate, long baud_rate)
{
//Ensure that the port clock is turned on for GPIOA
_GPIO_ClockEnable(GPIOC);
//Ensure that the peripheral clock is enabled for USART2 (RCC_APBENR1 (RM::5.4.15))
RCC->APBENR2 |= RCC_APBENR2_USART1EN;
//Set pins PC4 and PC5
//_GPIO_SetPinAlternateFunction(GPIOA,9,1); //TX
//_GPIO_SetPinAlternateFunction(GPIOA,10,1);//RX
 GPIO_InitAlternateF(GPIOC, 4, 1); // TX
 GPIO_InitAlternateF(GPIOC, 5, 1); // RX
USART1 -> CR1 &= ~USART_CR1_UE;
//Set the BAUD rate for the UART, using 10x fixed point arithmetic conversion with the provided bus rate and desired BAUD rate in the calculation. (USART_BRR (RM::33.8.5))
USART1->BRR =((bus_rate * 10l) / baud_rate + 5l) / 10; 
//Turn on the transmitter and receiver for the USART (USART_CR1 (RM::33.8.1))
USART1 -> CR1 |= USART_CR1_TE | USART_CR1_RE; 
//CLEAR receiving flag, just in case: RXFRQ in the RQR
USART1 -> RQR = USART_RQR_RXFRQ;
//Turn on the USART (USART_CR1 (RM::33.8.1)) (must be done after configuration) 
USART1->CR1 |= USART_CR1_UE;
}

//It Blocks until the Transmit buffer is empty
//It sends ONE byte : sends a single  character

void _USART_TxByte (USART_TypeDef * pUSART, unsigned char data)
{
//Wait for the TXFNF flag of USART_ISR to set (USART_ISR (RM::33.8.9)). Note: the TXFNF register name is odd in the derivative file!
 while(!(pUSART -> ISR & USART_ISR_TXE_TXFNF));
//Write the data to USART_TDR (USART_TDR (RM::33.8.13))
pUSART -> TDR = data;
}

//Sends strings not just one single character
//sends a null terminated c string ex: "Hellow\r\n"
//uses _USART_TxByte in a loop
//Used when outputing normal text
//Ex: _USART_TxString(USART2, "CMPE1250 Lab01 - GPIO + UART\r\n");

void _USART_TxString (USART_TypeDef * pUSART, char * pStr)
{
//smoke testing the null check
//When a NUL character is found (could be first) return
if(!pUSART || !pStr) return; //got zero for both and they point to invalid pointer
  
  //Iterate over non-NUL characters at pStr, using TxByte
  //Standard string walk till we get to zero
  while(*pStr)
  {
    _USART_TxByte(pUSART,*pStr);
    // walk throught the string
    pStr++;
  }

}

//Tries to get One single character if there is one
//It's a non blocking Read : if character is available it puts into *pData and returns 1
//If character not availble it leaves *pData alone and returns 0
//Ex : so when using: if (_USART_RxByte(USART2, &c)) we just check for c == '1' if so then the char is available then do what's needed
//else just keep doing other work.

int _USART_RxByte (USART_TypeDef * pUSART, unsigned char * pData)
{
//If the RXFNE flag is set in USART_ISR, 
//Return a value indicating that the data target is valid. Note: the RXFNE register name is odd in the derivative file!
if((pUSART->ISR & USART_ISR_RXNE_RXFNE))
{
  //read USART_RDR and place the result at the target of the provided data pointer (pData). 
  *pData = pUSART->RDR;
  return 1;
}

//Otherwise, if the RXFNE flag is clear in USART_ISR, return a value indicating that the data target is not valid.
//return a value indicating that the data target is not valid
  return 0;
}

//Basically a blocking  single character reciever
//Waits until single chacter recieved will then just return that char
//Ex:unsigned char c = _USART_RxByteB(USART2);
// we *know* we have a valid char now if (c == '1') : just do whats needed

unsigned char _USART_RxByteB (USART_TypeDef * pUSART)
{
  while(!(pUSART -> ISR & USART_ISR_RXNE_RXFNE));
  return pUSART -> RDR;
}

//Updates Specific cell without having to redraw everything
//It will place text at a known location provided row and col locations
//Ex:_USART_TxStringXY(USART2, 5, 3, "Switches:"); screen is : 80,28
//Can also be used with :_USART_TxByte when doing single byte outputing

void _USART_GotoXY (USART_TypeDef * pUSART, int iCol, int iRow)
{
//look up vt100 commands and controls
//x1b  == ESC 
//You may do limited error checking on iCol/iRow
if(iCol < 0 || iCol > COLVALUE || iRow < 0 || iRow >ROWVALUE) 
{
  printf("Error : Out of Range entered");
}
char Buffer [BUFFERSIZE] = {0};
//Format an escape sequence based on \x1b[R;CH using sprintf
//whatever put after buffer has to be big enough of the buffer size
sprintf(Buffer,"\x1b[%d;%dH",iRow,iCol);
//Send the formatted string to the USART with Tx_String
_USART_TxString(pUSART,Buffer);
}

//when needing to output a whole string at a ceritain place given row and col locations
//calls GotoXY and Txstring and combined both
//Ex:_USART_TxStringXY(USART2, 5, 3, "Switches:");
void _USART_TxStringXY (USART_TypeDef * pUSART, int iCol, int iRow, char * pStr)
{
  //Use the GotoXY and TxString functions to build this function.
  _USART_GotoXY(pUSART,iCol,iRow);
  _USART_TxString(pUSART,pStr);
}

//Clears anything on the terminal useually gets called at the start of the program initlazation section
void _USART_ClearScreen (USART_TypeDef * pUSART)
{
//Use the \x1b[2J and \x1b[H escape sequences to clear the screen and go home.
  _USART_TxString(pUSART,"\x1b[2J");
  _USART_TxString(pUSART,"\x1b[H");
}


//It waits for characters using _USART_RxByteB
//It handles backspace and moves pointer back and echoes backspace
//it will stop on Enter
//It also null terminates the buffer
//Will then return the number of valid characters recieved
//Enforses diffrent types of inputs: DIGIT,HEX,ANY
//EX:Usally used when want full line of text or a number from the user
//Ex:char buffer1 [5] = {0}; _USART_TxString(USART2,"Enter Decimal One (0 - 9999):  "); _USART_RxString(USART2,buffer1,5,_USART_RX_ENFORCE_DIGIT);        //len holds the length of the user input 

int _USART_RxString (USART_TypeDef * pUSART, unsigned char * pTargetBuffer, unsigned short iBufferLength, _USART_RX_ENFORCE EnforceType)
{
  unsigned char *p = 0;
  char c = 0;
//If the target buffer is NULL or the buffer length is < 1, return 0
if(!pUSART || !pTargetBuffer || iBufferLength < 1) return 0;
//Will start by having the pointer point to the start of the buffer
p = pTargetBuffer;
//While the target index (starts at 0) is less than the buffer length - 1:
while(p-pTargetBuffer < iBufferLength-1)                  // p-bTgaerBuffer = is distance from the begginning
{
  //Block waiting for a character from the terminal
  c = _USART_RxByteB(pUSART);
    //If the character is ‘backspace’ (consult ASCII table), backup the target index 
    if(c == 8) 
    {
      p--;
      // Will then set p to target because p cannot be before the buffer
      if(p < pTargetBuffer) p = pTargetBuffer;
      //(if possible, and echo the backspace character to the terminal
      else _USART_TxByte(pUSART,c);
    }

    //If the character is ‘enter’, set the current buffer target to NUL and return the target position
    else if(c == 13)
    {
      *p =0;
      _USART_TxByte(pUSART,c);
      return p-pTargetBuffer;
    }
    //Depending on the enforcement type, if the character is valid, set the current buffer target to the received character, 
    //echo it, and advance the target position.
    switch(EnforceType)
    {
      
      case _USART_RX_ENFORCE_DIGIT: // will allow only 0-9
      if(isdigit(c))
      {
        //Then sets current buffer target to thew recieved char
        //echo it and advances the target pos
        *p = c;
        _USART_TxByte(pUSART,c);
        p++;
      }
      break;

      case _USART_RX_ENFORCE_HEX : // will only allow 0-9: A-F and a-f
      // /It checks whether the character passed as an argument falls within the range of '0' through '9'.
      if(isxdigit(c))
      {
        //Then sets current buffer target to thew recieved char
        //echo it and advances the target pos
        *p = c;
        _USART_TxByte(pUSART,c);
        p++;
      }
      break;
      case _USART_RX_ENFORCE_ANY:
      //The isprint() function in C used to determine if a given character is a printable character.
      if(isprint(c))
      {
        //Then sets current buffer target to thew recieved char
        //echo it and advances the target pos
        *p = c;
        _USART_TxByte(pUSART,c);
        p++;
      }
      break;
    }
}

//If the target position equals the buffer length - 1, set the target buffer at the target position to NUL
  // (or just blindly set the last buffer position to NUL).
//Return the target position
  *p = 0;
  return p - pTargetBuffer;
}

/*
Text use case:
uint8_t msg[] = "Hello\r\n";
UART_TxBuffer(USART2, msg, sizeof(msg) - 1);

raw byte use case:
uint8_t raw[] = {0x01, 0x02, 0xA5, 0xFF};
UART_TxBuffer(USART2, raw, 4);

*/

//uint8_t UART_TxBuffer(USART_TypeDef* USARTx, uint8_t* buffer, uint16_t len)
//{
//    if (len > 0)
//    {
//        for (uint16_t i = 0; i < len; i++)
//        {
//            while (!(USARTx->ISR & USART_ISR_TXE));
//            USARTx->TDR = buffer[i];
//        }

//        while (!(USARTx->ISR & USART_ISR_TC));
//        return 0;
//    }

//    if (USARTx->ISR & USART_ISR_RXNE)
//    {
//        *buffer = (uint8_t)(USARTx->RDR & 0xFF);
//        return 1;
//    }

//    return 0;
//}