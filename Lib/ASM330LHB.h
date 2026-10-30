//*****************************************************************************
// ASM330LHB.h file
// PROJECT : DriveShield 
// AUTHOR  : Abdulhamid Siad
// SENSOR  : ST ASM330LHB 6-axis IMU (3-axis accelerometer + 3-axis gyroscope)
//*****************************************************************************

#ifndef ASM330LHB_H
#define ASM330LHB_H

#include <stdint.h>

#define IMU_ADDR            0x6B    //7-bit device address 
#define IMU_WHO_AM_I        0x0F    //Find it at  9.11 in ds, pg 46
#define IMU_CTRL1_XL        0x10    //Find it at  9.12 in ds, pg 47
#define IMU_CTRL2_G         0x11    //Find it at  9.13 in ds, pg 48
#define IMU_CTRL3_C         0x12    //Find it at  9.14 in ds, pg 49
#define IMU_STATUS_REG      0x1E    //Find it at  9.25 in ds, pg 58
#define IMU_CTRL1_XL_VAL    0x44    //accel 104 Hz, +-16 g
//Each axis is 16 bits split into two registers, low byte first. 
// So instead of 12 separate reads, we write 0x22 once and read 12 bytes in a row. 
// The chip auto-increments the address after each byte
#define IMU_OUTX_L_G        0x22    //Find it at  9.27-9.32 in ds, pg 59-60 

#define IMU_WHO_AM_I_VAL    0x6B    //Find it at  9.11 in ds, pg 46 : Its value is fixed at 6Bh

//CTRL3_C : Accelerometer control register  (R/W)
//CTRL3_C = 0x44 = 0100 0100 : all info about it on ds page 46
//bit7 BOOT= 0  normal mode
//bit6 BDU = 1  Block Data Update: the output registers do not change
//                       until BOTH the MSB and LSB byte have been read.
//                       Without this you can read the low byte of one sample
//                       and the high byte of the next one, which gives random
//                       spikes in the data that look like real motion.
//bit5 H_LACTIVE = 0  0: interrupt output pins active high; 1: interrupt output pins active low
//bit4 PP_OD     = 0  (0: push-pull mode; 1: open-drain mode)
//bit3 SIM       = 0  (0: 4-wire interface; 1: 3-wire interface) we are on I2C
//bit2 IF_INC    = 1  auto-increment the register address during a multi-
//                       byte read, so one read of 12 bytes walks 0x22..0x2D.
//                       ds page 46 says Default value: 1 (already on after reset)
//                       (0: disabled; 1: enabled)
//bit1           = 0  Table 47 says about bit 1: must be set to 0 for the correct operation of the device
//bit0 SW_RESET  = 0  Table 48: software reset : (0: normal mode; 1: reset device)
//                       (we write 0x01 once in IMU_Init to reset first)
//The accelerometer is activated from power-down by writing ODR_XL[3:0] in CTRL1_XL (10h) 
#define IMU_CTRL3_C_RESET   0x01                   //setting bit 0 to 1 resets the device find 9.14
#define IMU_CTRL3_CL_VAL     0x44

//CTRL2_G = 0x44 = 0100 0100 page 48
//bits7:4 ODR_G  = 0100 -> 104 Hz, 104 Hz is the middle option: fast enoughfor cornering,
//and light enough on the bus, the UART, and storage.
//bits3:2 FS_G   = 01   -> +-500 dps full scale the reason a car turning hard is well under 100 dps,
//500 gives headroom for spinning the test rig by hand. the Table 45 order: 00=250, 01=500, 10=1000, 11=2000 dps
//bit1 FS_125    = 0   (1 would force +-125 dps)              
//bit0 FS_4000   = 0   (1 would force +-4000 dps) 
//Writing a non-zero ODR turns the gyro ON: [DS] 6.1, page 28.
//the gyroscope is activated from power-down by writing ODR_G[3:0] in CTRL2_G (11h). 
#define IMU_CTRL2_G_VAL     0x44


//STATUS_REG  bits -> Status register (R)  ds 9.25, page 58,  Table 73
#define IMU_STATUS_XLDA     0x01    //bit0: Accelerometer new data available. Default value: 0
#define IMU_STATUS_GDA      0x02    //bit1: Gyroscope new data available. Default value: 0

//The chip doesn't output g or dps, it gives raw count between  -32768 and +32767 (two's complement).
//How it works real value = raw count * sensitivity from page 9 rows LA_So (accel sensitivity)
//and G_So (gyro sensitivity) ex from tbale 2:  Accel at ±16 g: 0.488 mg per count
//and Gyro at ±500 dps: 17.5 mdps per count
//Why NUM and DEN?: STM32G0 (Cortex-M0+) has no floating-point hardware, so decimal math is 
// slow and messy. Instead we write the decimal as a fraction of whole numbers:
// 0.488 = 488 / 1000  and 17.5 = 175 / 10

//Then in IMU_Read it does count * NUM / DEN, which is pure integer math.
//Important These numbers always have to match the FS bits in CTRL1_XL and CTRL2_G.
// ex:Board flat, accel Z reads 2049 counts: 2049 × 488 / 1000 = 999 mg ≈ 1 g (gravity)
// Turning, gyro Z reads 1714 counts: 1714 × 175 / 10 = 29,995 mdps = 30 °/s

#define IMU_ACC_NUM         488     //mg per count x1000   (Table 2, LA_So @ +-16 g)
#define IMU_ACC_DEN         1000
#define IMU_GYR_NUM         175     //mdps per count x10   (Table 2, G_So @ +-500 dps)
#define IMU_GYR_DEN         10

//Units: mg (thousandths of g) and mdps (thousandths of a degree per second)
//1000 mg   = 1 g
//1000 mdps = 1 dps
typedef struct
{
    int32_t ax, ay, az;     //acceleration, mg
    int32_t gx, gy, gz;     //angular rate, mdps
} IMU_Data;

//Checks WHO_AM_I, software-resets the chip, then writes the configuration.
//Calls after I2C_Init() and at least 35 ms after power-up.
//35 ms turn-on time: ds Section 4.2 Electrical characteristics, page 11,
//Time to obtain stable sensitivity (within ±5% of final value) switching from power-down to normal operation
//Returns 1 = OK, 0 = chip did not answer or a write failed.
int IMU_Init(void);

//Reads STATUS_REG. Returns non-zero when a new accelerometer sample is ready.
//Both sensors run at 104 Hz, so when accel is ready the gyro is too.
//Polling this avoids reading the same sample twice.
//ds 9.25, page 58, Table 73 (XLDA description)
int IMU_DataReady(void);

//Burst-reads all 12 output bytes in one I2C transaction and converts them
//to mg / mdps. Returns 1 = OK, 0 = I2C error.
//Burst read on the wire: ds 5.1.1.1, page 20, Table 15
//Output register order: ds 9.27-9.32, pages 59-60
int IMU_Read(IMU_Data *d);
int  IMU_CalibrateGyro(uint16_t samples);
void IMU_GetGyroBias(int32_t *bx, int32_t *by, int32_t *bz);

#endif //ASM330LHB_H