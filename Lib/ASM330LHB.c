//*****************************************************************************
//ASM330LHB IMU c file
//PROJECT : DriveShield 
//AUTHOR  : Abdulhamid Siad
////*****************************************************************************
//#include "stm32g0b1xx.h"
#include "stm32g0xx.h"
#include "asm330lhb.h"
#include "i2c.h"
#include "gpio.h"
static int32_t gBiasX = 0, gBiasY = 0, gBiasZ = 0;  //gyro bias in mdps
/**
 * @brief Small helper that Writes a single byte to a register on the ASM330LHB IMU
 * @param reg The register address to write to
 * @param val The value to write to the register
 * @return 1 if successful, 0 otherwise
 */
static int IMU_Write(uint8_t reg, uint8_t val)
{
    return I2C_Writereg(I2C1, IMU_ADDR, reg, &val, 1);
}

/**
 * @brief Initializes the ASM330LHB IMU
 * @return 1 if successful, 0 otherwise
 */
int IMU_Init(void)
{
    
    //Checks WHO_AM_I, software-resets the chip, then writes the configuration.
    //Returns 1 = ready, 0 = something failed 
    uint8_t id = 0;
    if(!I2C_Readreg(I2C1, IMU_ADDR, IMU_WHO_AM_I, &id, 1))
    {
        return 0;
    }
    if(id != IMU_WHO_AM_I_VAL)
    {
        return 0;  //something answered, but not our chip
    }
    //Software reset, when reset the stm32 restarts the stm32 but the IMU keeps whatever settings it had from last time. Resetting
    //Calls after I2C_Init() and at least 35 ms after power-up.
    //35 ms turn-on time: ds Section 4.2 Electrical characteristics, page 11, it here means we always start from the datasheet defaults, a known state.
    IMU_Write(IMU_CTRL3_C, IMU_CTRL3_C_RESET);  //0x01 = SW_RESET bit
    utiDelay(35);                               //waits for 35 ms for the reset to complete

    //Time to obtain stable sensitivity (within ±5% of final value) switching from power-down to normal operation
    //Returns 1 = OK, 0 = chip did not answer or a write failed.
    
    if(!IMU_Write(IMU_CTRL3_C, IMU_CTRL3_CL_VAL)) //0x44 bdu and auto-increment
    {
        return 0;
    }
    if (!IMU_Write(IMU_CTRL1_XL, IMU_CTRL1_XL_VAL))  //0x44: accel 104 Hz, +-16 g
    {
        return 0;
    }
    if (!IMU_Write(IMU_CTRL2_G,  IMU_CTRL2_G_VAL)) //0x44: gyro 104 Hz, +-500 dps
    {
        return 0;
    }
    return 1;  //Initialization successful
}

/**
 * @brief Checks if new data is available from the IMU
 * @return 1 if new data is ready, 0 otherwise
 */
int IMU_DataReady(void)
{
    uint8_t s = 0;
    if (!I2C_Readreg(I2C1, IMU_ADDR, IMU_STATUS_REG, &s, 1))
        return 0;
    return s & IMU_STATUS_XLDA;  //Returns non-zero = new sample ready, 0 = not yet (or I2C error).
}

/**
 * @brief Reads data from the IMU
 * @param d Pointer to the IMU_Data structure to store the read data
 * @return 1 if successful, 0 otherwise
 */
int IMU_Read(IMU_Data *d)
{
    //Output register layout (ds pages 59-60), starting at 0x22:
    //b[0]  0x22 OUTX_L_G   b[1]  0x23 OUTX_H_G   -> gyro  X
    //b[2]  0x24 OUTY_L_G   b[3]  0x25 OUTY_H_G   -> gyro  Y
    //b[4]  0x26 OUTZ_L_G   b[5]  0x27 OUTZ_H_G   -> gyro  Z
    //b[6]  0x28 OUTX_L_A   b[7]  0x29 OUTX_H_A   -> accel X
    //b[8]  0x2A OUTY_L_A   b[9]  0x2B OUTY_H_A   -> accel Y
    //b[10] 0x2C OUTZ_L_A   b[11] 0x2D OUTZ_H_A   -> accel Z
    
    //one 12-byte burst read =  all 6 values from the same instant. Reading them one register at a time could 
    // mix two different samples. /This only works because IF_INC = 1
    //BDU = 1 also guarantees the low and high byte of each axis belong together p49
    uint8_t raw[12];
    if (!I2C_Readreg(I2C1, IMU_ADDR, IMU_OUTX_L_G, raw, 12))
        return 0;  //I2C error

    //Rebuilds each 16-bit value from its two bytes.
    //LOW byte comes first, HIGH byte second 
    //value = low | (high << 8)
    //Casting to int16_t makes the sign work. The data is two's complement
    //(ds pages 59-60: "16-bit word in two's complement"), so:
    //   0x07D0 ->  2000 (positive)
    //   0xF830 -> -2000 (negative, board flipped the other way)
    //Without the int16_t cast, 0xF830 would wrongly become 63536 so
    int16_t r[6];
    for (int i = 0; i < 6; i++)
       r[i] = (int16_t)(raw[2 * i] | (raw[2 * i + 1] << 8));

    //Converts raw counts to real units: value = counts x sensitivity
    //   Gyro  at +-500 dps: 17.5 mdps per count -> * 175 / 10
    //   Accel at +-16 g   : 0.488 mg per count  -> * 488 / 1000
    //Integer fractions instead of floats: the Cortex-M0+ has no FPU.
    //Cast to int32_t BEFORE multiplying: 32767 * 488 = 15,990,296, which
    //would overflow a 16-bit int. 32-bit holds it easily.
    //Example: board flat, accel Z raw = 2049 -> 2049 * 488 / 1000 = 999 mg
    d->gx = (int32_t)r[0] * IMU_GYR_NUM / IMU_GYR_DEN;   //mdps
    d->gy = (int32_t)r[1] * IMU_GYR_NUM / IMU_GYR_DEN;
    d->gz = (int32_t)r[2] * IMU_GYR_NUM / IMU_GYR_DEN;

    d->ax = (int32_t)r[3] * IMU_ACC_NUM / IMU_ACC_DEN;   //mg
    d->ay = (int32_t)r[4] * IMU_ACC_NUM / IMU_ACC_DEN;
    d->az = (int32_t)r[5] * IMU_ACC_NUM / IMU_ACC_DEN;
    
    d->gx -= gBiasX;    //remove gyro bias (0 until calibrated)
    d->gy -= gBiasY;
    d->gz -= gBiasZ;
    return 1;
}

int IMU_CalibrateGyro(uint16_t samples)
{
    IMU_Data d;
    int32_t sumX = 0, sumY = 0, sumZ = 0;
    uint16_t got = 0;

    gBiasX = gBiasY = gBiasZ = 0;   //so IMU_Read gives raw values while measuring
    //gyro output is junk for the first few samples after power-up, skip ~200 ms
    uint16_t skip = 0;
    while (skip < 20)
    {
        if (IMU_DataReady() && IMU_Read(&d)) skip++;
    }
    while (got < samples)
    {
        if (IMU_DataReady() && IMU_Read(&d))
        {
            //real bias is ~1 dps, over 5 dps means it got bumped
            if (d.gx > 5000 || d.gx < -5000 ||
                d.gy > 5000 || d.gy < -5000 ||
                d.gz > 5000 || d.gz < -5000)
            {
                return 0;
            }
            sumX += d.gx;
            sumY += d.gy;
            sumZ += d.gz;
            got++;
        }
    }
    gBiasX = sumX / samples;
    gBiasY = sumY / samples;
    gBiasZ = sumZ / samples;
    return 1;
}

void IMU_GetGyroBias(int32_t *bx, int32_t *by, int32_t *bz)
{
    *bx = gBiasX;
    *by = gBiasY;
    *bz = gBiasZ;
}
