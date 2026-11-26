# Firmware Tests

Small STM32 test projects we used to bring up each part of the hardware on its own before putting everything together. Each folder is a SEGGER Embedded Studio project (open the `.emProject` file) for the NUCLEO-G0B1RE, unless noted. Most tests print their results over USART2 (PA2/PA3, 115200 baud), so open Tera Term or any serial terminal to see them.

Most projects use the shared drivers in `P_Lib`. The IMU projects use the register-level drivers in `Lib`.

## CAN bus

| Folder | What it tests |
|---|---|
| `CANBUS/CANTEST1` | FDCAN in internal loopback, no transceiver. Sends a fake ECU reply to itself. |
| `CANBUS/CANTEST2` | Sends a test frame through the MCP2562FD at 500 kbit/s, checked in CANdevStudio. |
| `CANBUS/CANTEST3` | Sends OBD-II requests (RPM, speed, load, coolant) and decodes the replies on 0x7E8. |

## ESP32 Wi-Fi

| Folder | What it tests |
|---|---|
| `ESP32` | Basic AT command check between the STM32 (USART1) and the ESP32. |
| `ESP32 _HighSpeedTest` | Switching the ESP32 link to 921600 baud. |
| `ESP32_WiFi_Config_1` | Baud rate, RTS/CTS flow control and station mode. |
| `ESP32_WiFi_Config_2` | Adds scanning for and joining the Wi-Fi network. |
| `ESP32_WiFi_MQTT_1` | Adds connecting to the MQTT broker and publishing. |

## GPS

| Folder | What it tests |
|---|---|
| `GPSTEST1` | First NEO-M8N test. Reads the GPS over UART with DMA and prints the fix status and PPS pulse. |
| `NEO_M8_UBX` | Switched to UBX NAV-PVT binary messages (USART3 on PC10/PC11, DMA). |
| `RTC_NEO_M8_UBX` | Sets the STM32 real-time clock from GPS time. |

## SD card

| Folder | What it tests |
|---|---|
| `SDCARD_FATFS` | Mounts the SD card with FatFs over SPI and writes a `LOG.CSV` file a PC can open. |

## IMU and cornering

| Folder | What it tests |
|---|---|
| `IMU/ServoIMUConfig` | First servo rig. Swings the stick with PWM and streams IMU data. Built for the STM32G031K8. |
| `IMU/IMUConfig` | Cornering rig test. Sweeps the stick at set speeds, compares the measured lateral g to a = ω²r, and checks the cornering detector with a pass/fail for each sweep. `teraterm.log` has a sample run. |

## Main firmware, step by step

These build the main firmware one piece at a time. Each one adds to the one before it.

| Folder | Adds |
|---|---|
| `Main/Main_1` | CAN, OBD-II polling and harsh braking / rapid acceleration detection |
| `Main/Main_2` | GPS and the RTC, plus a telemetry record |
| `Main/Main_3` | GPS position and time on each event (start, confirmed, end) |
| `Main/Main_4` | Record types and the outgoing queue |
| `Main/Main_5` | ESP32 Wi-Fi, MQTT and a boot counter, the full path to the cloud |