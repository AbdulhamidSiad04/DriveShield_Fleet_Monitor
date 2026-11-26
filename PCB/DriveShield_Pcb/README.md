# PCB

KiCad project for a custom DriveShield board. `DriveShield_Pcb.pdf` is the schematic if you don't have KiCad.

The board brings everything together on one PCB:

- STM32G0B1 (LQFP64) with its FDCAN peripheral
- MCP2562FD CAN transceiver with 120 ohm termination
- ESP32 DevKit on headers (UART1 with RTS/CTS)
- ASM330LHB IMU board over I2C
- microSD breakout over SPI
- GPS module over UART
- Power from the vehicle: fuse and reverse polarity protection, an LM2596 buck down to 5 V and an LDO down to 3.3 V

It's laid out as a 4-layer board for JLCPCB: signals on top, a solid ground plane, a split 3.3 V / 5 V power plane, and extra signals and ground on the bottom.

**Status:** designed but not fabricated. After talking it over with our instructor, we decided the cost wasn't worth it for this term, so the system is built with modules mounted on an MDF board instead. The PCB is still here as the design for a finished product.
