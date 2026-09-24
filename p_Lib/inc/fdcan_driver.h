# include <stdint.h>

typedef struct 
{
    uint32_t Identifier; //11 bit CAN ID 
    uint8_t DLC;         // Data Length Code (0-8)
    uint8_t Data[8];     // Up to 8 bytes of payload
} CAN_Frame_t;

void FDCAN_Transmit(CAN_Frame_t *frame);
void FDCAN_Read_RxFIFO0(CAN_Frame_t *frame);
void FDCAN_Init(void);
void FDCAN_Enable_Loopback(void);
void FDCAN_SetBaudRate(void);
void FDCAN_SetStandardFilter(uint16_t filter_id);
void FDCAN_Interrupt_Config(void);
void OBD2_RequestPID(uint8_t pid);
void OBD2_ParseResponse(CAN_Frame_t *frame);
uint32_t OBD2_GetRPM(void);
uint32_t OBD2_GetSpeed(void);
