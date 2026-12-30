#!/usr/bin/env python3
"""Make a program for Athrill from Espressif's ELF of the ESP32-S3 mask ROM.

    tools/esp32s3_rom.py esp32s3_rev0_rom.elf esp32s3-rom.elf

The input is in https://github.com/espressif/esp-rom-elfs/releases. It has
its data at the addresses in RAM where the ROM uses it, so it cannot be
loaded as it is. The output is the ROM as the chip has it: 384 KiB at
0x40000000, with the initial values of the data where the ROM's start-up
code copies them from, and the symbols. The upper 128 KiB are also at
0x3ff00000, the address of the data bus.
"""
import struct
import sys

ROM = 0x40000000
ROM_SIZE = 0x60000
ROM1_DATA = 0x3FF00000  # the data address of ROM 1, which is at ROM + 0x40000
ROM1_OFFSET = 0x40000
ROM1_SIZE = ROM_SIZE - ROM1_OFFSET
RAM = range(0x3FC88000, 0x3FD00000)
ENTRY = 0x40000400  # the reset vector
# The start-up code copies by a table: start and end in RAM, source in ROM, and which core does it.
# These two words of the reset vector are its address and its end.
COPY_TABLE_WORDS = 0x40000428
PAGE = 0x1000
HEADER = 40
MACHINE_XTENSA = 94
WRONG_ROM = "this is not the ROM of the ESP32-S3 (esp32s3_rev0_rom.elf)"


def words(data, offset, count):
    return struct.unpack_from(f"<{count}I", data, offset)


def sections(elf):
    table = words(elf, 32, 1)[0]
    count, names = struct.unpack_from("<HH", elf, 48)
    headers = [words(elf, table + HEADER * i, 10) for i in range(count)]
    result = {}
    for header in headers:
        start = headers[names][4] + header[0]
        result[elf[start:elf.index(b"\0", start)].decode()] = header
    return result


def content(elf, header):
    return elf[header[4]:header[4] + header[5]]


def place(address):
    """Where an address of the ROM is in the image; None: it is not in the ROM."""
    if ROM <= address < ROM + ROM_SIZE:
        return address - ROM
    if ROM1_DATA <= address < ROM1_DATA + ROM1_SIZE:
        return address - ROM1_DATA + ROM1_OFFSET
    return None


def rom_image(elf, parts):
    rom = bytearray(ROM_SIZE)
    with_data = [header for header in parts.values() if header[1] == 1 and header[5]]
    for header in with_data:
        at = place(header[3])
        if at is not None:
            rom[at:at + header[5]] = content(elf, header)
    table, table_end = (place(address) for address in words(rom, COPY_TABLE_WORDS - ROM, 2))
    if table is None or table_end is None or not table < table_end:
        sys.exit(WRONG_ROM)
    for entry in range(table, table_end, 16):
        start, end, source, _ = words(rom, entry, 4)
        if start == end:
            continue
        source = place(source)
        if source is None or start not in RAM or not start < end <= RAM.stop:
            sys.exit(WRONG_ROM)
        for header in with_data:
            address = header[3]
            if start <= address < end:
                data = content(elf, header)[:end - address]
                at = source + address - start
                rom[at:at + len(data)] = data
    return rom


def program(rom, symbols, strings):
    names = b"\0.text\0.rodata\0.symtab\0.strtab\0.shstrtab\0"
    sizes = (len(rom), len(symbols), len(strings), len(names))
    at_symbols = PAGE + sizes[0]
    at_strings = at_symbols + sizes[1]
    at_names = at_strings + sizes[2]
    body = bytes(rom) + symbols + strings + names
    body += bytes(-len(body) % 4)
    headers = bytes(HEADER)
    headers += struct.pack("<10I", 1, 1, 6, ROM, PAGE, len(rom), 0, 0, 4, 0)
    headers += struct.pack("<10I", 7, 1, 2, ROM1_DATA, PAGE + ROM1_OFFSET, ROM1_SIZE, 0, 0, 4, 0)
    headers += struct.pack("<10I", 15, 2, 0, 0, at_symbols, len(symbols), 4, 1, 4, 16)
    headers += struct.pack("<10I", 23, 3, 0, 0, at_strings, len(strings), 0, 0, 1, 0)
    headers += struct.pack("<10I", 31, 3, 0, 0, at_names, len(names), 0, 0, 1, 0)
    start = b"\x7fELF\1\1\1" + bytes(9)
    start += struct.pack("<HHIIIIIHHHHHH", 2, MACHINE_XTENSA, 1, ENTRY, 52, PAGE + len(body), 0, 52, 32, 2, HEADER, 6, 5)
    start += struct.pack("<8I", 1, PAGE, ROM, ROM, len(rom), len(rom), 5, PAGE)
    start += struct.pack("<8I", 1, PAGE + ROM1_OFFSET, ROM1_DATA, ROM1_DATA, ROM1_SIZE, ROM1_SIZE, 4, PAGE)
    return start.ljust(PAGE, b"\0") + body + headers


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as file:
        elf = file.read()
    if elf[:6] != b"\x7fELF\1\1" or struct.unpack_from("<H", elf, 18)[0] != MACHINE_XTENSA:
        sys.exit("not a little-endian ELF file for Xtensa")
    parts = sections(elf)
    output = program(rom_image(elf, parts), content(elf, parts[".symtab"]), content(elf, parts[".strtab"]))
    with open(sys.argv[2], "wb") as file:
        file.write(output)


if __name__ == "__main__":
    main()
