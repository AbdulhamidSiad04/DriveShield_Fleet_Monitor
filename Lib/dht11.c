//******************
// DHT11 Library
// Author : Abdulhamid Siad
// Date : 14-06-26
// FILE: dht11.c
//******************

// DHT11 uses a single wire custom protocol, completely different from I2C
// With I2C the hardware peripheral handles everything, here we have to manually
// wiggle the pin and measure pulse widths ourselves, this is called bit banging
// The protocol works like this:
//   1. We pull the line LOW for 18ms to wake the DHT11 up
//   2. DHT11 responds by pulling LOW for 80us then HIGH for 80us
//   3. DHT11 then sends 40 bits, each bit starts with 50us LOW then:
//      SHORT HIGH (26-28us) = bit 0
//      LONG  HIGH (70us)    = bit 1
//   4. We pack those 40 bits into 5 bytes
//   5. We verify byte4 (checksum) = byte0+byte1+byte2+byte3
//   6. If checksum passes, humidity = byte0, temperature = byte2

#include "dht11.h"
#include "timer.h"
#include <stdio.h>
// TIM3 is configured as a 1MHz free running timer in main.c using Timer_SetDelay_us(TIM3)
// Timer_Delay_us(TIM3, x) gives us accurate microsecond delays needed for DHT11 bit banging
// utiDelayUs was too inaccurate because it used NOP loops which get disrupted by the busy main loop

/// @brief Reads humidity and temperature from DHT11 sensor
/// @param port GPIO port the DHT11 data pin is connected to ex GPIOA
/// @param pin GPIO pin number ex 8 for PA8
/// @param data pointer to DHT11_Data struct to store results
/// @return 1 if read was successful, 0 if failed (timeout or bad checksum)
uint8_t DHT11_Read(GPIO_TypeDef* port, int pin, DHT11_Data* data)
{
    uint8_t bits[40] = {0};  // storage for the 40 individual bits
    uint8_t bytes[5] = {0};  // storage for the 5 packed bytes
    uint32_t timeout = 0;    // used to prevent infinite loops if DHT11 doesn't respond

    // STEP 1: Send the start signal to wake up the DHT11
    // The DHT11 sits idle with the line HIGH, we need to pull it LOW
    // for at least 18ms so it knows we want data
    _GPIO_SetPinMode(port, pin, _GPIO_PinMode_Output);  // take control of the pin
    _GPIO_PinClear(port, pin);                           // pull LOW
    Timer_Delay_us(TIM3, 18000);                         // hold LOW for 18ms

    // release the line by pulling HIGH, then switch to input so DHT11 can talk
    _GPIO_PinSet(port, pin);
    Timer_Delay_us(TIM3, 30);
    _GPIO_SetPinMode(port, pin, _GPIO_PinMode_Input);   // give control back to DHT11

    // STEP 2: Wait for DHT11 response signal
    // DHT11 will pull LOW for 80us then HIGH for 80us before sending data
    // if it never responds we timeout and return 0 (failed)

    // wait for DHT11 to pull LOW (start of response)
    timeout = 0;
    while(_GPIO_GetPinIState(port, pin) == 1)
    {
        Timer_Delay_us(TIM3, 1);
        if(++timeout > 100) return 0;  // DHT11 not responding
    }

    // wait for DHT11 to pull HIGH (second half of response)
    timeout = 0;
    while(_GPIO_GetPinIState(port, pin) == 0)
    {
        Timer_Delay_us(TIM3, 1);
        if(++timeout > 100) return 0;
    }

    // wait for DHT11 to pull LOW again, this means data is about to start
    timeout = 0;
    while(_GPIO_GetPinIState(port, pin) == 1)
    {
        Timer_Delay_us(TIM3, 1);
        if(++timeout > 100) return 0;
    }

    // STEP 3: Read 40 bits one at a time
    // each bit starts with a 50us LOW preamble then goes HIGH
    // short HIGH (under 40us) = 0
    // long  HIGH (over  40us) = 1
    for(int i = 0; i < 40; i++)
    {
        // wait for the 50us LOW preamble to finish
        timeout = 0;
        while(_GPIO_GetPinIState(port, pin) == 0)
        {
            Timer_Delay_us(TIM3, 1);
            if(++timeout > 100) return 0;
        }

      // measure how long the HIGH lasts using hardware timer directly
      // grab the timer counter at the start of the HIGH pulse
      uint16_t startCount = (uint16_t)TIM3->CNT;

      // wait for it to go LOW
      uint32_t timeout2 = 0;
      while(_GPIO_GetPinIState(port, pin) == 1)
      {
          if(++timeout2 > 200) return 0;
      }

      // difference in counts = microseconds elapsed since timer runs at 1MHz
      uint16_t highTime = (uint16_t)(TIM3->CNT - startCount);

      // if HIGH lasted more than 40us it's a 1, otherwise it's a 0
      bits[i] = (highTime > 40) ? 1 : 0;
    }

    // STEP 4: Pack 40 individual bits into 5 bytes
    // each byte is 8 bits, so we loop through 5 bytes
    // and for each byte we shift in 8 bits from the bits array
    for(int i = 0; i < 5; i++)
    {
        bytes[i] = 0;
        for(int j = 0; j < 8; j++)
        {
            // shift existing bits left to make room, then OR in the new bita
            bytes[i] = (bytes[i] << 1) | bits[i * 8 + j];
        }
    }

    // STEP 5: Verify the checksum
    // DHT11 sends byte4 as a checksum = byte0+byte1+byte2+byte3
    // if they dont match the data is corrupted, return 0
   
    if(bytes[4] != (uint8_t)(bytes[0] + bytes[1] + bytes[2] + bytes[3]))
    {
        return 0;  // checksum failed, data is bad, throw it away
    }

    // STEP 6: Store results in the struct
    // byte0 = humidity integer,  byte1 = humidity decimal (always 0 on DHT11)
    // byte2 = temperature integer, byte3 = temp decimal (always 0 on DHT11)
    data->humidity    = bytes[0];
    data->temperature = bytes[2];

    return 1;  // success
}