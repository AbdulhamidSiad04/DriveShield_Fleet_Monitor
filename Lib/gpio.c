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
#include "gpio.h"
#include "usart.h"
#include <stdio.h>
// *required* system/user includes go here

// local (service) declarations go here

// implementations from the header go here 
  //GPIOB -> ODR &= ~GPIO_ODR_OD0; // turning off pin 0 leaving others untouched

//Delays
// check for a received character in the blocking delay loop
int utiDelayRx(USART_TypeDef *pUSART,int ms) 
{ 
  unsigned char ch = 0;
  for(int i = 0; i < ms; ++i) // assumption is inner (j) loop is 1 ms
   {
    for(int j = 0; j < 350; ++j)
    {
      //_NOP(); //Atomic NOP from CMSIS
      __asm__ volatile ("nop"); //Inline assembly nop

      if(_USART_RxByte(pUSART, &ch))
      {
        printf("%c",ch);
        _USART_TxByte(pUSART, ch);
      }
    }
  }
  return 0;
}


int utiDelay(int ms) 
{ 
  for(int i = 0; i < ms; ++i) // assumption is inner (j) loop is 1 ms
    for(int j = 0; j < 3800; ++j)
      //_NOP(); //Atomic NOP from CMSIS
      __asm__ volatile ("nop"); //Inline assembly nop
  return 0;
}

void utiDelayUs(uint32_t us)
{
    for(uint32_t i = 0; i < us; i++)
        for(volatile uint32_t j = 0; j < 64; j++)
            __asm__ volatile ("nop");
}

/// @brief 
// Optional - turn on the port clock for the provided GPIO port
// Take no action if the provided port is not recognized
/// @param pPort 
void _GPIO_ClockEnable (GPIO_TypeDef * pPort)
{
// Optional - turn on the port clock for the provided GPIO port
// Take no action if the provided port is not recognized
//Enable power interface clock (RM 5.4.15)
RCC->APBENR1 |= RCC_APBENR1_PWREN;
//Peripherals clock enable (RM 5.4.13)
if(pPort == GPIOA) RCC->IOPENR |= RCC_IOPENR_GPIOAEN;          //GPIOA Clock on Port A
else if(pPort == GPIOB) RCC->IOPENR |= RCC_IOPENR_GPIOBEN;     //GPIOB Clock on Port B
else if(pPort == GPIOC) RCC->IOPENR |= RCC_IOPENR_GPIOCEN;     //GPIOC Clock on Port C
else if(pPort == GPIOD) RCC->IOPENR |= RCC_IOPENR_GPIODEN;     //GPIOC Clock on Port D
else if(pPort == GPIOF) RCC->IOPENR |= RCC_IOPENR_GPIOFEN;     //GPIOC Clock on Port F
}

/// @brief 
// Validate that the port pin is valid (0-15)
// Clear the appropriate MODER bits for the provided pin
// Write the provided GPIO_PinMode bits to the appropriate MODER bits for the provided pin
/// @param pPort 
/// @param PinNumber 
/// @param mode 
int _GPIO_SetPinMode (GPIO_TypeDef * pPort, int PinNumber, _GPIO_PinMode mode)
{
    if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return 0;
    }
     pPort->MODER &= ~(0b11 << (2 * PinNumber));                     //Clears provided pins 2bit fields,will line up with that pin using
                                                                     //mask 0b11 : 3decimal shifted left by 2*pinNumber given and invert it      
     pPort->MODER |= (mode << (2 * PinNumber));                      //Write The requested mode to into that 2bit field that's empty
     return 0;
                                                                      //and lined up ready to take values                              
                                                                      //To use it user provides port(GPIOB,GPIOA...),PinNumber(0,1,2..),mode(input,output..)
}
  
/// @brief 
// Validate that the port pin is valid (0-15)
// Use the ODR register of the provided port to toggle the pin state (XOR operation)
// Checking that the pin is configured as an output is NOT required
/// @param pPort 
/// @param PinNumber 
void _GPIO_PinToggle (GPIO_TypeDef * pPort, int PinNumber)
{
    if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return;
    }
    pPort->ODR ^=(0b1 << PinNumber);                                //Unlike MODER whick uses 2 bit per pin ODR uses 1 bit per pin
                                                                    //So will only shift it by PinNumber given To touch exactly one pin
                                                                    //Will only need 1 bit mask 1<< PinNumber. and this will flip or toggle.
}   

/// @brief 
// Validate that the port pin is valid (0-15)
// Use the BSRR register of the provided port to set the pin
// Checking that the pin is configured as an output is NOT required
/// @param pPort 
/// @param PinNumber 
void _GPIO_PinSet (GPIO_TypeDef * pPort, int PinNumber)
{
    if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return;
    }
        pPort->BSRR =(0b1 << PinNumber);                            //This will use BSRR register, take 1 bit per pin so 1<<PinNumber will work
                                                                    //Will Set Pins
}           

/// @brief 
// Validate that the port pin is valid (0-15)
// Use the BSRR register of the provided port to clear the pin
// Checking that the pin is configured as an output is NOT required
/// @param pPort 
/// @param PinNumber 
void _GPIO_PinClear (GPIO_TypeDef * pPort, int PinNumber)
{
                                                                        //BSRR Register: Bits 0-15 (BSx) will write 1 to set pin high
                                                                        //So when setting can use BSRR = (1<<PinNumber)
                                                                        //Bits 16-31 (BRx) will write 1 to Reset pin low
                                                                        //So when clearing can use BSRR = (1<<(PinNumber + 16)) +16 to go from 0 to 16 so we can write 1 to reset
                                                                        //If SET and RESET for same pin in one write SET Wins
                                                                        //dont use |, &, ~, ^ with BSRR because BSRR is write-only and acts like a command: writing a 1 sets/resets a pin, 
                                                                        //writing 0 does nothing. Theres nothing meaningful to readmodifywrite.
    if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return;
    }
    pPort->BSRR = (0b1 << (PinNumber + 16));                         //Will Clear Pins BSRR Register is the same onne used for set.                

}

/// @brief 
// Validate that the port pin is valid (0-15)
// Use the IDR register of the provided port to fetch the pin state
// Return a true value if the pin is set, return a false value if not
/// @param pPort 
/// @param PinNumber 
/// @return 
int _GPIO_GetPinIState (GPIO_TypeDef * pPort, int PinNumber){
    //IDR Register: from the refManual: Bits 31-16 Reserved must kept at reset value
    //Bits 15-0 :These bits are read only contain the input value of the corresponding I/O port
        if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return 0;
    }
    if((pPort->IDR & (0b1 <<PinNumber)) !=0) return 1;
    else return 0;
}

/// @brief 
// Validate that the port pin is valid (0-15)
// Use the ODR register of the provided port to fetch the buffered output state
// Return a true value if the buffered output state is set, return a false value if not
/// @param pPort 
/// @param PinNumber 
/// @return 

int _GPIO_GetPinOState (GPIO_TypeDef * pPort, int PinNumber){
       if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return 0;
    }
    if((pPort->ODR & (0b1 << PinNumber)) !=0) return 1;
    else return 0;
}


int _GPIO_SetPinOState (GPIO_TypeDef * pPort, int PinNumber, int state){
    if(!pPort || PinNumber < 0 ||PinNumber > 15) 
    {
        printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
        return 0;
    }
   
    if(state) pPort->BSRR = 1<< PinNumber;       // bit sets high cuz 0-15 does that
    else pPort-> BSRR = (1 << (PinNumber + 16)); // bit resets and becomes low cuz 16-31 does that
    return 0;
}


/// @brief Set alternate function (AFx MUX)
/// @param GPIO Port
/// @param GPIO pin
/// @param AF
int GPIO_InitAlternateF(GPIO_TypeDef * pPort, unsigned int PinNumber,unsigned int FunctionNumber)
{
//AFR feilds : 4 Bits per pin
//AFRL = AFR[0] : pin (0-7)
//AFR[1] : pint (8-15)
//Checks for pin number validness and keeps it in the range of 0-15
  if(PinNumber > 15)
  {
   printf("Out of Range Value");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
   return 0; 
  } 
  //Will then need to enforce the altrenative function number to be valid in the range of 0-7
  if(FunctionNumber > 15)
  {
    printf("Out of Range Function Number");                                //Just a save guard for pointer is null or pin is out side of  0-15 range
    return 0;
  }
  //Will then set the AFR Register for the desired alternate function
  //IF FunctionNumber > 7 then it will USE high Register
  if(PinNumber >= 8)
  {
  //First Will Clear my three bits : pin 8 is offset 0 hence the -8
  pPort -> AFR[1] &= ~(0xF << ((PinNumber - 8) * 4));
  //Will then write the desired function number
  pPort -> AFR[1] |= ((FunctionNumber & 0xF) << ((PinNumber - 8) * 4));
  }

  //Else if FunctionNumber <= 8
  //Then it USES Low Register
  else{
  //Also Clear the three bits again
  pPort->AFR[0] &= ~(0xF << (PinNumber * 4));
  //Will then set desired function number again for the low reg
  pPort->AFR[0] |= ((FunctionNumber & 0xF) << (PinNumber * 4));
  }

  //Lastly will turn on the pin wit the alternate function enabled: mode =alternatefunction
  return _GPIO_SetPinMode(pPort,PinNumber,_GPIO_PinMode_AlternateFunction);
}

/// @brief Sets a GPIO pin to open-drain output type
/// @param pPort  : the GPIO port ex GPIOA, GPIOB
/// @param PinNumber : the pin number 0-15
void GPIO_SetOpenDrain(GPIO_TypeDef* pPort, int PinNumber)
{
    if(!pPort || PinNumber < 0 || PinNumber > 15)
    {
        printf("Out of Range Value");
        return;
    }
    // OTYPER register: 0 = push-pull (default), 1 = open-drain
    // 1 bit per pin so just shift 1 by PinNumber same as ODR
    pPort->OTYPER |= (0b1 << PinNumber);
}

/// @brief Sets internal pull-up or pull-down resistor on a GPIO pin
/// @param pPort  : the GPIO port ex GPIOA, GPIOB
/// @param PinNumber : the pin number 0-15
/// @param pull : 0 = no pull, 1 = pull-up, 2 = pull-down
void GPIO_SetPull(GPIO_TypeDef* pPort, int PinNumber, int pull)
{
    if(!pPort || PinNumber < 0 || PinNumber > 15)
    {
        printf("Out of Range Value");
        return;
    }
    // PUPDR register: 2 bits per pin, same pattern as MODER
    // 00 = no pull, 01 = pull-up, 10 = pull-down
    pPort->PUPDR &= ~(0b11 << (2 * PinNumber));   // clear the 2 bits for this pin
    pPort->PUPDR |= (pull << (2 * PinNumber));    // write the new pull setting

}



/*************** GPIO REGISTER CHEATSHEET ****************
 * MODER : Read/Write
 *   OK to use:  =, |=, &= ~, ^= 
 *   Notes: 2 bits per pin :  mask with (3 << (2*pin))
 *
 * ODR   : Read/Write  (output latch)
 *   OK to use:  =, |=, &= ~, ^=
 *   Notes: 1 bit per pin : mask with (1 << pin)
 *
 * IDR   : Read-Only   Meaning It has to be input
 *   OK to use:  read/test only with (&) in expressions
 *   DO NOT use: =, |=, &=, ^=   (writes are not allowed)
 *
 * BSRR  : Write-Only  
 *   OK to use:  =   (write the mask you want to act)
 *   DO NOT use: |=, &=, ^=   (reads return 0; misleading)
 *   Set  pin high:  BSRR = (1 << pin);           // lower 16 bits (BSx)
 *   Reset pin low :  BSRR = (1 << (pin + 16));   // upper 16 bits (BRx)
 *************************************************************************/
