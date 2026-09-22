//******************
// DS3231 Library
// Author : Abdulhamid Siad
// Date : 13-06-26
// FILE: mpu6050.c
//******************

/*
 * DATASHEET ref for later :
 *   Section 4.30 - Register 107 (0x6B) PWR_MGMT_1   page 41
 *   Section 4.2  - Register 25  (0x19) SMPLRT_DIV   page 11
 *   Section 4.5  - Register 28  (0x1C) ACCEL_CONFIG  page 15
 *   Section 4.18 - Registers 59-64  (0x3B-0x40) Accel   page 30
 *   Section 4.19 - Registers 65-66  (0x41-0x42) Temp    page 31
 *   Section 4.20 - Registers 67-72  (0x43-0x48) Gyro    page 32
 *   Section 4.34 - Register 117 (0x75) WHO_AM_I   page 46
 *   TEMPERATURE CONVERSION FORMULA Datasheet: Section 4.19, page 31
*/
#include "mpu6050.h"
#include <math.h>

/// @brief 
//Purpose : To initialize the mpu6050 sensor by configuring the three important
//          registers needed before any data can be read,PWR_MGMT_1,SMPLRT_DIV and ACCEL_CONFIG  
/// @param i2c i2c the pointer to the I2C peripheral I2C1
//Returns : Void 
void MPU6050_init(I2C_TypeDef* i2c)
{
    uint8_t val;
    // PWR_MGMT_1 : Power Management 1 register on power up resets to 0x40 as per the datasheet
    // which means bit 6 sleep is set to 1 and the device in sleep mode won't give me data till woken up.
    // so I will write 0x01 to it and that makes bit 6 sleep 0 which wakes up and makes bit 0 the CLKSEL = 001
    // it selects the PLL with X axis gyroscope reference instead of internal 8MHz oscillator, the datasheet recommended that

    val = 0x01;
    I2C_Writereg(i2c,MPU6050_ADDY,MPU_PWR_MGMT_1,&val,1);

    //  SMPLRT_DIV : Sample Rate Divider register that divides the gyroscope output rate to set how fast
    //  the sensor updates its data registers. so with DLPF disabled gyroscope output rate = 8kHz, with DLPF 
    //  enabled gyroscope output rate = 1kHz, I won't be using DLPF so output rate =  1kHz the default.
    //  I will need about 100Hz for step counting. 100 samples per second is more than enough to catch step
    //  So using the formula from the datasheet   Gyroscope Output Rate / (1 + SMPLRT_DIV) : 100= 1000(1+SMPLRT_DIV)
    //  1+SMPLRT_DIV =10 -> SMPLRT_DIV = 9 = 0x09

    val = 0x09;
    I2C_Writereg(i2c,MPU6050_ADDY,MPU6050_SMPLRT_DIV,&val,1);

    // ACCEL_CONFIG : Accelerometer Configuration the XA_ST,YA_ST,ZA_ST are the self test bits, will keep them 0
    // AFS_SEL bit 4:3 they set the full scale range as per the table at  Section 4.50 page 15
    // Will use +-2g 0x00 because normal walking produces well under 2g of acceleration. gives max resolution meaning
    // small movements give larger number changes making step detection more reliable.
    val = 0x00;
    I2C_Writereg(i2c,MPU6050_ADDY,MPU_ACCEL_CONFIG,&val,1);
}

/// @brief 
//Purpose : Reads all sensor data from the MPU6050 in a single brust read. Gets accelerometer XYZ, temp and the gyro XYZ
//          all at the same sampling instant
/// @param i2c i2c the pointer to the I2C peripheral I2C1
/// @param data pointer to the MPU6050_Data  struct to store results
//Returns : Void 
void MPU6050_getData(I2C_TypeDef* i2c, MPU6050_Data* data)
{
    uint8_t buff[14];
    //  Will brust read at the starting register 0x3B ACCEL_XOUT_H
    //  It's critical to brust read all 14 bytes as per the datasheet page 30, when the i2c bus is idle, this guarantees all 14
    //  bytes come from the exact same sampling instant. Reading one byte at a time risks the sensor updating between reading, 
    //  giving mismatched data across the axes.
    I2C_Readreg(i2c,MPU6050_ADDY,MPU_ACCEL_XOUT,buff,14);
    
    // since i2c only able to send 8 bits and the accelerometer of mpu6050 gives 16 bit number, it means 16 binary digits, so the sensor 
    // splits the 16 bit number into two 8 bit chuncks and sends them separately. hgih byte = left half msb low byte = the right half lsb
    // the solution is the sensor split the 16 bits then put it togther and shift the high byte left by 8 positions to move it back where is belongs
    // ex: buff[0] = 0x0010 = 0000 0000 0001 0000 shift this one 8 bits left = 0001 0000 0000 0000, buff[1] = 0x0020 = 0000 0000 0010 0000
    // then or them together 0001 0000 0000 0000 | 0000 0000 0010 0000  =0001 0000 0010 0000 = 0x1020
    // so the sensor sends 2 6 bits the 0x10 to 0x3B reg and the 0x20 to 0x3C reg
    
    //Accel X buff[0] =0x3B and buff[1] = 0x3C because thats where I started the brust read and so on
    data -> accel_x = (int16_t)((buff[0] << 8) | buff[1]);
    //Accel Y
    data -> accel_y = (int16_t)((buff[2] << 8) | buff[3]);   
    //Accel Z
    data -> accel_z = (int16_t)((buff[4] << 8) | buff[5]);     
    //Temp 
    data -> temp_raw = (int16_t)((buff[6] << 8) | buff[7]);   
    //Gyro X
    data -> gyro_x = (int16_t)((buff[8] << 8) | buff[9]);
    //Gyro Y
    data -> gyro_y = (int16_t)((buff[10] << 8) | buff[11]);
    //Gyro Z
    data -> gyro_z = (int16_t)((buff[12] << 8) | buff[13]);

}

/// @brief 
/// Purpose :just reads the WhoAmI register to verify the device is connected and responding correctly on I2C
/// @param i2c 
/// @return : expected return 0x68 because thats the address of the device
uint8_t MPU6050_WhoAmI(I2C_TypeDef* i2c)
{   
    uint8_t val;
    //reads only registers that holds the upper 6 bits of the device i2c address. default value = 0x68
    //so it doesnt matter if i have the AD0 as high the AD0 only changes the actual I2C address used on the bus  not this register
    I2C_Readreg(i2c,MPU6050_ADDY,MPU_WHO_AM_I,&val,1);
    return val;
}

/// @brief 
/// Purpose : converts the raw 16 bit temp register value into degress celcius using the provided formula in the datasheet
/// @param data 
/// @return float the temperature in degrees celsius
float MPU6050_getTempC(MPU6050_Data* data)
{
    // formula = Temperature in degrees C = (TEMP_OUT Register Value as a signed quantity)/340 + 36.53
    // TEMP_OUT is signed 16 bit raw value from registers 0x41 and 0x42, the 340 and 36.53 are fixed scale factor
    // and offset defined by the company for this sensor.

    return (data-> temp_raw / 340.0f) + 36.53;
}

/// @brief 
///Purpose : This function calculates the total acceleration magnitude from all three axes using the 3D vector magnitude formula
///          this gives single value representing total force regardless of device positioning. this will be used as the primary input for
///          step detection. At rest this shoud read approx 1g due to gravity. a step causes a spike of around 1.2g and 1.5g
/// @param data pointer to the MPU6050_Data  struct to store results
/// @return : total acceleration magnitude in units of g,1g at rest, spikes during step
float MPU6050_getMagnitude(MPU6050_Data* data)
{
    // Will first convert the raw values to g units to do that raw values are 16 bit signed ints, at +-2g range the sensitivity is 16384 LSB per g
    // as per the datasheet section 4.18 page 30 and section 4.5 page 15, so dividing the raw value by 16384 gives acceleration in g units
    // Ex: if accel_z reads 16384 raw -> 16384/16384 = 1.0g and that is gravity pulling straight down on the Z axis

    float x = data->accel_x / MPU6050_ACCEL_SENS;
    float y = data->accel_y / MPU6050_ACCEL_SENS;
    float z = data->accel_z / MPU6050_ACCEL_SENS;

    //3D vector magnitude formula = |a| = sqrt(x^2+y^2+z^2) it's just pythagras applied twice, once in the XY place then again bring Z in.
    return sqrtf(x*x+ y*y + z*z);
}