#!/usr/bin/env python3
"""Runs the test programs on athrill3 and compares what they print.

Usage: test/test_programs.py <athrill3>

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
TWO_CORES = ("cores/cores",)


def run(athrill, arguments, folder):
    done = subprocess.run([athrill, *map(str, arguments)], cwd=folder,
                          capture_output=True, timeout=300)
    # a line of a Windows program ends with CR LF
    return done.returncode, (done.stdout + done.stderr).replace(b"\r\n", b"\n").decode()


def compared(athrill, folder):
    """Programs that print what they worked out: test/build.sh has the expected text."""
    memory = TEST / "instructions" / "memory.txt"
    skip = folder / "skip.txt"
    skip.write_text("DEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n")
    for program, more in itertools.product(PROGRAMS, ([], ["-d", skip])):
        cores = "-c2" if program in TWO_CORES else "-c1"
        status, output = run(athrill, [cores, "-m", memory, *more, "-t", 60000000,
                                       TEST / f"{program}.elf"], folder)
        lines = [line for line in output.splitlines()
                 if re.fullmatch(r"([0-9a-f]{8} )*[0-9a-f]{8}|end", line)]
        expected = (TEST / f"{program}.expected").read_text().splitlines()
        if lines != expected:
            different = [i for i, pair in enumerate(zip(lines, expected)) if pair[0] != pair[1]]
            fail(f"{program}: {len(lines)} of {len(expected)} lines, "
                 f"different: {different[:10]}", status, output[-600:])
        print(f"{program}: {len(lines) - 1} lines as expected{', time skipped' if more else ''}")


def fail(name, status, output):
    raise SystemExit(f"{name}: exit status {status}\n{output}")


def main():
    athrill = str(pathlib.Path(sys.argv[1]).resolve())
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

        compared(athrill, folder)

        if os.environ.get("ATHRILL_TEST_MACHINES"):
            arguments = []
            for i in range(2):
                arguments += ["--machine", "-c1", *memory, "-t", 100000,
                              "--console-log", folder / f"console{i}.txt",
                              HELLO / "hello.elf"]
            status, output = run(athrill, arguments, folder)
            for i in range(2):  # several machines end with 0
                if status != 0 or (folder / f"console{i}.txt").read_text() != EXPECTED:
                    fail("two machines", status, output)
            print("two machines: as expected")


if __name__ == "__main__":
    main()
