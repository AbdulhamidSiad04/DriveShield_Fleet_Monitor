#ifndef CORNERING_CONFIG_H
#define CORNERING_CONFIG_H
/* Production default: bench CAN commands and servo output are compiled out.
 * Set to 1 in the project's preprocessor definitions ONLY for the bench. */
#ifndef DRIVESHIELD_BENCH
#define DRIVESHIELD_BENCH 1
#endif
#ifndef CORNER_CAPTURE_RAW
#define CORNER_CAPTURE_RAW 0
#endif
#define CORNER_CAN_COMMAND 0x600U
#define CORNER_CAN_STATUS 0x601U
/* STM32G0B1RE: PB8/PB9 AF6 I2C1; PA8 AF2 TIM1_CH1. Confirm board wiring.
 * Identity mapping assumes chip +X forward, +Y left, +Z up (level at rest).
 * Direction stays UNKNOWN until signs are physically validated. */
#define CORNER_MAP_X 1
#define CORNER_MAP_Y 2
#define CORNER_MAP_Z 3
#define CORNER_DIRECTION_VALIDATED 0
/* I2C kernel explicitly selected to HSI16 in target port. Conservative ~100kHz
 * timing seed; confirm rise/fall timing on actual pull-ups before increasing. */
#define CORNER_I2C_TIMING 0x00303D5BU
#endif
