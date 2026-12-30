#!/usr/bin/env python3
"""Lets Espressif's mask ROM load a program from the flash, and compares the console.

Usage: test/test_boot.py <athrill3> <esp32s3.dtb of athrill-device> <esp32s3_rev0_rom.elf> [<AtomVM with hello_world.avm>]
"""
import pathlib
import subprocess
import sys
import tempfile

from test_programs import TEST, fail, run

TOOLS = TEST.parent / "tools"
BEGIN = "ESP-ROM:"
ATOMVM = ("cpu freq: 160000000 Hz", "\nhello_world\n", "\nAtomVM finished with return value: ok\n",
          "AtomVM application terminated.")


def console(output):
    """What the program and the ROM print, without the lines of athrill3 around it"""
    text = output[output.index(BEGIN):] if BEGIN in output else ""
    return text.replace("\r", "").split("EXIT for timeout")[0]


def main():
    athrill = str(pathlib.Path(sys.argv[1]).resolve())
    board, rom = (pathlib.Path(name).resolve() for name in sys.argv[2:4])
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        subprocess.run([sys.executable, "-B", TOOLS / "esp32s3_rom.py", rom, folder / "rom.elf"], check=True)
        subprocess.run([sys.executable, "-B", TOOLS / "esp32s3_image.py", TEST / "boot/boot.elf",
                        folder / "flash.bin"], check=True)

        def boot(flash, clocks):
            config = folder / "config.txt"
            config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 240\n{flash}\n")
            return run(athrill, ["-c2", "-m", TEST / "board/memory.txt", "-d", config,
                                 "-t", clocks, folder / "rom.elf"], folder)

        status, output = boot(f"DEVICE_CONFIG_FLASH_main {(folder / 'flash.bin').as_posix()}", 60000000)
        if console(output) != (TEST / "boot/boot.expected").read_text():
            fail("boot", status, output[-3000:])
        print("boot: the ROM loads the program three times, as expected")

        # Nothing to load: the ROM tries again and again, until the watchdog of the first timer group resets the chip.
        status, output = boot("", 300000000)
        text = console(output)
        if "invalid header: 0xffffffff\n" not in text or "\nrst:0x7 (TG0WDT_SYS_RST),boot:" not in text:
            fail("empty flash", status, output[-3000:])
        print("empty flash: the watchdog resets the chip")

        if len(sys.argv) > 4:
            image = pathlib.Path(sys.argv[4]).resolve()
            for more in ("", "DEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n"):
                status, output = boot(f"DEVICE_CONFIG_FLASH_main {image.as_posix()}\n{more}", 180000000)
                places = [console(output).find(line) for line in ATOMVM]
                if -1 in places or places != sorted(places) or console(output).count(BEGIN) != 1:
                    fail("AtomVM", status, output[-6000:])
            print("AtomVM: runs hello_world to its end")


if __name__ == "__main__":
    main()
