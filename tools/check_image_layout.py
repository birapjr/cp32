#!/usr/bin/env python3
"""Verify the ESP32-S3 loader image against its linked kernel."""
from pathlib import Path
import struct
import subprocess
import sys


def load_ranges(segments):
    """Adjacent ELF sections may share a segment in the flash image."""
    ranges = []
    for address, data in sorted(segments):
        if ranges:
            start, previous = ranges[-1]
            end = start + len(previous)
            if address < end:
                raise ValueError(f"overlapping load segments at 0x{address:08X}")
            if address == end:
                ranges[-1] = (start, previous + data)
                continue
        ranges.append((address, data))
    return ranges


def verify_payload(image, entry, segments):
    if len(image) < 24 or image[0] != 0xE9:
        raise ValueError("invalid ESP image header")
    if struct.unpack_from("<I", image, 4)[0] != entry:
        raise ValueError("ESP image entry differs from CP32")
    offset = 24  # ESP32-S3 common and extended image headers
    actual = []
    for _ in range(image[1]):
        if offset + 8 > len(image):
            raise ValueError("truncated ESP segment header")
        address, size = struct.unpack_from("<II", image, offset)
        offset += 8
        if not size or offset + size > len(image):
            raise ValueError(f"invalid ESP segment size at 0x{address:08X}")
        actual.append((address, image[offset:offset + size]))
        offset += size
    if not segments or load_ranges(actual) != load_ranges(segments):
        raise ValueError("loader addresses or payload bytes differ from ELF")


def check(elf, image):
    headers = subprocess.check_output(
        ["xtensa-esp32s3-elf-readelf", "-lW", elf], text=True)
    contents = elf.read_bytes()
    segments = []
    for line in headers.splitlines():
        fields = line.split()
        if fields[:1] == ["LOAD"]:
            offset, address, _, size = (int(value, 16) for value in fields[1:5])
            if size:
                if offset + size > len(contents):
                    raise ValueError("truncated ELF load segment")
                segments.append((address, contents[offset:offset + size]))

    names = subprocess.check_output(["xtensa-esp32s3-elf-nm", "-n", elf], text=True)
    symbols = {parts[2]: int(parts[0], 16) for line in names.splitlines()
               if len(parts := line.split()) == 3}
    verify_payload(image.read_bytes(), symbols["CP32"], segments)
    boot_end = symbols["_iram_end"]
    extended_start = symbols["_iram_ext_start"]
    extended_end = symbols["_iram_ext_end"]
    stack_end = symbols["_runtime_stack_end"]
    # Fixed DRAM alias of CP32_APP_TEXT in esp32s3/app_layout.h.
    app_start = 0x3FCE8000
    if boot_end > extended_start or stack_end > app_start:
        raise ValueError("kernel crosses the loader or application boundary")
    print(f"Boot IRAM ends at 0x{boot_end:08X}, {extended_start - boot_end:,} bytes free")
    print(f"Extended IRAM ends at 0x{extended_end:08X}, "
          f"{extended_end - extended_start:,} bytes in shared SRAM")
    print(f"Kernel stacks end at 0x{stack_end:08X}, "
          f"{app_start - stack_end:,} bytes below the application")
    print("image layout check: PASS")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]), Path(sys.argv[2]))
    except (ValueError, KeyError) as error:
        sys.exit(f"image layout check failed: {error}")
