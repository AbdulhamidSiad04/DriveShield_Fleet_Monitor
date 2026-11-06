# DriveShield ECU simulator — manual diagnostics milestone

A focused Windows bench simulator for DriveShield. Classical CAN at 500 kbit/s,
standard request IDs 7DF/7E0, response ID 7E8. This is a deterministic diagnostic
model, not a complete or certified vehicle ECU.

## Three additions

1. Manual fault controls: select P0300 (random/multiple cylinder misfire) or P0118
   (coolant temperature circuit high), then Inject confirmed fault or Mark repaired.
2. Diagnostic reporting: Mode 01 PID 01 for MIL, stored-code count and readiness;
   Mode 03 for stored confirmed codes. PID 00 now advertises PID 01 too.
3. Mode 04 clears stored codes, MIL and readiness. Underlying active conditions
   remain. Run fault check explicitly re-detects those conditions and completes the
   two supported monitors. No automatic re-injection or hidden driving timer.

Controls are created and wired in Form1.cs; no manual Designer changes are required.
There is deliberately no local Clear diagnostics button: exercise Mode 04 from the
STM32. Clear log remains a display-only action.

## Model behavior

- Startup: no active or stored faults, MIL off, readiness incomplete.
- Injection represents an already-confirmed failure and stores the selected code
  immediately; repeated injection does not duplicate it. It does not change live
  speed/RPM/load/coolant values or execute all readiness monitors.
- Mark repaired removes only the underlying condition. Stored history and MIL
  remain until Mode 04 in this simplified model; real MIL ageing is not simulated.
- Run fault check stores every still-active condition and marks both supported
  monitors complete. Complete means the checks ran, not that they passed.
- Mode 04 clears stored codes, switches MIL off and sets supported monitors
  incomplete. It does not repair conditions. Repeated Mode 03/PID 01 reads do not
  run monitors. Click Run fault check to re-detect unrepaired faults.
- This bench profile accepts Mode 04 at any simulated speed/RPM. It does not model
  ignition or engine-off clearing preconditions. It has no permanent/pending DTCs,
  freeze frames, fault maturation, automatic MIL ageing, or persistent disk state.
- State survives serial disconnect/reconnect but resets when the app restarts.
- ECU silent suppresses diagnostic services as well as telemetry; a clear request
  received while silent does not clear anything. Already-processing work may finish
  during a toggle. A clear may execute even if its reply is later lost on the link;
  re-query the ECU to determine state.
- The model advertises only misfire and comprehensive-component readiness for a
  spark-ignition engine. B=55 means both supported/incomplete; B=05 means both
  complete. C=D=00: no non-continuous monitors claimed.
- Only two predefined faults are supported. Responses fit one classical CAN frame;
  expanding the list requires ISO-TP multi-frame transport first. No truncation.

## Request/response examples

All values below are hexadecimal CAN data bytes. Trailing 55 bytes are padding,
not part of the ISO-TP application payload. Requests may have 00 padding instead.

| Operation/state | Request on 7DF or 7E0 | Response on 7E8 |
| --- | --- | --- |
| Supported PIDs | 02 01 00 00 00 00 00 00 | 06 41 00 98 18 00 00 55 |
| Initial monitor status | 02 01 01 00 00 00 00 00 | 06 41 01 00 55 00 00 55 |
| No stored codes | 01 03 00 00 00 00 00 00 | 02 43 00 55 55 55 55 55 |
| Only P0300 stored | 01 03 00 00 00 00 00 00 | 04 43 01 03 00 55 55 55 |
| Both codes stored | 01 03 00 00 00 00 00 00 | 06 43 02 01 18 03 00 55 |
| P0300, monitors not yet run | 02 01 01 00 00 00 00 00 | 06 41 01 81 55 00 00 55 |
| Clear diagnostics | 01 04 00 00 00 00 00 00 | 01 44 55 55 55 55 55 55 |

On CAN, Mode 03 includes the DTC count immediately after 43. Each code then uses
two bytes. Codes are returned in ascending numeric order. Mode 03/04 have no PID;
02 01 03 is a different request and will not retrieve stored codes.

## STM32 bench test

Existing OBD2_RequestPID(pid) is for Mode 01 only. Add PID 01 to the polling list
if desired; the firmware still needs a parser for its four response bytes.
To request Mode 03 or 04, transmit a service-only frame using the existing driver:

```c
// Add prototype wherever your test code needs it; do not duplicate definitions.
static uint8_t OBD2_RequestDiagnosticService(uint8_t service)
{
    if (service != 0x03 && service != 0x04) return 0;
    CAN_Frame_t frame = {
        .Identifier = 0x7DF,
        .DLC = 8,
        .Data = {0x01, service, 0, 0, 0, 0, 0, 0}
    };
    return FDCAN_Transmit(&frame); // 1=submitted, 0=busy in the current driver
}
```

Schedule these through your test's normal transmit path; respect its busy return.
Do not put Mode 04 in the repeating PID loop: it would continually erase faults.
Simulator TX logs prove serial submission, not MCU reception or successful parsing.
The existing STM32 parser may ignore 43/44 until extended in the next firmware step.

1. Connect; confirm discovery now reports 01,04,05,0C,0D. Read PID 01/Mode 03:
   MIL off, zero stored codes, readiness incomplete.
2. Select P0300 and Inject confirmed fault. Read PID 01/Mode 03: MIL on, count 1,
   P0300. Inject again: count stays 1. Normal telemetry continues.
3. Mark repaired. Active becomes none; stored P0300 and MIL remain.
4. Send Mode 04 once. Expect 44, no stored codes, MIL off, readiness incomplete.
   Run fault check: readiness completes, P0300 stays absent.
5. Inject P0300 again; clear WITHOUT repairing. Active still shows P0300 but stored
   is empty. Reads alone leave it empty. Run fault check: P0300 and MIL return.
6. Inject P0118 too; confirm two stored codes and the exact two-code frame above.
   Enable ECU silent and try a clear: no reply or clearing. Disable to read again.

## Build and validation

Requires Windows, .NET 8 SDK with Windows desktop support, System.IO.Ports 8.0.0.
Extract into a separate folder, open DriveShield.csproj in Visual Studio, or:

```
dotnet restore DriveShield.csproj
dotnet build DriveShield.csproj
dotnet run --project DriveShield.csproj
```

Protocol/state tests (no adapter or WinForms required):

```
dotnet run --project Tests/ProtocolTests.csproj
```

Tests cover telemetry, discovery, exact diagnostic frames, repair/clear/re-detect,
duplicate injection, readiness, invalid requests with no clearing side effects,
silence, snapshot isolation, concurrent diagnostic operations, SLCAN parsing,
bounded logging and pause/resume. This authoring environment has no dotnet SDK:
the C# build and executable tests have NOT been run here. Source/project wiring
and archive integrity were checked. Windows layout and CAN timing need bench tests.

## Retained transport and log behavior

SlcanConnection owns SerialPort on one background worker. UI cancellation is awaited
on disconnect/close. Initial C rejection or missing acknowledgement is tolerated;
S6/O must acknowledge. Serial read timeouts are normal idle waits. Unexpected BELL
fails the session. No automatic reconnect. Counters reset on connect.

Pause log discards/counts display entries while CAN and counters continue. Resume
shows a skipped-entry summary without replay. Display queue is bounded at 1,000;
above 3,000 visible lines, retain the newest 2,000. Auto-scroll off preserves retained
history position; evicted lines cannot remain visible. Clear log affects display
only. ECU silent stays visibly selected across reconnects, keeps the adapter open,
and stops OBD application replies; CAN electrical acknowledgement is separate.

## Protocol references

- Elm Electronics ELM327 datasheet, interpreting/resetting trouble codes (pages
  35–36): https://www.elmelectronics.com/wp-content/uploads/2017/01/ELM327DS.pdf
- Snap-on OBD-II services/readiness:
  https://www.snapon.com/DiagnosticsManuals/Help/OBDII/Content/Common/Help%20Topics/OBD/OBDII%20Service%20Modes.htm

This limited bench model is not a claim of full SAE J1979 compliance.
