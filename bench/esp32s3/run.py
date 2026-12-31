#!/usr/bin/env python3
# Copyright 2026 Hakoniwa Laboratory
# SPDX-License-Identifier: MIT
"""Time calculations and the start of AtomVM on emulators of the ESP32-S3, and print the tables of the README.

The time is the CPU time of the emulator's process. A calculation is timed at two lengths, and the difference is
divided by Athrill's instruction count, so starting and stopping do not count. All emulators must print the same
result. The emulators run in turn, and each round starts with another one.

One process beside them stays busy all the time. esp-emulator sleeps to keep the pace of the chip, and a computer with
nothing else to do lowers its clock then: the same work took up to four times the CPU time.
"""
import argparse
from contextlib import contextmanager
import datetime
import os
from pathlib import Path
import platform
import re
import resource
import shutil
from statistics import median
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
# name, rounds of the short and of the long run. The short one outlasts the characters printed before it.
PROGRAMS = [("tables", 100, 8000), ("chain", 40000, 3300000), ("calls", 100, 9000)]
STARTED = "AtomVM application terminated"
START_CLOCKS = 130000000  # just past the end of hello_world at 240 MHz, for athrill3
FAST = "Athrill, JIT and fast-forward"
JIT = "Athrill, JIT"
INTERPRETER = "Athrill, interpreter"
ATHRILL = (FAST, JIT, INTERPRETER)


def build(args, work, program, rounds):
    """The same flash image for all three emulators."""
    elf = work / "program.elf"
    flash = work / f"{program}-{rounds}.bin"
    subprocess.run([args.cc, "-O2", "-ffreestanding", "-nostdlib", "-fno-builtin", "-mlongcalls",
                    "-mtext-section-literals", "-Wall", f"-DPROGRAM={program}", f"-DROUNDS={rounds}U",
                    "-static", "-Wl,--build-id=none", "-T", HERE / "link.ld", HERE / "start.S",
                    HERE / "kernels.c", "-o", elf, "-lgcc"], cwd=work, check=True)
    subprocess.run([sys.executable, ROOT / "tools/esp32s3_image.py", elf, flash], check=True)
    return flash


@contextmanager
def busy_neighbour():
    process = subprocess.Popen([sys.executable, "-c", "while True: pass"])
    try:
        yield
    finally:
        process.kill()
        process.wait()


def cpu_time():
    usage = resource.getrusage(resource.RUSAGE_CHILDREN)
    return usage.ru_utime + usage.ru_stime


def run(name, command, work, until, skip=True):
    """Only this child is reaped between the two readings. A timeout kills and reaps it too."""
    before = cpu_time()
    try:
        result = subprocess.run(command, cwd=work, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=120)
    except subprocess.TimeoutExpired:
        sys.exit(f"{name} took more than 120 seconds waiting for {until}")
    seconds = cpu_time() - before
    text = result.stdout.decode("latin-1").replace("\r", "")
    # athrill3 exits with status 1 at its clock limit. The other two stop at the marker.
    if name in ATHRILL:
        stopped = result.returncode == 1 and "EXIT for timeout(" in text
        for setting, wanted, sign in (("tick skipping", skip, "device tick skipping on"),
                                      ("fast-forward", name == FAST, "POLL FAST FORWARD loops=")):
            if wanted != (sign in text):
                sys.exit(f"{name}: {setting} is {'off' if wanted else 'on'}. Build athrill3 as in the benchmark README.")
    else:
        stopped = result.returncode == 0
    if not stopped or "ESP-ROM:esp32s3" not in text or until not in text:
        sys.exit(f"{name}: expected {until}, exit status {result.returncode}\n{text[-2000:]}")
    return seconds, text


def emulators(args, work):
    """name -> function (flash image, clocks, text at the end, report) -> command"""
    def athrill(jit, poll=0, skip=1):
        def command(flash, clocks, until, report):
            config = work / "device_config.txt"
            config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {os.path.relpath(args.board, work)}\n"
                              f"DEVICE_CONFIG_FLASH_main {os.path.relpath(flash, work)}\n"
                              "DEVICE_CPU_FREQ 240\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n"
                              f"DEVICE_CONFIG_XTENSA_JIT {jit}\nDEVICE_CONFIG_DEVICE_TICK_SKIP {skip}\n"
                              f"DEVICE_CONFIG_POLL_FAST_FORWARD {poll}\n"
                              f"DEVICE_CONFIG_XTENSA_JIT_REPORT {int(report)}\n")
            return [args.athrill, "-c2", "-m", ROOT / "test/board/memory.txt", "-d", config, f"-t{clocks}", rom]
        return command

    rom = work / "rom.elf"
    subprocess.run([sys.executable, ROOT / "tools/esp32s3_rom.py", args.rom, rom], check=True,
                   stdout=subprocess.DEVNULL)
    settings = work / "esp-emu.json"
    settings.write_text('{"autoupdate": false}\n')
    found = {FAST: athrill(1, 1), JIT: athrill(1), INTERPRETER: athrill(0)}
    all_ticks = {FAST: athrill(1, 1, 0), JIT: athrill(1, 0, 0), INTERPRETER: athrill(0, 0, 0)}
    if args.esp_emu:
        found["esp-emulator"] = lambda flash, clocks, until, report: [
            args.esp_emu, "--config", settings, "--chip", "esp32s3", "--rom", args.rom, "--firmware", flash,
            "--console", "uart0", "--log-color", "never", "--timeout", "120s", "--exit-on", until]
    if args.esp32sim:
        found["esp32sim"] = lambda flash, clocks, until, report: [
            args.esp32sim, "--chip", "s3", "--boot", "rom", "--rom", args.rom, "--flash-image", flash,
            "--console", "uart0", "--no-dump", "--max-seconds", "60", "--timeout", "120s", "--exit-on", until]
    return found, all_ticks


def check_jit(name, text):
    report = re.search(r"XTENSA JIT: (\d+) blocks, (\d+) native", text)
    if name in (FAST, JIT) and (not report or not all(map(int, report.groups()))):
        sys.exit(f"{name}: no native instructions in the report. Was athrill3 built with the JIT?")
    if name == INTERPRETER and report:
        sys.exit("Athrill, interpreter: the JIT is on")


def check_result(answers, name, key, text):
    found = re.findall(r"^S3 clocks ([0-9a-f]{8}) result ([0-9a-f]{8})\nDONE\n", text, re.M)
    if len(found) != 1:
        sys.exit(f"{name}, {key}: expected one result followed by DONE\n{text[-2000:]}")
    clocks, result = found[0]
    answer = int(clocks, 16), result
    if answers.setdefault((name, *key), answer) != answer:
        sys.exit(f"{name}, {key}: clocks or result changed between rounds")
    reference = answers[(FAST, *key)]
    if result != reference[1] or (name in ATHRILL and answer != reference):
        sys.exit(f"{name}, {key}: {answer} differs from {FAST} {reference}")


def git(directory):
    result = subprocess.run(["git", "-C", directory, "describe", "--always", "--dirty", "--abbrev=7", "--exclude", "*"], capture_output=True, text=True)
    return result.stdout.strip() or "unknown"


def host():
    if sys.platform == "darwin":
        chip = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], capture_output=True, text=True).stdout.strip()
        return f"{chip or platform.machine()}, macOS {platform.mac_ver()[0]}"
    chip = re.search(r"model name\s*: (.*)", Path("/proc/cpuinfo").read_text())
    return f"{chip[1] if chip else platform.machine()}, {platform.freedesktop_os_release()['PRETTY_NAME']}"


def table(title, unit, rows, names, digits):
    print(f"\n| {title} | " + " | ".join(names) + " |\n| --- |" + " ---: |" * len(names))
    for row, values in rows:
        best = min(value[0] for value in values) if all(values) else None
        cells = [f"{'**' if v[0] == best else ''}{v[0]:.{digits}f}{'**' if v[0] == best else ''} ({v[1]:.{digits}f})" if v else "" for v in values]
        print(f"| {row} | " + " | ".join(cells) + " |")
    print(f"\n{unit}: median (least)")


def show_results(answers, names):
    print("\n| Program | Rounds | Result (hex) | " + " | ".join(f"{name} clocks" for name in names) + " |")
    print("| --- | ---: | ---: |" + " ---: |" * len(names))
    different = False
    for p, (program, short, long) in enumerate(PROGRAMS):
        for rounds in (short, long):
            clocks = [answers[name, p, rounds][0] for name in names]
            different |= len(set(clocks)) > 1
            result = answers[FAST, p, rounds][1]
            print(f"| {program} | {rounds} | {result} | " + " | ".join(map(str, clocks)) + " |")
    if different:
        print("\nThe emulators count different clocks. All times per instruction use Athrill's count.")
    else:
        print("\nAll emulators counted the same clocks, one per instruction.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--athrill", type=Path, required=True, help="athrill3, built with the JIT, the fast-forward and tick skipping")
    parser.add_argument("--board", type=Path, required=True, help="esp32s3.dtb of athrill-device")
    parser.add_argument("--rom", type=Path, required=True, help="esp32s3_rev0_rom.elf")
    parser.add_argument("--atomvm", type=Path, help="flash image with AtomVM and hello_world")
    parser.add_argument("--esp-emu", type=Path)
    parser.add_argument("--esp32sim", type=Path, help="esp32sim for the S3")
    parser.add_argument("--version", action="append", default=[], metavar="NAME=TEXT", help="for the list of versions")
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--max-load", type=float, default=2.0, help="refuse to start when the load average is above")
    parser.add_argument("--cc", default="xtensa-esp32s3-elf-gcc", help="Espressif's Xtensa GCC or its S3 driver")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    compiler = shutil.which(args.cc)
    if not compiler:
        parser.error(f"cannot find {args.cc}")
    args.cc = Path(compiler).absolute()
    if args.cc.name == "xtensa-esp-elf-gcc":
        args.cc = args.cc.with_name("xtensa-esp32s3-elf-gcc")
        if not args.cc.is_file():
            parser.error(f"cannot find the S3 driver {args.cc}")
    for name in ("athrill", "board", "rom", "atomvm", "esp_emu", "esp32sim"):
        if getattr(args, name):
            setattr(args, name, getattr(args, name).resolve(strict=True))
    before = os.getloadavg()
    if before[0] > args.max_load:
        sys.exit(f"The load average is {before[0]:.1f}. Stop other work first, or see --max-load.")
    with tempfile.TemporaryDirectory(dir=HERE) as directory, busy_neighbour():
        work = Path(directory)
        who, all_ticks = emulators(args, work)
        names = list(who)
        images = {(p, rounds): build(args, work, p, rounds) for p, (_, *lengths) in enumerate(PROGRAMS) for rounds in lengths}
        times, answers = {}, {}
        for turn in range(args.rounds + 1):  # the first one finds the clocks and fills the file cache
            for name in names[turn % len(names):] + names[:turn % len(names)]:
                for key, image in images.items():
                    # Leave time for boot and the UART. WAITI lets athrill3 skip to the next timer.
                    clocks = 1 << 30 if not turn else 9000000 + answers[(FAST, *key)][0]
                    command = who[name](image, clocks, "DONE", not turn)
                    seconds, text = run(name, command, work, "DONE")
                    if not turn:
                        check_jit(name, text)
                    check_result(answers, name, key, text)
                    if turn:
                        times.setdefault((name, *key), []).append(seconds)
                for key, commands in (("start", who), ("start, all ticks", all_ticks)):
                    if not args.atomvm or name not in commands:
                        continue
                    command = commands[name](args.atomvm, START_CLOCKS, STARTED, not turn)
                    seconds, text = run(name, command, work, STARTED, commands is who)
                    if not turn:
                        check_jit(name, text)
                    if not re.search(r"^hello_world\nAtomVM finished with return value: ok\n.*AtomVM application terminated", text, re.M):
                        sys.exit(f"{name}: no successful hello_world\n{text[-2000:]}")
                    if name in ATHRILL:  # the console is the same with every setting
                        console = text[text.index("ESP-ROM"):text.index(STARTED)]
                        if answers.setdefault("start", console) != console:
                            sys.exit(f"{name}, {key}: another console")
                    if turn:
                        times.setdefault((name, key), []).append(seconds)
    after = os.getloadavg()
    rows, lengths = [], []
    for p, (program, short, long) in enumerate(PROGRAMS):
        clocks = answers[FAST, p, long][0] - answers[FAST, p, short][0]
        if clocks <= 0:
            sys.exit(f"{program}: the long run must take more clocks than the short one")
        lengths.append(f"{program} {clocks / 1e6:.0f} M")
        rows.append((program, [[how(b - a for a, b in zip(times[name, p, short], times[name, p, long])) / clocks * 1e9
                                for how in (median, min)] for name in names]))
    rounds = "1 round" if args.rounds == 1 else f"{args.rounds} rounds"
    print(f"{host()}, {datetime.date.today()}, {rounds}, load average {before[0]:.1f} before and {after[0]:.1f} after")
    core = re.search(r"^athrill (\w{7})", (ROOT / "versions.txt").read_text(), re.M)[1]
    print(f"Athrill: athrill {core} (versions.txt), " + ", ".join(f"{d.name} {git(d)}" for d in (ROOT, args.board.parents[2])), *args.version, sep="; ")
    print(subprocess.check_output([args.cc, "--version"], text=True).splitlines()[0])
    show_results(answers, names)
    print("Clocks timed: " + ", ".join(lengths))
    print("Long runs, Athrill JIT CPU seconds: " + ", ".join(
        f"{program} {min(times[JIT, p, long]):.3f}" for p, (program, short, long) in enumerate(PROGRAMS)))
    table("ns per instruction", "CPU time per instruction", rows, names, 2)
    if args.atomvm:
        table("seconds", "CPU time from power on to the end of AtomVM's hello_world",
              [(row, [[how(times[name, key]) for how in (median, min)] if (name, key) in times else None for name in names])
               for row, key in (("AtomVM start", "start"), ("the same, with every tick", "start, all ticks"))], names, 3)


if __name__ == "__main__":
    main()
