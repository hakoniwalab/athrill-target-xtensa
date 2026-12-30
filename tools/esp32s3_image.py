#!/usr/bin/env python3
"""Make the content of the flash from a program that the ESP32-S3's ROM loads.

    tools/esp32s3_image.py program.elf flash.bin

The image format is the one of Espressif's esptool ("Firmware Image Format").
What the program has in RAM is loaded by the ROM. What it has in the windows
of the flash, 0x42000000 and 0x3c000000, is in the flash at the same offset;
the program has to map it itself.
"""
import hashlib
import struct
import sys

WINDOWS = (0x42000000, 0x3C000000)
WINDOW_SIZE = 0x2000000
MACHINE_XTENSA = 94
CHIP_ID = 9  # the ESP32-S3
PT_LOAD = 1


def segments(elf):
    start, = struct.unpack_from("<I", elf, 28)
    size, count = struct.unpack_from("<HH", elf, 42)
    for i in range(count):
        kind, offset, address, _, length = struct.unpack_from("<5I", elf, start + size * i)
        if kind == PT_LOAD and length:
            yield address, elf[offset:offset + length]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as file:
        elf = file.read()
    if elf[:6] != b"\x7fELF\1\1" or struct.unpack_from("<H", elf, 18)[0] != MACHINE_XTENSA:
        sys.exit("not a little-endian ELF file for Xtensa")
    in_ram, in_flash = [], []
    for address, data in segments(elf):
        window = [base for base in WINDOWS if base <= address < base + WINDOW_SIZE]
        if window:
            in_flash.append((address - window[0], data))
        else:
            in_ram.append((address, data + bytes(-len(data) % 4)))

    entry, = struct.unpack_from("<I", elf, 24)
    # flash mode DIO, 80 MHz, 8 MB; no pin and no chip revision is asked for, and a hash is at the end
    image = struct.pack("<BBBBIB3xHB8xB", 0xE9, len(in_ram), 2, 0x3F, entry, 0xEE, CHIP_ID, 0, 1)
    checksum = 0xEF
    for address, data in in_ram:
        image += struct.pack("<II", address, len(data)) + data
        for byte in data:
            checksum ^= byte
    image += bytes(15 - len(image) % 16) + bytes([checksum])
    image += hashlib.sha256(image).digest()
    for offset, data in sorted(in_flash):
        if offset < len(image):
            sys.exit(f"the flash has two contents at 0x{offset:x}")
        image = image.ljust(offset, b"\xff") + data
    with open(sys.argv[2], "wb") as file:
        file.write(image)


if __name__ == "__main__":
    main()
