#!/usr/bin/env python3
"""
Fake OBD-II ECU for DriveShield testing.

Listens on SocketCAN for OBD-II Mode 01 requests (ID 0x7DF) and answers
like a real car ECU (ID 0x7E8) with values that change over time.

Supported PIDs:
  0x00  supported PIDs bitmap
  0x04  engine load       (swings ~5-55 %)
  0x05  coolant temp      (warms up from 20 C to 90 C)
  0x0C  engine RPM        (swings ~800-3000 rpm)
  0x0D  vehicle speed     (swings ~20-100 km/h)

Usage:
  python3 fake_ecu.py            # uses can0
  python3 fake_ecu.py slcan0     # other interface
"""
import math
import sys
import time

import can

REQUEST_ID = 0x7DF   # OBD-II functional request (what the STM32 sends)
RESPONSE_ID = 0x7E8  # ECU #1 response (what the STM32 filter accepts)
SUPPORTED = (0x04, 0x05, 0x0C, 0x0D)


def encode(pid, t):
    """Return the data bytes (A, B, ...) for a PID at time t seconds, or None."""
    if pid == 0x00:
        # 32-bit bitmap, MSB = PID 0x01 ... LSB = PID 0x20
        bits = 0
        for p in SUPPORTED:
            bits |= 1 << (32 - p)
        return list(bits.to_bytes(4, "big"))

    if pid == 0x0C:
        # RPM = ((A*256) + B) / 4  ->  raw = rpm * 4
        rpm = 800 + 2200 * (0.5 + 0.5 * math.sin(t / 3))
        raw = int(rpm * 4)
        return [(raw >> 8) & 0xFF, raw & 0xFF]

    if pid == 0x0D:
        # Speed = A
        return [int(60 + 40 * math.sin(t / 5)) & 0xFF]

    if pid == 0x04:
        # Load % = A * 100 / 255  ->  A = load * 255 / 100
        load = 30 + 25 * math.sin(t / 2)
        return [int(load * 255 / 100) & 0xFF]

    if pid == 0x05:
        # Temp C = A - 40  ->  A = temp + 40
        temp = min(90, 20 + int(t * 2))
        return [temp + 40]

    return None  # unsupported PID: a real ECU just stays quiet


def main():
    channel = sys.argv[1] if len(sys.argv) > 1 else "can0"
    bus = can.Bus(interface="socketcan", channel=channel)
    start = time.time()
    print(f"Fake ECU running on {channel}. Waiting for requests on 0x{REQUEST_ID:X}...")

    try:
        for msg in bus:
            if msg.is_extended_id or msg.arbitration_id != REQUEST_ID:
                continue

            d = msg.data
            # d[0] = byte count, d[1] = mode, d[2] = PID
            if len(d) < 3 or d[1] != 0x01:
                continue

            pid = d[2]
            payload = encode(pid, time.time() - start)
            if payload is None:
                print(f"  request PID 0x{pid:02X} -> not supported, ignoring")
                continue

            # [length, 0x41 (Mode 01 + 0x40), PID, A, B, ...] padded to 8 bytes
            data = [len(payload) + 2, 0x41, pid] + payload
            data += [0x00] * (8 - len(data))

            bus.send(can.Message(arbitration_id=RESPONSE_ID, data=data, is_extended_id=False))
            print(f"  request PID 0x{pid:02X} -> reply {' '.join(f'{b:02X}' for b in data)}")
    except KeyboardInterrupt:
        pass
    finally:
        bus.shutdown()
        print("\nStopped.")


if __name__ == "__main__":
    main()
