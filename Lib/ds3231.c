//******************
// DS3231 Library
// Author : Abdulhamid Siad
// Date : 10-06-26
// FILE: ds3231.c
//******************

#include "ds3231.h"
#include "i2c.h"

/*
Helper function to convert BCD to decimal
The DS3231 stores all time values in BCD format
So  I will neeed this each time am reading a value
And will keep it static to only use it on this file 
*/
static uint8_t bcd_To_decimal(uint8_t bcd)
{
// example: 0x47 = 0100 0111 in binary, means 47 seconds
// tens digit (4) is in upper 4 bits, ones digit (7) is in lower 4 bits
//
// shift right 4:    0100 0111 >> 4 = 0000 0100 = 4, then 4 * 10 = 40
// bitwise AND 0x0F: 0100 0111 & 0000 1111 = 0000 0111 = 7
// will then add:    40 + 7 = 47

return ((bcd >> 4)  * 10) + (bcd & 0x0F);
}

/*
Helper function to convert decimal to BCD
This is will be usefull when am writing time back to the DS3231
again static to only use it in this file
*/
static uint8_t decimal_To_bcd(uint8_t decimal)
{
// example: 47 decimal needs to become 0x47 BCD for the DS3231
// opposite of before, now we split and pack instead of unpack
//
// 47 / 10 = 4 (tens digit), shift left 4: 0000 0100 << 4 = 0100 0000
// 47 % 10 = 7 (ones digit): 0000 0111
// OR to combine: 0100 0000 | 0000 0111 = 0100 0111 = 0x47
return ((decimal / 10) << 4) | (decimal % 10);
}

/*
purpose :function to get the time from  the ds3231 over I2C and stores it in the DS3231_Time struct
        will use I2C_Readreg() from the i2c lib to read from address 0x00 to 0x06 so it stops at bit 0x06
        because the datasheet shows 0x07 to be about alarm something like that.
param : i2c and t: i2c is the peripheral to use and t is just a pointer to DS3231_Time struct in  my h file
        and that will be where results will be stored

returns  : void
*/
void DS3231_getTime(I2C_TypeDef* i2c, DS3231_Time* t)
{
    uint8_t buf[7];            //7 byte buffer one slot for each time register
                                //i.e buf[0] on data sheet shows seconds buf[1] =mins and so on
    //Will then read 7 bytes from DS3231 staring from 0x00
    //DS3231 auto increments the register after each byte so thats good it will move the internal pointer to  to 0x01 after 0x00 and so on
    //so will get all 7 time values in one shot like ex if time is 14:23:49 ds3231 sends buf[0]= 0x49 buf[1] = 0x23 buf[2]=0x14
    I2C_Readreg(i2c,DS3231_ADDY,0x00,buf,7);
    //so buf[2] = hours register = 0x02 lets say time of 13:00:00 DS3231 = buf[2] = 0x13
    //datasheet says During a multibyte access, when the address pointer reaches the end of the register space, it wraps around to location 00h
    //and 0x13 in binary = 0001 0011 then i will convert that from bcd to decimal using my helper bsc_To_decimal(buf[2])
    //and then bitwise and it with 0x3F to make bit6 0 so that the clock hour is 24 or instead of 12 
    //and also keeps bit 7 a 0 it's 0 anyways at the start.

    //hours register reading ,converting and masking
    t->hours = bcd_To_decimal(buf[2] & 0x3F);   
    //minutes register reading and converting
    t->minutes = bcd_To_decimal(buf[1]);
    //seconds register reading and converting
    t->seconds = bcd_To_decimal(buf[0]);
    //day register reading and converting
    t->day = bcd_To_decimal(buf[3]);
    //date register reading and converting
    t->date = bcd_To_decimal(buf[4]);
   
    // month register 0x05 has the century flag hiding in bit7, not month data
    // month data is only in bits 6:0, so will need to wipe bit7 out
    //
    // example: January with century bit set
    // bit7=1 means 2^7=128=1000 0000, January=1=0000 0001
    // combined: 1000 0000 | 0000 0001 = 1000 0001 = 0x81
    //
    // to fix it i will: AND with 0x7F (0111 1111), 0 clears bit7, 1s keep everything else
    // 1000 0001 & 0111 1111 = 0000 0001 = 0x01 = January correct
    t->month = bcd_To_decimal(buf[5] & 0x7F);
    //year register reading and converting
    t->year = bcd_To_decimal(buf[6]);
}

/*
purpose:it will write time to the DS3231 over I2C to set the clock takes the values
        from the DS3231_Time struct, and then converts them from decimal to bcd and 
        then writes them to the DS3231 registers.
param:  i2c and t: i2c is the peripheral to use and t is just a pointer to DS3231_Time struct in  my h file
        and it contains the time to set
return: void
*/
void DS3231_setTime(I2C_TypeDef* i2c, DS3231_Time* t)
{
    //same as before 7 byte buffer one slot for each time register
    //this will fill each slot with the bcd converted value from the struct
    uint8_t buff [7];

    //before writing ti it will convert each value from decimal to bcd using my helper
    //second register 0x00
    buff[0] = decimal_To_bcd(t->seconds);
    //minutes register 0x01
    buff[1] = decimal_To_bcd(t->minutes);   
    //hours register 0x02
    buff[2] = decimal_To_bcd(t->hours) & 0x3F;
    //days register 0x03
    buff[3] = decimal_To_bcd(t->day);
    //date register 0x04
    buff[4] = decimal_To_bcd(t->date);
    //month register 0x05
    buff[5] = decimal_To_bcd(t->month) & 0x7F;  
    //year register 0x06
    buff[6] = decimal_To_bcd(t->year);  

    //writes all 7 bytes to DS3231 starting register 0x00
    //all 7 registers get written in one shot cux DS3231 auto increments
    I2C_Writereg(i2c,DS3231_ADDY,0x00,buff,7);
}

