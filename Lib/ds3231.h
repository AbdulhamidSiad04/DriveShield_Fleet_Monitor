//////////////////////////////////////////////////////////
// DS3231 library
// Purpose: Functions to read and set time on the DS3231 real time clock
// Author : Abdulhamid Siad
// Date   : 10 - 06 - 26
//////////////////////////////////////////////////////////

#ifndef  _DS3231_H 
#define  _DS3231_H 
#include "stm32g031xx.h"
#include "i2c.h"

#define DS3231_ADDY 0x68            //the address for my ds3231 component

typedef struct {
    uint8_t seconds;
    uint8_t minutes;
    uint8_t hours;
    uint8_t day;
    uint8_t date;
    uint8_t month;
    uint8_t year;
} DS3231_Time;

void DS3231_getTime(I2C_TypeDef* i2c, DS3231_Time* t);
void DS3231_setTime(I2C_TypeDef* i2c, DS3231_Time* t);

#endif
