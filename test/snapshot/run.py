#!/usr/bin/env python3
"""Restores test programs at many moments, and compares every file of the next save and what comes on the console.

Usage: test/snapshot/run.py <athrill3> <name in RUNS> <0 or 1: clock skipping> [jit <interpreter>]
       test/snapshot/run.py <athrill3> poll 1 [jit]
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import pathlib
import random
import shutil
import struct
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parents[1]

# The CPU part: src/cpu/xtensa_state.c and src/device/device.c. Offsets of what is looked at or damaged here
AFTER_CORES = 50
LCOUNT, PS, VECBASE = 280, 284, 408
HALT_FLAGS = -4
PS_EXCM = 0x10

# us from a restore to the save that is compared: time for what was lost to be missed. In the stretches it is 1.
LATER = 200

# points: moments anywhere in the run, busy: the same between two times (what the cores of cores/cores share and their
# FPUs), stretches: one moment after another.
#
# At 1 MHz a time of 1 us is one clock, so a save can come behind any instruction. The stretches of board/core1 and
# boot/flash have each reset that the program, the RTC controller and the watchdog ask for; the restores have to meet
# that moment.
RUNS = {
    "poll": dict(machines=[("poll/memw", "board/memory.txt", "snapshot/board.dtb", 240)], end=100),
    "cores": dict(
        machines=[("cores/cores", "instructions/memory.txt", None, 1)], end=30000000, points=40,
        busy=(25400000, 26050000, 60), stretches=[(2000, 150)],
        hits={"exception", "loop", "sleep"}),
    "core1": dict(
        machines=[("board/core1", "board/memory.txt", "snapshot/board.dtb", 1)], end=2990000, points=60,
        stretches=[(117560, 14), (183438, 14), (226425, 14), (2941172, 14)],
        hits={"exception", "sleep", "other core sleeps", "core 1 stopped", "reset of core 1 is due", "system reset"}),
    "reset": dict(
        machines=[("boot/flash", "board/memory.txt", "board/parts.dtb", 1)], end=420000, points=12,
        stretches=[(192303, 4), (320414, 4)], hits={"reset of the chip is due", "reset of core 0 is due"}),
    "lines": dict(
        machines=[("interrupts/lines", "board/memory.txt", "snapshot/board.dtb", 1)], end=20000, points=100,
        stretches=[], hits={"exception"}),
    "clock": dict(
        machines=[("board/clock", "board/memory.txt", "snapshot/board.dtb", 240)], end=40000, points=60,
        stretches=[(400, 20)], hits={"slower clock"}),
    "parts": dict(
        machines=[("board/parts", "board/memory.txt", "board/parts.dtb", 240)], end=10000, points=16,
        stretches=[], hits=set()),
    "two-machines": dict(
        machines=[("board/core1", "board/memory.txt", "snapshot/board.dtb", 1),
                  ("cores/cores", "instructions/memory.txt", None, 1)], end=2990000, points=30,
        stretches=[(183438, 10)], hits={"reset of core 1 is due"}),
}


def look(data, hits):
    size = (len(data) - AFTER_CORES) // 2
    cores = data[:size], data[size:2 * size]
    for core in cores:
        if struct.unpack_from("<I", core, PS)[0] & PS_EXCM:
            hits.add("exception")
        if struct.unpack_from("<I", core, LCOUNT)[0]:
            hits.add("loop")
    sleeps = [core[HALT_FLAGS] for core in cores]
    if sleeps[0]:
        hits.add("sleep")
    if sleeps[1]:
        hits.add("other core sleeps")
    if cores[1][HALT_FLAGS + 1]:
        hits.add("core 1 stopped")
    if struct.unpack_from("<I", data, 2 * size)[0]:
        hits.add("slower clock")
    if data[-3]:
        hits.add("reset of the chip is due")
    if data[-2]:
        hits.add("reset of core 0 is due")
    if data[-1]:
        hits.add("reset of core 1 is due")
    # The watchdog has reset the chip: core 0 is in its first instructions again.
    if struct.unpack_from("<Q", cores[0], size - 12)[0] < 10:
        hits.add("system reset")


def files(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


class Sweep:
    def __init__(self, athrill, name, skip, work, interpreter=None):
        self.athrill = athrill
        self.work = work
        self.plan = RUNS[name]
        self.interpreter = interpreter
        self.configs = []
        for i, (program, _, board, frequency) in enumerate(self.plan["machines"]):
            config = work / f"config{i}.txt"
            tree = f"DEVICE_CONFIG_DEVICE_TREE {(TEST / board).as_posix()}\n" if board else ""
            if program == "boot/flash":
                image = work / "flash.bin"
                subprocess.run([sys.executable, "-B", TEST.parent / "tools/esp32s3_image.py",
                                TEST / f"{program}.elf", image], check=True)
                tree += f"DEVICE_CONFIG_FLASH_main {image.as_posix()}\n"
            jit = "DEVICE_CONFIG_XTENSA_JIT 1\n" if interpreter else ""
            config.write_text(f"{tree}DEVICE_CPU_FREQ {frequency}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK {skip}\n"
                              f"DEVICE_CONFIG_DEVICE_TICK_SKIP {skip}\n{jit}")
            self.configs.append(config)

    def run(self, name, saves, restore=None, executable=None, poll=None):
        """The console of each machine"""
        command = [executable or self.athrill, "--max-delay-usec", "1"]
        if restore:
            command += ["--restore", restore]
        for time, folder in saves:
            # Short names, seen from the working folder: Windows takes 32,767 characters, and there are hundreds.
            command += ["--save", f"{time}us:{folder.name}"]
        logs = []
        for i, (program, memory, _, frequency) in enumerate(self.plan["machines"]):
            logs.append(self.work / f"{name}-{i}.txt")
            command += ["--machine", "-c2", "-m", TEST / memory, "-d", self.configs[i],
                        "-t", (saves[-1][0] + 1) * frequency, "--console-log", logs[-1], TEST / f"{program}.elf"]
        result = subprocess.run([str(part) for part in command], cwd=self.work, capture_output=True)
        if result.returncode:
            raise SystemExit((result.stdout + result.stderr).decode(errors="replace")[-3000:])
        if poll is not None:
            report = b"POLL FAST FORWARD loops="
            if (report in result.stderr) != poll or (poll and report + b"0 " in result.stderr):
                raise SystemExit(f"{name}: unexpected polling report\n{result.stderr[-500:]}")
        return [log.read_bytes() for log in logs]

    def poll(self, jit):
        # At 8 us the CPU is in the 160 MHz wait. The first character comes out after 14 us.
        middle = self.work / "middle"
        reference = self.work / "reference"
        config = self.configs[0]
        base = config.read_text()
        if jit:
            base += "DEVICE_CONFIG_XTENSA_JIT 1\nDEVICE_CONFIG_XTENSA_JIT_AFTER 0\n"
        end = self.plan["end"]
        config.write_text(base + "DEVICE_CONFIG_POLL_FAST_FORWARD 1\n")
        console = self.run("whole", [(8, middle), (end, reference)], poll=True)
        config.write_text(base)
        plain = self.work / "plain"
        last = self.work / "last"
        whole = self.run("plain", [(8, plain), (end, last)], poll=False)
        if self.compare(middle, plain) or self.compare(reference, last) or whole != console:
            raise SystemExit("the saves or console differ with polling off")
        for enabled in (False, True):
            config.write_text(base + f"DEVICE_CONFIG_POLL_FAST_FORWARD {int(enabled)}\n")
            again = self.work / f"again-{enabled}"
            rest = self.run(f"restore-{enabled}", [(end, again)], middle, poll=enabled)
            if rest != console or self.compare(reference, again):
                raise SystemExit(f"restore with polling {enabled} differs")

    def compare(self, expected, restored):
        left, right = files(expected), files(restored)
        return [name for name in sorted(left.keys() | right.keys()) if left.get(name) != right.get(name)]

    def restore(self, moment):
        time, following = moment
        again = self.work / f"again-{time}"
        self.run(f"again-{time}", [(following, again)], self.work / f"at-{time}")
        different = self.compare(self.work / f"at-{following}", again)
        shutil.rmtree(again)
        return [(time, name) for name in different]

    def to_the_end(self, time, whole):
        last = self.plan["end"]
        again = self.work / f"end-{time}"
        rest = self.run(f"end-{time}", [(last, again)], self.work / f"at-{time}")
        different = self.compare(self.work / f"at-{last}", again)
        different += [f"console {i}" for i, pair in enumerate(zip(whole, rest)) if not pair[0].endswith(pair[1])]
        print(f"from {time} us to the end: {[len(text) for text in rest]} of {[len(text) for text in whole]} "
              f"console bytes to come", flush=True)
        return [(time, name) for name in different]

    def refused(self, time):
        """A damaged value is found before the program goes on."""
        for offset, code, value, reason in ((VECBASE, "<I", 1, "misaligned vecbase"),
                                            (PS, "<I", 1 << 19, "ps"),
                                            (-AFTER_CORES, "<I", 1, "a clock of the CPU that cannot be")):
            bad = self.work / "bad"
            shutil.copytree(self.work / f"at-{time}", bad)
            manifest = json.loads((bad / "snapshot.json").read_text())
            part = next(p for p in manifest["machines"][0]["parts"] if p["kind"] == "cpu")
            data = bytearray((bad / part["file"]).read_bytes())
            struct.pack_into(code, data, offset % len(data), value)
            (bad / part["file"]).write_bytes(data)
            part["sha256"] = hashlib.sha256(data).hexdigest()  # else already the file is refused
            (bad / "snapshot.json").write_text(json.dumps(manifest))
            command = [self.athrill, "--max-delay-usec", "1", "--restore", bad]
            for i, (program, memory, _, _) in enumerate(self.plan["machines"]):
                command += ["--machine", "-c2", "-m", TEST / memory, "-d", self.configs[i],
                            "-t", 60000000, TEST / f"{program}.elf"]
            result = subprocess.run([str(part) for part in command], cwd=self.work, capture_output=True)
            if result.returncode == 0 or reason.encode() not in result.stderr:
                raise SystemExit(f"{reason}: not refused\n{result.stderr.decode(errors='replace')[-1000:]}")
            print(f"refused: {reason}", flush=True)
            shutil.rmtree(bad)

    def sweep(self, name):
        end = self.plan["end"]
        picked = random.Random(1).sample(range(1, end - LATER), self.plan["points"])
        start, stop, count = self.plan.get("busy", (0, 0, 0))
        picked += random.Random(2).sample(range(start, stop), count)
        restores = {time: time + LATER for time in picked}
        for start, count in self.plan["stretches"]:
            restores.update((time, time + 1) for time in range(start, start + count))
        moments = sorted({*restores, *restores.values(), end})
        saves = [(time, self.work / f"at-{time}") for time in moments]
        if self.interpreter:
            reference = self.run("interpreter", saves, executable=self.interpreter)
            # Keep only the digests while the JIT makes the same saves.
            expected = {}
            for time, folder in saves:
                expected[time] = {key: hashlib.sha256(data).digest() for key, data in files(folder).items()}
                shutil.rmtree(folder)
        whole = self.run("whole", saves)
        if self.interpreter:
            if whole != reference:
                raise SystemExit("JIT console differs from the interpreter")
            for time, folder in saves:
                actual = {key: hashlib.sha256(data).digest() for key, data in files(folder).items()}
                if actual != expected[time]:
                    raise SystemExit(f"JIT save at {time} differs from the interpreter")
        hits = set()
        for time in moments:
            look((self.work / f"at-{time}/0/cpu.bin").read_bytes(), hits)
        with ThreadPoolExecutor(2) as pool:
            different = sum(pool.map(self.restore, sorted(restores.items())), [])
        for time in sorted(picked)[::max(1, len(picked) // 3)]:
            different += self.to_the_end(time, whole)
        self.refused(moments[0])
        print(f"{name}: {len(restores)} restores, {len(different)} differences, met: {', '.join(sorted(hits))}")
        if different or not self.plan["hits"] <= hits:
            raise SystemExit(f"different: {different[:10]}, not met: {self.plan['hits'] - hits}")


def main():
    athrill, name, skip = str(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2], sys.argv[3]
    with tempfile.TemporaryDirectory(dir=pathlib.Path.cwd()) as folder:
        if name == "poll":
            Sweep(athrill, name, skip, pathlib.Path(folder)).poll("jit" in sys.argv[4:])
            return
        interpreter = pathlib.Path(sys.argv[5]).resolve() if sys.argv[4:5] == ["jit"] else None
        Sweep(athrill, name, skip, pathlib.Path(folder), interpreter).sweep(name)


if __name__ == "__main__":
    main()
