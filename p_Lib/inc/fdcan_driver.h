#ifndef FDCAN_DRIVER_H
#define FDCAN_DRIVER_H

#include <stdint.h>

/*
 * One Classical CAN frame.
 * DriveShield uses standard 11-bit identifiers and up to eight data bytes.
 */
typedef struct
{
    uint32_t Identifier; /* Standard CAN identifier: 0x000–0x7FF. */
    uint8_t DLC;         /* Number of payload bytes: 0–8. */
    uint8_t Data[8];     /* Payload bytes. */
} CAN_Frame_t;

/* Configure FDCAN hardware and its message RAM before starting communication. */
void FDCAN_Init(void);

/* Configure the CAN bus bit timing used by the application. */
void FDCAN_SetBaudRate(void);

/*
 * Configure the standard-ID receive filter.
 * The updated implementation also adds the bench command filter when enabled.
 */
void FDCAN_SetStandardFilter(uint16_t filter_id);

/* Enable CAN receive interrupts so incoming frames can be processed. */
void FDCAN_Interrupt_Config(void);

/* Leave initialization mode and begin CAN communication. */
void FDCAN_Start(void);

/* Enable the driver's loopback configuration for local CAN testing. */
void FDCAN_Enable_Loopback(void);

/* Attempt transmission; returns the driver's success/failure result. */
uint8_t FDCAN_Transmit(CAN_Frame_t *frame);

/* Read a pending frame from receive FIFO 0 into the supplied structure. */
void FDCAN_Read_RxFIFO0(CAN_Frame_t *frame);

#endif /* FDCAN_DRIVER_H */