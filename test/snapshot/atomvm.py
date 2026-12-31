#!/usr/bin/env python3
"""Restores AtomVM at ten moments, and compares every file of the next save and what comes on the console.

Usage: test/snapshot/atomvm.py <athrill3> <esp32s3.dtb of athrill-device> <esp32s3_rev0_rom.elf>
           <AtomVM with hello_world.avm> <0 or 1: clock skipping>
"""
import pathlib
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parents[1]
# ms: the mask ROM, the bootloader, the start of ESP-IDF on both cores, AtomVM
TIMES = [5, 60, 150, 250, 330, 400, 450, 480, 500, 515, 530]
END = TIMES[-1] + 60
DONE = b"AtomVM finished with return value: ok"
CLOCKS_PER_MS = 240000


def files(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


def compare(athrill, board, rom, flash, skip, times, end, done, coming):
    """Saves at all times but the last, and restores each. done is in the console at the end, coming in each rest."""
    athrill, board, rom, flash = (pathlib.Path(name).resolve() for name in (athrill, board, rom, flash))
    with tempfile.TemporaryDirectory(dir=pathlib.Path.cwd()) as name:
        work = pathlib.Path(name)
        subprocess.run([sys.executable, "-B", TEST.parent / "tools/esp32s3_rom.py", rom, work / "rom.elf"], check=True)
        config = work / "config.txt"
        config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 240\n"
                          f"DEVICE_CONFIG_FLASH_main {flash.as_posix()}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK {skip}\n")

        def run(log, saves, restore=None):
            command = [athrill, "--max-delay-usec", "1000"]
            if restore:
                command += ["--restore", restore]
            for time, folder in saves:
                command += ["--save", f"{time}ms:{folder}"]
            command += ["--machine", "-c2", "-m", TEST / "board/memory.txt", "-d", config,
                        "-t", end * CLOCKS_PER_MS, "--console-log", log, work / "rom.elf"]
            result = subprocess.run([str(part) for part in command], cwd=work, capture_output=True)
            if result.returncode:
                raise SystemExit((result.stdout + result.stderr).decode(errors="replace")[-3000:])
            return log.read_bytes()

        whole = run(work / "whole.txt", [(time, work / f"at-{time}") for time in times])
        if done not in whole:
            raise SystemExit(f"{done.decode()} is not in the console\n{whole.decode(errors='replace')}")
        failures = 0
        for time, following in zip(times, times[1:]):
            again = work / f"again-{following}"
            rest = run(work / f"rest-{time}.txt", [(following, again)], work / f"at-{time}")
            expected, restored = files(work / f"at-{following}"), files(again)
            different = [name for name in sorted(expected.keys() | restored.keys())
                         if expected.get(name) != restored.get(name)]
            # The program has to be under way: its result is still to come.
            good = not different and whole.endswith(rest) and coming in rest
            failures += not good
            print(f"from {time} ms to {following} ms: {len(different)} differences {different[:5]}, {len(rest)} of "
                  f"{len(whole)} console bytes to come: {'same' if good else 'FAILED'}", flush=True)
    return failures


def main():
    raise SystemExit(compare(*sys.argv[1:], TIMES, END, DONE, b"hello_world") != 0)


if __name__ == "__main__":
    main()
