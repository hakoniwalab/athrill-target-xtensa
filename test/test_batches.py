#!/usr/bin/env python3
"""Runs the test programs with a look at the devices in every clock, and with many clocks between two looks.

Usage: test/test_batches.py <athrill3> <esp32s3.dtb of athrill-device>

Where only one core runs, the console, the clocks and the number of instructions have to be the same.
"""
import pathlib
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
# Two running cores may see each other's memory a little later: their numbers of instructions differ.
BOTH_CORES = {("board.elf", 2), ("core1.elf", 2)}


def run(athrill, board, program, cores, batch, skip, folder):
    config = folder / "config.txt"
    config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 240\n"
                      f"DEBUG_FUNC_ENABLE_SKIP_CLOCK {skip}\nDEBUG_FUNC_MAX_BATCH_CLOCKS {batch}\n"
                      "DEVICE_CONFIG_XTENSA_INSTRUCTIONS 1\n")
    result = subprocess.run([athrill, f"-c{cores}", "-m", TEST / "board/memory.txt", "-d", config, "-t", "20000000",
                             program], capture_output=True)
    # A skip may go past the end, and a load that waits for the other core is reported twice.
    lines = [line for line in result.stdout.splitlines() if b"EXIT for" not in line and b"search_region" not in line]
    return result.returncode, lines


def main():
    athrill, board = (pathlib.Path(name).resolve() for name in sys.argv[1:3])
    different = 0
    count = 0
    with tempfile.TemporaryDirectory() as name:
        for program in sorted(TEST.glob("*/*.elf")):
            for cores in (1, 2):
                if (program.name, cores) in BOTH_CORES:
                    continue
                expected = run(athrill, board, program, cores, 1, 0, pathlib.Path(name))
                for batch, skip in ((1, 1), (7, 0), (1024, 0), (1024, 1)):
                    count += 1
                    if run(athrill, board, program, cores, batch, skip, pathlib.Path(name)) != expected:
                        different += 1
                        print(f"{program.name} -c{cores}: {batch} clocks, skip {skip}: not the same")
    print(f"{count} runs, {different} differences")
    return 1 if different or count == 0 else 0


if __name__ == "__main__":
    sys.exit(main())
