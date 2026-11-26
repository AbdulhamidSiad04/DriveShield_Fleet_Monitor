# Software

PC-side tools for testing the CAN side of DriveShield without a real car.

| Folder | What it is |
|---|---|
| `Program` | **The ECU simulator we use now.** C# WinForms app that acts like a car's ECU on the CAN bus through the CANable adapter (slcan, shows up as a COM port). It answers OBD-II requests for speed and RPM, runs speed scenarios for testing harsh braking and rapid acceleration, and has an "ECU silent" mode to test what the device does when the car stops answering. `Tests` holds unit tests for the OBD-II and slcan code. Its own README covers the diagnostic trouble code features. |
| `DriveShield` | The first version of the simulator: manual speed and RPM only. Kept for history. |
| `fake_ecu` | `fake_ecu.py`, a Python fake ECU for Linux (SocketCAN). This was our first request/response test before the C# simulator existed. |
| `CANgaroo` | CANgaroo workspace file set up for the slcan adapter, for watching the CAN bus on Windows. |
| `AbdulhamidSiad_CANTest` | Early STM32CubeIDE project using ST's HAL for FDCAN2 and USART2. Our first CAN test before writing our own register-level drivers. |

## Running the simulator

1. Plug in the CANable adapter and check its COM port in Device Manager.
2. Open `Program/DriveShield.slnx` in Visual Studio and press F5.
3. Pick the COM port and click Connect.
4. Set speed and RPM by hand, or start a scenario.

Only one program can use the COM port at a time, so close CANgaroo before connecting the simulator.
