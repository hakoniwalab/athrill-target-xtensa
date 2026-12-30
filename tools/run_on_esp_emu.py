#!/usr/bin/env python3
"""Runs a test program on Espressif's esp-emu and prints its results.

Usage: tools/run_on_esp_emu.py --esp-emu <esp-emu> --toolchain <bin> <program.elf>

esp-emu is run as a program, and asked through its GDB port. The test program
takes the place of the mask ROM: that needs names of functions that the real
ROM has, which are added to a copy of the file; the program must end below
0x40057000. The results are the words that test/instructions/print.S would
print, read from memory at the label "finished".

With --console: the lines beginning with "S3 " that the program itself writes to
UART0, up to "S3 end".
"""
import argparse
import pathlib
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROM_NAMES = """rom_chip_i2c_readReg rom_chip_i2c_writeReg rom_i2c_readReg
rom_i2c_readReg_Mask rom_i2c_writeReg rom_i2c_writeReg_Mask rom_chip_i2c_readReg_org
software_reset software_reset_cpu s_ticks_per_us ets_rom_layout_p ets_rom_layout
rom_cache_internal_table_ptr cache_internal_func_obj rom_spiflash_legacy_data
rom_default_spiflash_legacy_data rom_spiflash_legacy_funcs
rom_default_spiflash_legacy_funcs ets_ops_table_ptr ets_ops_default_table
_rom_store_table _data_end our_instances_ptr our_instances""".split()
PREFIX = "xtensa-esp32s3-elf-"


class EspEmu:
    """The chip stopped at its reset vector, and commands of GDB's protocol"""

    def __init__(self, program, rom, folder, stopped=True):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        folder = pathlib.Path(folder)
        (folder / "settings.json").write_text('{"autoupdate": false}')
        (folder / "flash.bin").write_bytes(b"\xff" * 0x400000)
        self.log = folder / "esp-emu.txt"
        self.process = subprocess.Popen(
            [program, "--config", "settings.json", "--chip", "esp32s3", "--firmware",
             "flash.bin", "--rom", str(rom), "--timeout", "60",
             *(["--gdb", str(port), "--gdb-halt"] if stopped else [])], cwd=folder, stdin=subprocess.DEVNULL,
            stdout=self.log.open("wb"), stderr=subprocess.STDOUT)
        self.buffer = b""
        if not stopped:
            return
        for _ in range(100):
            try:
                self.socket = socket.create_connection(("127.0.0.1", port), timeout=30)
                return
            except OSError:
                if self.process.poll() is not None:
                    break
                time.sleep(0.1)
        self.close()
        raise SystemExit(self.log.read_text(errors="replace"))

    def command(self, text):
        data = text.encode()
        self.socket.sendall(b"$" + data + b"#%02x" % (sum(data) & 255))
        return self.answer()

    def answer(self):
        while True:
            start = self.buffer.find(b"$")
            end = self.buffer.find(b"#", start + 1)
            if start >= 0 and end >= 0 and len(self.buffer) >= end + 3:
                text = self.buffer[start + 1:end].decode("latin1")
                self.buffer = self.buffer[end + 3:]
                self.socket.sendall(b"+")
                return text
            data = self.socket.recv(65536)
            if not data:
                raise EOFError("esp-emu closed the connection")
            self.buffer += data

    def words(self, address, count):
        result = []
        while count > 0:
            part = min(count, 512)
            data = bytes.fromhex(self.command(f"m{address:x},{4 * part:x}"))
            result += struct.unpack(f"<{part}I", data)
            address += 4 * part
            count -= part
        return result

    def registers(self):
        """pc, the 64 registers, LBEG, LEND, LCOUNT, SAR, WINDOWBASE, WINDOWSTART, ..."""
        data = bytes.fromhex(self.command("g"))
        return struct.unpack(f"<{len(data) // 4}I", data)

    def run_to(self, address):
        if self.command(f"Z0,{address:x},3") != "OK":
            raise SystemExit("esp-emu does not take the breakpoint")
        self.command("c")
        pc = self.registers()[0]
        if pc != address:
            raise SystemExit(f"esp-emu stopped at 0x{pc:08x}")

    def console(self):
        """What the program has printed when "S3 end" is there"""
        for _ in range(300):
            text = self.log.read_text(errors="replace")
            lines = re.findall(r"^S3 .*$", text, re.MULTILINE)
            if "S3 end" in lines or self.process.poll() is not None:
                break
            time.sleep(0.1)
        if "S3 end" not in lines:
            raise SystemExit(text)
        return lines

    def close(self):
        self.process.terminate()
        self.process.wait()


def symbols(toolchain, program):
    done = subprocess.run([str(pathlib.Path(toolchain, PREFIX + "nm")), str(program)],
                          capture_output=True, text=True, check=True)
    lines = (line.split() for line in done.stdout.splitlines())
    return {fields[-1]: int(fields[0], 16) for fields in lines if len(fields) == 3}


def as_rom(toolchain, program, output):
    command = [str(pathlib.Path(toolchain, PREFIX + "objcopy"))]
    for name in ROM_NAMES:
        command += ["--add-symbol", f"{name}=0x40057000"]
    subprocess.run(command + [str(program), str(output)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--esp-emu", required=True)
    parser.add_argument("--toolchain", required=True)
    parser.add_argument("--console", action="store_true")
    parser.add_argument("program")
    options = parser.parse_args()
    emulator = str(pathlib.Path(options.esp_emu).resolve())
    names = symbols(options.toolchain, options.program)
    with tempfile.TemporaryDirectory() as folder:
        rom = pathlib.Path(folder) / "rom.elf"
        as_rom(options.toolchain, options.program, rom)
        emu = EspEmu(emulator, rom, folder, not options.console)
        try:
            if options.console:
                print("\n".join(emu.console()))
                return
            emu.run_to(names["finished"])
            count = emu.words(names["words"], 1)[0]
            for block in range(emu.words(names["blocks"], 1)[0]):
                line = emu.words(names["results"] + 256 * block, count)
                print(" ".join(f"{word:08x}" for word in line))
        finally:
            emu.close()
    print("end")


if __name__ == "__main__":
    sys.exit(main())
