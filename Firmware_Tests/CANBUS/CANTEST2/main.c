#include <stdio.h>
#include <string.h>
#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"

#include "gpio.h"

int main(void)
{
    // 1. Initialize System
    Clock_InitPll(PLL_64MHZ);
    FDCAN_Init();
    
    // Remember: Ensure CANdevStudio is broadcasting 500kbps Classical CAN
    FDCAN_SetBaudRate();
    
    // Modify filter if CANdevStudio sends broadcast logs instead of responding to 0x7DF
    FDCAN_SetStandardFilter(0x7E8); 
    FDCAN_Interrupt_Config();
    
    // Call FDCAN_Start() instead of FDCAN_Enable_Loopback() for physical transceiver
    FDCAN_Start(); 

    while (1)
{
    CAN_Frame_t testFrame;

    testFrame.Identifier = 0x123;
    testFrame.DLC = 8;

    testFrame.Data[0] = 0x11;
    testFrame.Data[1] = 0x22;
    testFrame.Data[2] = 0x33;
    testFrame.Data[3] = 0x44;
    testFrame.Data[4] = 0x55;
    testFrame.Data[5] = 0x66;
    testFrame.Data[6] = 0x77;
    testFrame.Data[7] = 0x88;

    FDCAN_Transmit(&testFrame);


    // Put a reasonable delay here, e.g. 500 ms
}
}