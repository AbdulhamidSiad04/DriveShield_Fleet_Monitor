#!/usr/bin/env python3
"""Prepare host-side archive files and validate/export the DriveShield v1 format.
py .\archive_tool.py prepare "D:\DSARCH" --segments 8 --sectors 256
This tool never formats a disk. Preparation creates NEW files in a NEW folder.
It does not prove physical contiguity: firmware must verify that before raw I/O.
Exported JSONL uses explicit field names/units and is NOT an AWS upload payload.
py .\archive_tool.py export "D:\DSARCH\SEG00000.BIN" ".\trip_segment0.jsonl"
"""
import argparse
from contextlib import ExitStack
import json
import math
from pathlib import Path
import struct
import sys
import zlib

SECTOR = 512
# Match archive_app.c, archive_journal.h, and archive_port.c in this build.
ARCHIVE_ID = bytes.fromhex('00112233445566778899aabbccddeeff')
SEGMENT_COUNT = 8
ACK_SLOTS = 32
BENCH_SEGMENT_SECTORS = 256
MAX_SEGMENT_SECTORS = (128 * 1024 * 1024) // SECTOR
FORMATS = {'u8': '<B', 'u16': '<H', 'i16': '<h', 'u32': '<I',
           'i32': '<i', 'f32': '<f'}
# Field order is the persistent format; changing it requires a new version.
FIELDS = {0: [['QueueSequence', 'u32'],
     ['Identity.Installation[0]', 'u32'],
     ['Identity.Installation[1]', 'u32'],
     ['Identity.Installation[2]', 'u32'],
     ['Identity.Installation[3]', 'u32'],
     ['Identity.Boot', 'u32'],
     ['EnqueuedMs', 'u32'],
     ['Payload.Telemetry.Sequence', 'u32'],
     ['Payload.Telemetry.CapturedMs', 'u32'],
     ['Payload.Telemetry.Utc.Year', 'u16'],
     ['Payload.Telemetry.Utc.Month', 'u8'],
     ['Payload.Telemetry.Utc.Day', 'u8'],
     ['Payload.Telemetry.Utc.Hour', 'u8'],
     ['Payload.Telemetry.Utc.Minute', 'u8'],
     ['Payload.Telemetry.Utc.Second', 'u8'],
     ['Payload.Telemetry.UtcValid', 'u8'],
     ['Payload.Telemetry.EngineRPM', 'u32'],
     ['Payload.Telemetry.SpeedKmh', 'u32'],
     ['Payload.Telemetry.EngineLoadPct', 'u8'],
     ['Payload.Telemetry.CoolantTempC', 'i16'],
     ['Payload.Telemetry.LatitudeE7', 'i32'],
     ['Payload.Telemetry.LongitudeE7', 'i32'],
     ['Payload.Telemetry.HorizontalAccuracyMm', 'u32'],
     ['Payload.Telemetry.GpsAgeMs', 'u32'],
     ['Payload.Telemetry.PositionValid', 'u8']],
 1: [['QueueSequence', 'u32'],
     ['Identity.Installation[0]', 'u32'],
     ['Identity.Installation[1]', 'u32'],
     ['Identity.Installation[2]', 'u32'],
     ['Identity.Installation[3]', 'u32'],
     ['Identity.Boot', 'u32'],
     ['EnqueuedMs', 'u32'],
     ['Payload.DrivingEvent.FormatVersion', 'u32'],
     ['Payload.DrivingEvent.Event.Sequence', 'u32'],
     ['Payload.DrivingEvent.Event.StartMs', 'u32'],
     ['Payload.DrivingEvent.Event.ConfirmedMs', 'u32'],
     ['Payload.DrivingEvent.Event.EndMs', 'u32'],
     ['Payload.DrivingEvent.Event.DurationMs', 'u32'],
     ['Payload.DrivingEvent.Event.StartSpeedKmh', 'u32'],
     ['Payload.DrivingEvent.Event.EndSpeedKmh', 'u32'],
     ['Payload.DrivingEvent.Event.Type', 'u32'],
     ['Payload.DrivingEvent.Event.EndReason', 'u32'],
     ['Payload.DrivingEvent.Event.Truncated', 'u8'],
     ['Payload.DrivingEvent.Event.SpeedChangeKmh', 'f32'],
     ['Payload.DrivingEvent.Event.PeakEstimatedAccelerationMps2', 'f32'],
     ['Payload.DrivingEvent.Start.AtMs', 'u32'],
     ['Payload.DrivingEvent.Start.Utc.Year', 'u16'],
     ['Payload.DrivingEvent.Start.Utc.Month', 'u8'],
     ['Payload.DrivingEvent.Start.Utc.Day', 'u8'],
     ['Payload.DrivingEvent.Start.Utc.Hour', 'u8'],
     ['Payload.DrivingEvent.Start.Utc.Minute', 'u8'],
     ['Payload.DrivingEvent.Start.Utc.Second', 'u8'],
     ['Payload.DrivingEvent.Start.UtcSourceAgeMs', 'u32'],
     ['Payload.DrivingEvent.Start.UtcValid', 'u8'],
     ['Payload.DrivingEvent.Start.UtcStatus', 'u32'],
     ['Payload.DrivingEvent.Start.LatitudeE7', 'i32'],
     ['Payload.DrivingEvent.Start.LongitudeE7', 'i32'],
     ['Payload.DrivingEvent.Start.HorizontalAccuracyMm', 'u32'],
     ['Payload.DrivingEvent.Start.GpsAgeMs', 'u32'],
     ['Payload.DrivingEvent.Start.PositionValid', 'u8'],
     ['Payload.DrivingEvent.Start.PositionStatus', 'u32'],
     ['Payload.DrivingEvent.Confirmed.AtMs', 'u32'],
     ['Payload.DrivingEvent.Confirmed.Utc.Year', 'u16'],
     ['Payload.DrivingEvent.Confirmed.Utc.Month', 'u8'],
     ['Payload.DrivingEvent.Confirmed.Utc.Day', 'u8'],
     ['Payload.DrivingEvent.Confirmed.Utc.Hour', 'u8'],
     ['Payload.DrivingEvent.Confirmed.Utc.Minute', 'u8'],
     ['Payload.DrivingEvent.Confirmed.Utc.Second', 'u8'],
     ['Payload.DrivingEvent.Confirmed.UtcSourceAgeMs', 'u32'],
     ['Payload.DrivingEvent.Confirmed.UtcValid', 'u8'],
     ['Payload.DrivingEvent.Confirmed.UtcStatus', 'u32'],
     ['Payload.DrivingEvent.Confirmed.LatitudeE7', 'i32'],
     ['Payload.DrivingEvent.Confirmed.LongitudeE7', 'i32'],
     ['Payload.DrivingEvent.Confirmed.HorizontalAccuracyMm', 'u32'],
     ['Payload.DrivingEvent.Confirmed.GpsAgeMs', 'u32'],
     ['Payload.DrivingEvent.Confirmed.PositionValid', 'u8'],
     ['Payload.DrivingEvent.Confirmed.PositionStatus', 'u32'],
     ['Payload.DrivingEvent.End.AtMs', 'u32'],
     ['Payload.DrivingEvent.End.Utc.Year', 'u16'],
     ['Payload.DrivingEvent.End.Utc.Month', 'u8'],
     ['Payload.DrivingEvent.End.Utc.Day', 'u8'],
     ['Payload.DrivingEvent.End.Utc.Hour', 'u8'],
     ['Payload.DrivingEvent.End.Utc.Minute', 'u8'],
     ['Payload.DrivingEvent.End.Utc.Second', 'u8'],
     ['Payload.DrivingEvent.End.UtcSourceAgeMs', 'u32'],
     ['Payload.DrivingEvent.End.UtcValid', 'u8'],
     ['Payload.DrivingEvent.End.UtcStatus', 'u32'],
     ['Payload.DrivingEvent.End.LatitudeE7', 'i32'],
     ['Payload.DrivingEvent.End.LongitudeE7', 'i32'],
     ['Payload.DrivingEvent.End.HorizontalAccuracyMm', 'u32'],
     ['Payload.DrivingEvent.End.GpsAgeMs', 'u32'],
     ['Payload.DrivingEvent.End.PositionValid', 'u8'],
     ['Payload.DrivingEvent.End.PositionStatus', 'u32']]}


def crc(data):
    """Match firmware CRC-32/ISO-HDLC, including its initial/final XORs."""
    return zlib.crc32(data) & 0xffffffff


def segment_header(archive_id, slot, generation, sectors):
    """Construct the same immutable 512-byte header as DSA_SegmentHeader."""
    data = bytearray(SECTOR)
    struct.pack_into('<4sHH16sQQI', data, 0, b'DSAR', 1, 512,
                     archive_id, slot, generation, sectors)
    struct.pack_into('<I', data, 508, crc(data[:508]))
    return data


def journal_header():
    """Match AJ_Header: descriptor, archive ID, slot count, padding, CRC."""
    data = bytearray(SECTOR)
    struct.pack_into('<4sHH16sI', data, 0, b'DSJH', 1, SECTOR, ARCHIVE_ID, ACK_SLOTS)
    struct.pack_into('<I', data, 508, crc(data[:508]))
    return data


def prepare(folder, count=SEGMENT_COUNT, mib=None, *, sectors=None):
    """Create the complete pre-zeroed archive for the current firmware."""
    if count != SEGMENT_COUNT:
        raise ValueError(f'This firmware requires exactly {SEGMENT_COUNT} segments')
    if mib is not None:
        if sectors is not None or not 1 <= mib <= 128:
            raise ValueError('Use either 1..128 whole MiB or a sector count')
        sectors = mib * 1024 * 1024 // SECTOR
    if sectors is None:
        sectors = BENCH_SEGMENT_SECTORS
    if not 2 <= sectors <= MAX_SEGMENT_SECTORS:
        raise ValueError(f'Use 2..{MAX_SEGMENT_SECTORS} sectors per segment (including its header)')

    zero_chunk = bytes(64 * 1024)
    # Claim a new directory exclusively. Roll back only files created by this run.
    with ExitStack() as cleanup:
        folder.mkdir(parents=True, exist_ok=False)
        cleanup.callback(folder.rmdir)
        for slot in range(count + 1):
            if slot == count:
                path = folder / 'ACKS.BIN'
                header = journal_header()
                data_sectors = ACK_SLOTS
            else:
                path = folder / f'SEG{slot:05d}.BIN'
                header = segment_header(ARCHIVE_ID, slot, 1, sectors)
                data_sectors = sectors - 1
            with path.open('xb') as stream:
                cleanup.callback(path.unlink)
                stream.write(header)
                remaining = data_sectors * SECTOR
                while remaining:
                    length = min(remaining, len(zero_chunk))
                    stream.write(zero_chunk[:length])
                    remaining -= length
        cleanup.pop_all()
    print(f'Prepared {folder}: {count} segments x {sectors} sectors, '
          f'{count * (sectors - 1)} usable data sectors, ACKS.BIN ({1 + ACK_SLOTS} sectors).')
    print(f'Archive ID {ARCHIVE_ID.hex()}. Firmware verifies physical contiguity at boot.')


def decode_record(frame):
    """Decode exact field widths and reject unsupported or malformed frames."""
    if len(frame) < 4:
        raise ValueError('short record header')
    length, kind, version = struct.unpack_from('<HBB', frame)
    if length != len(frame) or version != 1 or kind not in FIELDS:
        raise ValueError('unsupported record version/type/length')
    result = {'archive_format': 1, 'kind': 'telemetry' if kind == 0 else 'event'}
    pos = 4
    for name, type_name in FIELDS[kind]:
        fmt = FORMATS[type_name]
        size = struct.calcsize(fmt)
        if pos + size > length:
            raise ValueError('truncated record field')
        value = struct.unpack_from(fmt, frame, pos)[0]
        if type_name == 'f32' and (not math.isfinite(value) or abs(value) > 1000000):
            raise ValueError('float outside schema-2 serializer range')
        result[name] = value
        pos += size
    if pos != length or not result['Identity.Boot'] or not result['QueueSequence']:
        raise ValueError('record length or identity invalid')
    return result


def decode_sector(data, slot, generation, index):
    """Check CRC and expected physical position before decoding any record.

    A zero sector is unused. Any other malformed/stale sector is reported;
    callers may continue scanning subsequent sectors for salvageable records.
    """
    if data == bytes(SECTOR):
        return []
    if len(data) != SECTOR or struct.unpack_from('<I', data, 508)[0] != crc(data[:508]):
        raise ValueError('sector CRC mismatch')
    magic, version, count, used, reserved, found_slot, found_gen, found_index = \
        struct.unpack_from('<4sHHHHQQI', data)
    if (magic != b'DSD1' or version != 1 or reserved or count == 0 or
            used > 476 or (found_slot, found_gen, found_index) != (slot, generation, index)):
        raise ValueError('sector framing/location/generation mismatch')
    pos = 32
    records = []
    for _ in range(count):
        if pos+4 > 32+used:
            raise ValueError('record count exceeds used bytes')
        length = struct.unpack_from('<H', data, pos)[0]
        if length < 4 or pos+length > 32+used:
            raise ValueError('record exceeds sector boundary')
        records.append(decode_record(data[pos:pos+length]))
        pos += length
    if pos != 32+used or any(data[pos:508]):
        raise ValueError('used length or padding mismatch')
    return records


def inspect(path, output):
    """Scan an entire file, export only validated sectors, report every rejection.

    This is a desktop validator, NOT the firmware boot recovery algorithm.
    A damaged sector does not hide later valid sectors. Nonzero exit status
    distinguishes a clean archive from an export with skipped damaged sectors.
    """
    errors = records = 0
    with path.open('rb') as stream:
        header = stream.read(SECTOR)
        if len(header) != SECTOR:
            raise ValueError('short segment header')
        magic, version, size, archive_id, slot, generation, capacity = \
            struct.unpack_from('<4sHH16sQQI', header)
        if (magic != b'DSAR' or version != 1 or size != 512 or generation == 0 or
                capacity < 2 or path.stat().st_size != capacity*512 or
                header != segment_header(archive_id, slot, generation, capacity)):
            raise ValueError('invalid segment header, CRC, version or file size')
        for index in range(1, capacity):
            data = stream.read(SECTOR)
            try:
                found = decode_sector(data, slot, generation, index)
            except ValueError as error:
                errors += 1
                print(f'{path.name}: sector {index}: {error}', file=sys.stderr)
                continue
            for record in found:
                if output:
                    output.write(json.dumps(record, allow_nan=False) + '\n')
                records += 1
    print(f'{path.name}: {records} valid records, {errors} rejected sectors', file=sys.stderr)
    return errors


def main():
    """Dispatch explicit preparation/validation/export operations; never overwrite."""
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    prep = commands.add_parser('prepare')
    prep.add_argument('folder', type=Path, help='new archive folder, e.g. D:/DSARCH')
    prep.add_argument('--segments', type=int, default=SEGMENT_COUNT,
                      help='must match the current firmware (8)')
    size = prep.add_mutually_exclusive_group()
    size.add_argument('--mib', type=int, help='whole MiB per segment (1..128)')
    size.add_argument('--sectors', type=int, help='512-byte sectors per segment (default: 256)')
    check = commands.add_parser('check')
    check.add_argument('segment', type=Path)
    export = commands.add_parser('export')
    export.add_argument('segment', type=Path)
    export.add_argument('jsonl', type=Path)
    args = parser.parse_args()
    try:
        if args.command == 'prepare':
            prepare(args.folder, args.segments, args.mib, sectors=args.sectors)
            return 0
        if args.command == 'export':
            with args.jsonl.open('x', encoding='utf-8') as output:
                return 2 if inspect(args.segment, output) else 0
        return 2 if inspect(args.segment, None) else 0
    except (OSError, ValueError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
