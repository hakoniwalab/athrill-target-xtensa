#!/usr/bin/env python3
"""Runs the test programs on athrill3 and compares what they print.

Usage: test/test_programs.py <athrill3> <esp32s3.dtb of athrill-device>

With ATHRILL_TEST_MACHINES=1 also two machines in one process.
"""
import itertools
import os
import pathlib
import re
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
HELLO = TEST / "hello"
EXPECTED = (HELLO / "hello.expected").read_text()
FIRST_INSTRUCTION = bytes.fromhex("21feff31feff420300")

# Athrill's exit status when the time of -t is over
TIMEOUT = 1

# What the first instruction is changed to, and why the simulator then stops
STOPS = (
    ("ffffff31", "does not have the instruction yet", "(ee.vmulas.s8.qacc.ld.ip.qup)"),
    ("42af00420400", "load from an address without memory", "(l8ui)"),
    ("42af00424400", "store to an address without memory", "(s8i)"),
)


PROGRAMS = ("instructions/instructions", "window/window-O2", "window/window-O0",
            "window/interrupts-O2", "window/interrupts-O0",
            "exception/exception", "exception/differences",
            "float/float", "float/rounding", "cores/cores")
TWO_CORES = ("cores/cores", "board/board", "board/core1")

# With the board of athrill-device: the program, its expected output, its memory
BOARD_PROGRAMS = (("interrupts/lines", "interrupts/lines", "board"),
                  ("interrupts/nmi", "interrupts/lines", "board"),
                  ("board/board", "board/board", "board"),
                  ("board/core1", "board/core1", "board"),
                  ("board/clock", "board/clock", "board"),
                  ("board/parts", "board/parts", "board"))


# The board with a memory on I2C
PARTS_BOARD = f"DEVICE_CONFIG_DEVICE_TREE {(TEST / 'board/parts.dtb').as_posix()}\nDEVICE_CPU_FREQ 240\n"

# What athrill3 --test types on the console, 300 characters at once, and waits for: each comes back one higher
LINE = "HAL9" * 75
ANSWER = "IBM:" * 75
TYPED = r"""machine board -c1 -m "{memory}" -d "{config}" "{program}"
limit 1s
wait "S3 ready\n"
send "{line}\n"
wait "{answer}\nS3 end\n"
"""


def run(athrill, arguments, folder):
    done = subprocess.run([athrill, *map(str, arguments)], cwd=folder,
                          capture_output=True, timeout=300)
    # a line of a Windows program ends with CR LF
    return done.returncode, (done.stdout + done.stderr).replace(b"\r\n", b"\n").decode()


def results(text):
    return [line for line in text.splitlines()
            if re.fullmatch(r"([0-9a-f]{8} )*[0-9a-f]{8}|end|S3 .*", line)]


def compared(athrill, folder, board):
    """Programs that print what they worked out: test/build.sh has the expected text."""
    programs = [(program, program, "instructions", "") for program in PROGRAMS]
    programs += [(*names, PARTS_BOARD if names[0] == "board/parts" else board) for names in BOARD_PROGRAMS]
    config = folder / "config.txt"
    for names, more in itertools.product(programs, ("", "DEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n")):
        program, expected, memory, devices = names
        config.write_text(f"{devices}{more}\n")
        cores = "-c2" if program in TWO_CORES else "-c1"
        status, output = run(athrill, [cores, "-m", TEST / memory / "memory.txt", "-d", config,
                                       "-t", 60000000, TEST / f"{program}.elf"], folder)
        lines = results(output)
        expected = (TEST / f"{expected}.expected").read_text().splitlines()
        if lines != expected:
            different = [i for i, pair in enumerate(zip(lines, expected)) if pair[0] != pair[1]]
            fail(f"{program}: {len(lines)} of {len(expected)} lines, "
                 f"different: {different[:10]}", status, output[-600:])
        print(f"{program}: {len(lines) - 1} lines as expected{', time skipped' if more else ''}")


def fail(name, status, output):
    raise SystemExit(f"{name}: exit status {status}\n{output}")


def machines(athrill, folder, options, program, expected):
    """Two of them in one process, each with its own output"""
    arguments = []
    for i in range(2):
        arguments += ["--machine", *options, "--console-log", folder / f"console{i}.txt",
                      TEST / f"{program}.elf"]
    status, output = run(athrill, arguments, folder)
    for i in range(2):  # several machines end with 0
        if status != 0 or (folder / f"console{i}.txt").read_text() != expected:
            fail(f"two machines: {program}", status, output)
    print(f"two machines: {program} as expected")


def console_input(athrill, folder, board):
    config = folder / "config.txt"
    config.write_text(board)
    script = folder / "input.test"
    script.write_text(TYPED.format(line=LINE, answer=ANSWER, config=config.as_posix(),
                                   memory=(TEST / "board/memory.txt").as_posix(),
                                   program=(TEST / "board/input.elf").as_posix()))
    status, output = run(athrill, ["--test", script], folder)
    if status != 0 or "PASS input.test" not in output:
        fail("board/input", status, output)
    print("board/input: the typed characters come back")


def flash(athrill, folder, board):
    """A program with a part in the flash, which resets the chip and core 0"""
    program = TEST / "boot/flash.elf"
    image = folder / "flash.bin"
    subprocess.run([sys.executable, "-B", TEST.parent / "tools/esp32s3_image.py", program, image], check=True)
    config = folder / "config.txt"
    config.write_text(f"{board}DEVICE_CONFIG_FLASH_main {image.as_posix()}\n")
    status, output = run(athrill, ["-c2", "-m", TEST / "board/memory.txt", "-d", config, "-t", 60000000, program], folder)
    if results(output) != (TEST / "boot/flash.expected").read_text().splitlines():
        fail("boot/flash", status, output[-1200:])
    print("boot/flash: as expected")


def main():
    athrill = str(pathlib.Path(sys.argv[1]).resolve())
    board = f"DEVICE_CONFIG_DEVICE_TREE {pathlib.Path(sys.argv[2]).resolve().as_posix()}\nDEVICE_CPU_FREQ 240\n"
    memory = ["-m", HELLO / "memory.txt"]
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        device = folder / "device.txt"
        device.write_text("DEVICE_CONFIG_XTENSA_INSTRUCTIONS 1\n")
        for program in ("hello", "border"):
            status, output = run(athrill, ["-c1", *memory, "-d", device, "-t",
                                           100000, HELLO / f"{program}.elf"], folder)
            if status != TIMEOUT or EXPECTED not in output:
                fail(program, status, output)
            print(f"{program}: as expected")

        status, output = run(athrill, ["-c2", *memory, "-d", device, "-t",
                                       100000, HELLO / "hello.elf"], folder)
        counts = re.findall(r"core \d: (\d+) instructions", output)
        letters = output.count("h") and output.count("X")
        if status != TIMEOUT or len(counts) != 2 or counts[0] != counts[1] or letters < 2:
            fail("two cores", status, output)
        print(f"two cores: {counts[0]} instructions each")

        image = (HELLO / "hello.elf").read_bytes()
        place = image.index(FIRST_INSTRUCTION)
        for code, reason, instruction in STOPS:
            changed = bytearray(image)
            changed[place:place + len(code) // 2] = bytes.fromhex(code)
            (folder / "stop.elf").write_bytes(changed)
            status, output = run(athrill, ["-c1", *memory, "-t", 100000,
                                           "stop.elf"], folder)
            lines = [line for line in output.splitlines()
                     if line.startswith("XTENSA: core 0:")]
            if len(lines) != 1 or reason not in lines[0] or instruction not in lines[0]:
                fail(reason, status, output)
            print(lines[0])

        compared(athrill, folder, board)
        flash(athrill, folder, board)

        if os.environ.get("ATHRILL_TEST_MACHINES"):
            machines(athrill, folder, ["-c1", *memory, "-t", 100000], "hello/hello", EXPECTED)
            device.write_text(board)
            machines(athrill, folder, ["-c2", "-m", TEST / "board/memory.txt", "-d", device, "-t", 60000000],
                     "board/core1", (TEST / "board/core1.expected").read_text())
            console_input(athrill, folder, board)


if __name__ == "__main__":
    main()
