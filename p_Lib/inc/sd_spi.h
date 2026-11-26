#ifndef SD_SPI_H
#define SD_SPI_H
#include <stdint.h>

void SD_SPI_Hardware_Init(void);
void SD_PowerOn_Sequence(void);
uint8_t SD_SendCommand(uint8_t cmd, uint32_t arg, uint8_t crc);
uint8_t SD_Init(void);
uint8_t SD_Init1(void);
uint8_t SD_WriteBlock(uint32_t block_addr, const uint8_t *buffer);
uint8_t SD_ReadBlock(uint32_t block_addr, uint8_t *buffer);



#endif  