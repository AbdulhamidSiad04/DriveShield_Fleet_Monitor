#include "stm32g0b1xx.h"
#include "clock.h"
#include "fdcan_driver.h"

int main(void)
{
    // 1. Initialize System
    Clock_InitPll(PLL_64MHZ);
    FDCAN_Init();
    FDCAN_SetBaudRate();
    FDCAN_SetStandardFilter(0x7E8); // Set filter to accept ECU response
    FDCAN_Interrupt_Config();
    
    // 2. Enable internal loopback for testing without hardware
    FDCAN_Enable_Loopback(); 

    // 3. Simulate an ECU Response for 3000 RPM
    // RPM formula: ((A * 256) + B) / 4. 
    // To simulate 3000 RPM: 3000 * 4 = 12000. 12000 in hex is 0x2EE0.
    // Therefore, A = 0x2E, B = 0xE0.
    CAN_Frame_t testFrame;
    testFrame.Identifier = 0x7E8;
    testFrame.DLC = 8;
    testFrame.Data[0] = 04;    // Number of additional data bytes
    testFrame.Data[1] = 0x41; // Mode 01 Response
    testFrame.Data[2] = 0x0C; // PID OC for RPM and OD for Speed
    testFrame.Data[3] = 0x12; // A
    testFrame.Data[4] = 0x34; // B
    testFrame.Data[5] = 0x00;
    testFrame.Data[6] = 0x00;
    testFrame.Data[7] = 0x2E;

    // 4. Transmit the simulated frame
    FDCAN_Transmit(&testFrame);

    while(1)
    {
        // vehicle_rpm should now equal 3000
    }
}