# DriveShield: OBD-II Fleet Driver Behavior Monitor

DriveShield is a small device that plugs into a vehicle's OBD-II port and flags unsafe driving: harsh braking, rapid acceleration and sharp cornering. Each event is saved with its time and GPS location, sent to the cloud over Wi-Fi, and shown on a web dashboard where a fleet manager can see where the vehicle is, replay trips and review events.

**Live demo:** [driveshield.pages.dev](https://driveshield.pages.dev) (recorded data from a bench test, no setup needed)

Capstone project for CMPE 2965 (Computer Engineering Technology, NAIT, Fall 2026).

**Team**
- **Abdulhamid Siad:** PCB design (schematic and layout), ASM330LHB IMU driver with gyro bias calibration, servo cornering test rig, CAN bring-up, the first Python and C# ECU simulators, and the server side: ASP.NET Core API, database, MQTT listener and the web dashboard
- **Phalpreet Singh:** FDCAN driver and OBD-II polling, GPS and RTC, SD card library and archive, ESP32 Wi-Fi and MQTT firmware, event detection, main firmware integration and the AWS backend

## How it works

```
Vehicle ECU (or our ECU simulator)
   | CAN bus, 500 kbit/s, OBD-II requests for speed and RPM
   v
MCP2562FD CAN transceiver --> STM32G0B1 (FDCAN)
                                  |  detects harsh braking, rapid acceleration, sharp cornering
   ASM330LHB IMU  --I2C---------->|
   NEO-M8N GPS    --UART--------->|
   microSD card   <--SPI----------|  local log / offline buffer
                                  |  UART, AT commands
                                  v
                         ESP32 (ESP-AT firmware) --Wi-Fi/MQTT--> AWS (DynamoDB + read API)
                                                                      |
                                              ASP.NET Core server (keeps the API token off the browser)
                                                                      |
                                              Web dashboard (HTML/CSS/JS, Leaflet map)
```

The STM32 polls vehicle speed (PID 0x0D) and RPM (PID 0x0C) over CAN and reads the IMU. When a threshold is crossed it creates an event record. Every reading and event is sent to AWS through the ESP32, which only acts as a Wi-Fi bridge. All the processing happens on the STM32. The dashboard never talks to AWS directly. It goes through our own server, which adds the API token so it never ends up in browser code.

## Events

| Event | Rule | Source |
|---|---|---|
| Harsh braking | Speed drops more than 17 km/h within 1 s (about 0.48 g) | Vehicle speed over OBD-II |
| Rapid acceleration | Speed rises more than 15 km/h within 1 s (about 0.43 g) | Vehicle speed over OBD-II |
| Sharp cornering | Lateral acceleration over 0.47 g for at least 500 ms | IMU |

Braking and acceleration come from the vehicle's own speed data, and cornering comes only from the IMU. The thresholds are based on Geotab's published fleet defaults and will be tuned during testing.

## Hardware

- STM32G0B1 (NUCLEO-G0B1RE) as the main controller, using its built-in FDCAN peripheral in classic CAN mode
- MCP2562FD CAN transceiver
- ST ASM330LHB 6-axis IMU (STEVAL-MKI236A board), automotive grade
- u-blox NEO-M8N GPS module
- ESP32-WROOM-32 DevKit running Espressif's ESP-AT firmware
- Adafruit microSD breakout over SPI
- CANable 2.0 Pro USB-to-CAN adapter (slcan firmware) for bench testing with a laptop
- Cornering test rig: a servo swinging a 3D-printed stick with the IMU on the end

Everything is mounted on an MDF board with 3D-printed carriers. A custom 2-layer PCB was designed in KiCad but not fabricated.

## Software

- **STM32 firmware** (C, SEGGER Embedded Studio): FDCAN driver, OBD-II polling, event detection, GPS, ESP32 link. The IMU driver is bare-metal, written on our own register-level peripheral library.
- **ECU simulator** (C#, WinForms): acts like a car on the CAN bus through the CANable adapter and answers OBD-II requests. Used to run repeatable speed scenarios without a real vehicle.
- **CAN tools:** early testing used CANdevStudio on Kali Linux (SocketCAN). When the simulator moved to Windows, the adapter was reflashed to slcan, so we switched to CANgaroo, which runs on Windows and works with slcan.
- **Cloud** (AWS): receives records over MQTT, stores them in DynamoDB, and serves them through a read API
- **Server** (ASP.NET Core): forwards dashboard requests to the AWS API with the token kept on the server
  - `/Records`: newest records, with `limit`, `cursor` and `kind` (`telemetry` or `event`)
  - `/Events`: pages back through the API and returns only events
- **Dashboard** (HTML, CSS, JavaScript, Leaflet + OpenStreetMap, Chart.js)
  - **Live:** where the vehicle is now, speed, RPM, coolant, GPS status, current trip and its events
  - **Trips:** list of trips, map route with event pins, replay slider and speed chart
  - **Events:** every event with type filters and a link to the trip it happened in

## Status

**Working**
- OBD-II speed and RPM over CAN, tested with the ECU simulator
- Harsh braking and rapid acceleration detection, tested end to end from the simulator to the dashboard
- Sharp cornering detection, validated on the servo rig (12 of 12 test sweeps passed) and integrated into the main firmware
- GPS position and GPS-set RTC timestamps on readings and events
- Persistent SD card archive with acknowledged MQTT replay, so records survive a Wi-Fi outage
- Board to AWS to dashboard data path, with Live, Trips and Events pages on real board data

**Not done**
- Fabricating the custom PCB
- Multiple vehicles (testing used one device)
- Testing in a real vehicle (all testing was on the bench with the ECU simulator and servo rig)

## Running the dashboard locally

1. Open the server project in Visual Studio. The AWS API address and token are stored in .NET User Secrets, not in this repo, so you need to set them on your own machine first.
2. Press F5 and wait for "Application started".
3. Open the Client folder in VS Code and start it.
4. The pages load data from the server at `https://localhost:7125`.

## Repo notes

- Credentials, `bin/`, `obj/` and `.vs/` are kept out of the repo through `.gitignore`.
- CAD files (STL, STEP) are marked as binary in `.gitattributes`.
- The Raw Data folder holds test data and logs from bench runs.

## Project layout

Click a folder to open its README.

| Folder | What you'll find there |
|---|---|
| [Firmware_Tests](Firmware_Tests/README.md) | Each STM32 test project and what it proves, plus the main firmware built up step by step |
| [Software](Software/README.md) | The ECU simulator, the CAN tools, and how to run them |
| [Website](Website/README.md) | How the dashboard and server work, the endpoints, and how to run them |
| [PCB](PCB/README.md) | The custom board design and why it wasn't built |
| [3D Printing Files](3D%20Printing%20Files/README.md) | Each printed part and what it holds |
| [Datasheets](Datasheets/README.md) | Which datasheet goes with which part |