//*****************************************************************************
//ASM330LHB IMU Driver - implementation
//
//PROJECT : DriveShield (CMPE2965 capstone, NAIT)
//AUTHOR  : Abdulhamid Siad
//
//Source key (same as asm330lhb.h):
//[DS] ASM330LHB datasheet DS13773 Rev 9
//
//---------------------------------------------------------------------------
//HOW THIS FILE TALKS TO THE CHIP
//---------------------------------------------------------------------------
//Everything goes through the bare-metal I2C library (i2c.c):
//I2C_Readreg (i2c, addr, reg, pData, size) -> read  'size' bytes from 'reg'
//I2C_Writereg(i2c, addr, reg, pData, size) -> write 'size' bytes to   'reg'
//Both return 1 on success, 0 on NACK or timeout.
//
//WRITING a register on the wire ([DS] 5.1.1.1, page 20, Table 12):
//START | addr+W | ACK | reg | ACK | data | ACK | STOP
//
//READING registers on the wire ([DS] 5.1.1.1, page 20, Table 15):
//START | addr+W | ACK | reg | ACK | REPEATED START | addr+R | ACK |
//data0 | ACK | data1 | ACK ... | dataN | NACK | STOP
//The first half tells the chip WHICH register, the second half reads it.
//With IF_INC on (CTRL3_C bit2), the chip moves to the next register after
//every byte, so one transaction can read all 12 output registers in a row.
//*****************************************************************************

#include "stm32g0b1xx.h"
#include "asm330lhb.h"
#include "i2c.h"
#include "gpio.h"       //utiDelay()

//---------------------------------------------------------------------------
//IMU_Write
//Small helper: write ONE byte to ONE register.
//I2C_Writereg wants a pointer to the data, so we pass the address of 'val'.
//'static' = only this file can use it, it is not part of the public API.
//Returns 1 = written (chip ACKed), 0 = failed.
//---------------------------------------------------------------------------
static int IMU_Write(uint8_t reg, uint8_t val)
{
    return I2C_Writereg(I2C1, IMU_ADDR, reg, &val, 1);
}

//---------------------------------------------------------------------------
//IMU_Init
//Brings the chip from "just powered" to "streaming data at 104 Hz".
//Must be called AFTER I2C_Init() and at least 35 ms after power-up
//(turn-on time Ton, [DS] 4.2, page 11, Table 3).
//Returns 1 = ready, 0 = something failed (see each step).
//---------------------------------------------------------------------------
int IMU_Init(void)
{
    //-----------------------------------------------------------------------
    //STEP 1: Is the chip there, and is it the right chip?
    //WHO_AM_I (0x0F) is read-only and always 0x6B ([DS] 9.11, page 46).
    //Getting 0x6B back proves in one shot: power, CS high (I2C mode),
    //pull-ups, address, and our I2C read code all work.
    //-----------------------------------------------------------------------
    uint8_t id = 0;
    if (!I2C_Readreg(I2C1, IMU_ADDR, IMU_WHO_AM_I, &id, 1))
        return 0;                       //no ACK: wiring / address / power
    if (id != IMU_WHO_AM_I_VAL)
        return 0;                       //something answered, but not our chip

    //-----------------------------------------------------------------------
    //STEP 2: Software reset ([DS] 9.14, page 49, Table 48, SW_RESET bit)
    //The IMU has its own power, separate from the STM32's reset button.
    //When you press RESET or re-flash, the STM32 restarts but the IMU keeps
    //whatever settings it had from last time. Resetting it here means we
    //always start from the datasheet defaults, a known state.
    //SW_RESET clears itself when the reset is done ("automatically cleared").
    //-----------------------------------------------------------------------
    IMU_Write(IMU_CTRL3_C, IMU_CTRL3_C_RESET);  //0x01 = SW_RESET bit
    utiDelay(10);                               //generous wait for the reset

    //-----------------------------------------------------------------------
    //STEP 3: Configure. Order matters:
    //1. CTRL3_C first, so BDU is on BEFORE any data starts coming out.
    //2. Then CTRL1_XL and CTRL2_G. Writing a non-zero ODR is what takes each
    //   sensor out of power-down ([DS] 6.1, page 28). Before this point the
    //   output registers hold nothing useful.
    //Each write is checked: if the chip does not ACK, stop and report.
    //(Every value is decoded bit by bit in asm330lhb.h)
    //-----------------------------------------------------------------------
    if (!IMU_Write(IMU_CTRL3_C,  IMU_CTRL3_C_VAL))  return 0;  //0x44: BDU + auto-increment  [DS] 9.14, p49
    if (!IMU_Write(IMU_CTRL1_XL, IMU_CTRL1_XL_VAL)) return 0;  //0x44: accel 104 Hz, +-16 g   [DS] 9.12, p47
    if (!IMU_Write(IMU_CTRL2_G,  IMU_CTRL2_G_VAL))  return 0;  //0x44: gyro 104 Hz, +-500 dps [DS] 9.13, p48

    //TODO later (not needed for Phase 2):
    //- read the 3 registers back and compare, to prove the writes stuck
    //- gyro bias calibration at rest (offset up to +-7 dps long term,
    //  [DS] 4.1, page 9, Table 2, G_Off)
    //- crash detection: wake-up interrupt on INT1
    //  INT_CFG1 0x58 ([DS] 9.41, p65), WAKE_UP_THS 0x5B ([DS] 9.43, p66),
    //  WAKE_UP_DUR 0x5C ([DS] 9.44, p67), MD1_CFG 0x5E ([DS] 9.46, p68)
    return 1;
}

//---------------------------------------------------------------------------
//IMU_DataReady
//Asks the chip "do you have a NEW sample yet?"
//STATUS_REG 0x1E ([DS] 9.25, page 58, Tables 72-73):
//bit0 XLDA = 1 -> new accelerometer data
//bit1 GDA  = 1 -> new gyroscope data
//XLDA goes back to 0 after we read the accel output registers.
//Both sensors run at 104 Hz, so checking XLDA is enough for both.
//Why bother: the main loop runs much faster than 104 Hz. Without this check
//we would read the same sample over and over and log duplicates.
//Returns non-zero = new sample ready, 0 = not yet (or I2C error).
//---------------------------------------------------------------------------
int IMU_DataReady(void)
{
    uint8_t s = 0;
    if (!I2C_Readreg(I2C1, IMU_ADDR, IMU_STATUS_REG, &s, 1))
        return 0;
    return s & IMU_STATUS_XLDA;
}

//---------------------------------------------------------------------------
//IMU_Read
//Reads one complete sample (all 6 axes) and converts it to real units.
//Returns 1 = OK (d is filled), 0 = I2C error (d unchanged).
//---------------------------------------------------------------------------
int IMU_Read(IMU_Data *d)
{
    //-----------------------------------------------------------------------
    //Output register layout ([DS] 9.27-9.32, pages 59-60), starting at 0x22:
    //b[0]  0x22 OUTX_L_G   b[1]  0x23 OUTX_H_G   -> gyro  X
    //b[2]  0x24 OUTY_L_G   b[3]  0x25 OUTY_H_G   -> gyro  Y
    //b[4]  0x26 OUTZ_L_G   b[5]  0x27 OUTZ_H_G   -> gyro  Z
    //b[6]  0x28 OUTX_L_A   b[7]  0x29 OUTX_H_A   -> accel X
    //b[8]  0x2A OUTY_L_A   b[9]  0x2B OUTY_H_A   -> accel Y
    //b[10] 0x2C OUTZ_L_A   b[11] 0x2D OUTZ_H_A   -> accel Z
    //
    //ONE 12-byte burst read = all six values from the SAME instant.
    //Reading them one register at a time could mix two different samples.
    //This only works because IF_INC = 1 (auto-increment, [DS] 9.14, p49).
    //BDU = 1 also guarantees the low and high byte of each axis belong
    //together ([DS] 9.14, p49).
    //-----------------------------------------------------------------------
    uint8_t b[12];
    if (!I2C_Readreg(I2C1, IMU_ADDR, IMU_OUTX_L_G, b, 12))
        return 0;

    //-----------------------------------------------------------------------
    //Rebuild each 16-bit value from its two bytes.
    //LOW byte comes first, HIGH byte second ("little-endian").
    //   value = low | (high << 8)
    //Casting to int16_t makes the sign work. The data is two's complement
    //([DS] pages 59-60: "16-bit word in two's complement"), so:
    //   0x07D0 ->  2000 (positive)
    //   0xF830 -> -2000 (negative, board flipped the other way)
    //Without the int16_t cast, 0xF830 would wrongly become 63536.
    //-----------------------------------------------------------------------
    int16_t r[6];
    for (int i = 0; i < 6; i++)
        r[i] = (int16_t)(b[2 * i] | (b[2 * i + 1] << 8));

    //-----------------------------------------------------------------------
    //Convert raw counts to real units: value = counts x sensitivity
    //Sensitivity from [DS] 4.1, page 9, Table 2:
    //   Gyro  at +-500 dps: 17.5 mdps per count -> * 175 / 10
    //   Accel at +-16 g   : 0.488 mg per count  -> * 488 / 1000
    //Integer fractions instead of floats: the Cortex-M0+ has no FPU.
    //
    //Cast to int32_t BEFORE multiplying: 32767 * 488 = 15,990,296, which
    //would overflow a 16-bit int. 32-bit holds it easily.
    //
    //Example: board flat, accel Z raw = 2049 -> 2049 * 488 / 1000 = 999 mg
    //-----------------------------------------------------------------------
    d->gx = (int32_t)r[0] * IMU_GYR_NUM / IMU_GYR_DEN;   //mdps
    d->gy = (int32_t)r[1] * IMU_GYR_NUM / IMU_GYR_DEN;
    d->gz = (int32_t)r[2] * IMU_GYR_NUM / IMU_GYR_DEN;
    d->ax = (int32_t)r[3] * IMU_ACC_NUM / IMU_ACC_DEN;   //mg
    d->ay = (int32_t)r[4] * IMU_ACC_NUM / IMU_ACC_DEN;
    d->az = (int32_t)r[5] * IMU_ACC_NUM / IMU_ACC_DEN;
    return 1;
}