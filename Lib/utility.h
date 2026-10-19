//*****************************************************************************
//ASM330LHB IMU Driver - header
//
//PROJECT : DriveShield (CMPE2965 capstone, NAIT)
//AUTHOR  : Abdulhamid Siad
//MCU     : STM32G0B1RE (Nucleo-G0B1RE for bench testing, custom PCB later)
//SENSOR  : ST ASM330LHB 6-axis IMU (3-axis accelerometer + 3-axis gyroscope)
//on the STEVAL-MKI236A adapter board (DIL24)
//BUS     : I2C1, PB8 = SCL (Nucleo D15), PB9 = SDA (Nucleo D14), 100 kHz
//
//---------------------------------------------------------------------------
//SOURCE DOCUMENTS (all page/section/table refs below point to these)
//---------------------------------------------------------------------------
//[DS]   ASM330LHB datasheet, DS13773 Rev 9            <- main reference
//[DB]   STEVAL-MKI236A data brief, DB4980 Rev 3       (adapter board)
//[NUC]  Nucleo-G0B1RE pinout / user manual            (board pins)
//[G0DS] STM32G0B1 datasheet, alternate function table (PB8/PB9 = AF6)
//[RM]   RM0444, STM32G0 reference manual              (I2C, RCC)
//Anything marked DESIGN CHOICE is our decision, not a datasheet fact.
//
//---------------------------------------------------------------------------
//WHAT THIS DRIVER IS FOR                                       DESIGN CHOICE
//---------------------------------------------------------------------------
//DriveShield uses the IMU for:
//1. Sharp cornering detection  -> lateral g-force + yaw rate (gyro Z)
//2. Mounting orientation calibration -> gravity vector tells us which way
//is "down" no matter how the box is mounted in the car
//3. Crash / impact detection  -> large g spike (later: wake-up interrupt)
//Hard braking and rapid acceleration come from OBD-II (vehicle speed), NOT
//from this sensor. That split was agreed with the instructor.
//[DS] Section 1 Overview, page 3: ST lists telematics and impact detection
//as target applications for this chip.
//
//---------------------------------------------------------------------------
//WHAT THE SENSOR ACTUALLY MEASURES (the concepts you must be able to explain)
//---------------------------------------------------------------------------
//ACCELEROMETER: acceleration along X, Y, Z in g (1 g = 9.81 m/s^2).
//It measures gravity too. Sitting still and flat it reads about +1 g on
//the axis pointing up and ~0 on the other two. That is NOT a bug, it is
//how we find "down" for orientation calibration.
//[DS] Section 4.6.2 Zero-g and zero-rate level, page 17:
//"A sensor in a steady state on a horizontal surface measures 0 g on
//both the X-axis and Y-axis, whereas the Z-axis measures 1 g."
//
//GYROSCOPE: rotation RATE around X, Y, Z in degrees per second (dps).
//It measures how fast it is turning, NOT what angle it is at.
//Sitting still it reads ~0 on all axes (plus a small offset/bias).
//Positive = counter-clockwise when looking down that axis.
//In a car, turning = rotation around the vertical axis = yaw.
//[DS] Section 4.6.1 Sensitivity, page 17 (positive = counterclockwise)
//[DS] Section 4.6.2, page 17 (zero-rate level = output with no rotation)
//
//AXIS DIRECTIONS:
//[DS] Section 3 Pin description, page 7, Figure 4 (accel X/Y/Z arrows and
//gyro pitch/roll/yaw, top view, relative to the pin 1 dot).
//Confirm on the real board with the six-face test (main.c) and mark them
//on the board with a Sharpie.
//[DB] Figure 1, page 2: U1 sits on TOP "Y axis to down", U2 on the BOTTOM
//"Y axis to JP1". The two chips are rotated relative to each other.
//
//---------------------------------------------------------------------------
//I2C ADDRESS
//---------------------------------------------------------------------------
//7-bit address is 110101x. The last bit comes from the SDO/SA0 pin:
//SDO/SA0 tied to VDDIO -> 0x6B
//SDO/SA0 tied to GND   -> 0x6A
//[DS] Section 5.1.1.1 I2C operation, page 20, paragraph 2 and Table 11
//[DS] Section 3, page 8, Table 1 (pin 1 SDO/SA0 = address LSB in I2C)
//
//The STEVAL-MKI236A carries TWO ASM330LHB chips (U1 top, U2 bottom). Their
//SDO pins are set by the small 2x3 jumper header (MHDR2X3) on the board.
//[DB] Figure 1 schematic, page 2
//Our scan only found 0x6B, so that is the chip we use. If the other chip
//were ALSO on 0x6B, both would answer at once and the data would be garbage.
//The six-face test catches that (the chips are mounted at different angles).
//
//I2C MODE needs CS tied HIGH (to VDDIO), and SDA/SCL need external pull-ups.
//[DS] Section 5.1 I2C/SPI interface, page 19, Table 9 and paragraph under
//5.1.1 ("Both the lines must be connected to Vdd_IO through external
//pull-up resistors")
//[DS] Section 7.1 Application hints, page 35, Figure 21 (reference wiring,
//ST shows 10k pull-ups)
//
//NOTE: WHO_AM_I also returns 0x6B. That is a coincidence. The address and
//the WHO_AM_I value are two unrelated things that happen to be equal.
//*****************************************************************************

#ifndef ASM330LHB_H
#define ASM330LHB_H

#include <stdint.h>

//---------------------------------------------------------------------------
//Device address  [DS] page 20, Table 11
//---------------------------------------------------------------------------
#define IMU_ADDR            0x6B    //7-bit address (the i2c lib shifts it left by 1)

//---------------------------------------------------------------------------
//Register addresses
//Full list: [DS] Section 8 Register map, pages 37-39, Table 19
//Each register's bit descriptions: [DS] Section 9, pages 40-74
//---------------------------------------------------------------------------
#define IMU_WHO_AM_I        0x0F    //[DS] 9.11, page 46, Table 40
#define IMU_CTRL1_XL        0x10    //[DS] 9.12, page 47, Tables 41-43
#define IMU_CTRL2_G         0x11    //[DS] 9.13, page 48, Tables 44-46
#define IMU_CTRL3_C         0x12    //[DS] 9.14, page 49, Tables 47-48
#define IMU_STATUS_REG      0x1E    //[DS] 9.25, page 58, Tables 72-73
#define IMU_OUTX_L_G        0x22    //[DS] 9.27-9.32, pages 59-60

#define IMU_WHO_AM_I_VAL    0x6B    //[DS] 9.11, page 46: "Its value is fixed at 6Bh"

//---------------------------------------------------------------------------
//Configuration values (each one decoded bit by bit)
//---------------------------------------------------------------------------

//CTRL3_C = 0x44 = 0100 0100
//Source: [DS] 9.14, page 49, Table 47 (bit layout) and Table 48 (meaning)
//bit7 BOOT      = 0  normal mode
//bit6 BDU       = 1  Block Data Update: the output registers do not change
//until BOTH the low and high byte have been read.
//Without this you can read the low byte of one sample
//and the high byte of the next one, which gives random
//spikes in the data that look like real motion.
//bit5 H_LACTIVE = 0  interrupt pins active high
//bit4 PP_OD     = 0  interrupt pins push-pull
//bit3 SIM       = 0  SPI 4-wire (unused, we are on I2C)
//bit2 IF_INC    = 1  auto-increment the register address during a multi-
//byte read, so one read of 12 bytes walks 0x22..0x2D.
//Table 48: "Default value: 1" (already on after reset)
//Also mentioned in [DS] 5.1.1.1, page 20.
//bit1           = 0  Table 47 note: "must be set to 0 for the correct
//operation of the device"
//bit0 SW_RESET  = 0  Table 48: software reset, "automatically cleared"
//(we write 0x01 once in IMU_Init to reset first)
#define IMU_CTRL3_C_RESET   0x01
#define IMU_CTRL3_C_VAL     0x44

//CTRL1_XL = 0x44 = 0100 0100
//Source: [DS] 9.12, page 47, Table 41 (layout), 42 (FS), 43 (ODR)
//bits7:4 ODR_XL = 0100 -> 104 Hz, high-performance mode     (Table 43)
//DESIGN CHOICE: driving events like a corner last
//1-5 seconds, so 104 Hz gives 100-500 samples each.
//bits3:2 FS_XL  = 01   -> +-16 g full scale                  (Table 42)
//Careful: Table 42 order is 00=2g, 01=16g, 10=4g, 11=8g
//DESIGN CHOICE: one setting covers cornering (~0.3-0.5 g)
//and crash spikes (several g). Resolution is still
//0.488 mg per count ([DS] Table 2, page 9), so a 0.5 g
//corner is ~1000 counts.
//bit1 LPF2_XL_EN = 0  second low-pass filter off (for now)  (Table 42)
//bit0            = 0  Table 41 note: must be 0
//Writing a non-zero ODR is what turns the accelerometer ON:
//[DS] Section 6.1 Operating modes, page 28, first paragraph.
#define IMU_CTRL1_XL_VAL    0x44

//CTRL2_G = 0x44 = 0100 0100
//Source: [DS] 9.13, page 48, Table 44 (layout), 45 (FS), 46 (ODR)
//bits7:4 ODR_G  = 0100 -> 104 Hz, same rate as the accelerometer (Table 46)
//bits3:2 FS_G   = 01   -> +-500 dps full scale                   (Table 45)
//Table 45 order: 00=250, 01=500, 10=1000, 11=2000 dps
//DESIGN CHOICE: a car turning hard is well under 100 dps,
//500 gives headroom for spinning the test rig by hand.
//bit1 FS_125    = 0   (1 would force +-125 dps)               (Table 45)
//bit0 FS_4000   = 0   (1 would force +-4000 dps)              (Table 45)
//Writing a non-zero ODR turns the gyro ON: [DS] 6.1, page 28.
#define IMU_CTRL2_G_VAL     0x44

//STATUS_REG bits  [DS] 9.25, page 58, Table 72 (layout) and Table 73
#define IMU_STATUS_XLDA     0x01    //bit0: new accelerometer sample ready
#define IMU_STATUS_GDA      0x02    //bit1: new gyroscope sample ready

//---------------------------------------------------------------------------
//Scale factors - must match the full-scale settings above
//Source: [DS] Section 4.1 Mechanical characteristics, page 9, Table 2
//rows LA_So (accel sensitivity) and G_So (gyro sensitivity)
//---------------------------------------------------------------------------
//The chip outputs signed 16-bit counts (two's complement, -32768..+32767).
//[DS] 9.27-9.32, pages 59-60: "16-bit word in two's complement"
//To get real units: value = counts x sensitivity.
//Accel at +-16 g : 0.488 mg per count   -> mg   = counts * 488 / 1000
//Gyro at +-500 dps: 17.5 mdps per count -> mdps = counts * 175 / 10
//Integer math (no floats) so printf stays simple and it is fast on the
//Cortex-M0+, which has no floating point unit.          DESIGN CHOICE
//If you change FS_XL or FS_G above, you MUST change these too (Table 2 has
//the sensitivity for every range).
#define IMU_ACC_NUM         488     //mg per count x1000   (Table 2, LA_So @ +-16 g)
#define IMU_ACC_DEN         1000
#define IMU_GYR_NUM         175     //mdps per count x10   (Table 2, G_So @ +-500 dps)
#define IMU_GYR_DEN         10

//---------------------------------------------------------------------------
//Expected accuracy (what "good" looks like in testing)
//Source: [DS] Table 2, page 9
//Accel zero-g offset  : +-20 mg at 25 C after factory trim (LA_TyOff)
//up to +-150 mg long term (LA_Off: soldering,
//temperature, aging) -> needs calibration in the car
//Gyro zero-rate level : +-2 dps at 25 C (G_TyOff)
//up to +-7 dps long term (G_Off) -> measure the gyro
//bias at startup while the car is stopped
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
//Data structure
//---------------------------------------------------------------------------
//Units: mg (thousandths of g) and mdps (thousandths of a degree per second)
//1000 mg   = 1 g
//1000 mdps = 1 dps
typedef struct
{
    int32_t ax, ay, az;     //acceleration, mg
    int32_t gx, gy, gz;     //angular rate, mdps
} IMU_Data;

//---------------------------------------------------------------------------
//Public functions
//---------------------------------------------------------------------------

//Checks WHO_AM_I, software-resets the chip, then writes the configuration.
//Call AFTER I2C_Init() and at least 35 ms after power-up.
//35 ms turn-on time: [DS] Section 4.2 Electrical characteristics, page 11,
//Table 3, row Ton.
//Returns 1 = OK, 0 = chip did not answer or a write failed.
int IMU_Init(void);

//Reads STATUS_REG. Returns non-zero when a new accelerometer sample is ready.
//Both sensors run at 104 Hz, so when accel is ready the gyro is too.
//Polling this avoids reading the same sample twice.
//[DS] 9.25, page 58, Table 73 (XLDA description)
int IMU_DataReady(void);

//Burst-reads all 12 output bytes in one I2C transaction and converts them
//to mg / mdps. Returns 1 = OK, 0 = I2C error.
//Burst read on the wire: [DS] 5.1.1.1, page 20, Table 15
//Output register order:   [DS] 9.27-9.32, pages 59-60
int IMU_Read(IMU_Data *d);

#endif //ASM330LHB_H