"""Check the ESP32-S3 companion ROM and its ELF against the guest's own calls."""
import itertools
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PROGRAM = HERE / "bluetooth.elf"
EXPECTED = (HERE / "bluetooth.expected").read_bytes()
MEMORY = HERE.parent / "board/memory.txt"
ELF = "DEVICE_CONFIG_ESP32_BLUETOOTH_ELF"
INIT = b"esp_bt_controller_init"
JIT = "DEVICE_CONFIG_XTENSA_JIT 1\nDEVICE_CONFIG_XTENSA_JIT_AFTER 1\n"
POLL = "DEVICE_CONFIG_POLL_FAST_FORWARD 1\n"


def configure(config, board, elf, settings):
    config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 40\n"
                      "DEVICE_CONFIG_DEVICE_TICK_SKIP 1\nDEVICE_CONFIG_XTENSA_INSTRUCTIONS 1\n"
                      + (f"{ELF} {elf.as_posix()}\n" if elf else "") + settings)


def run(athrill, work, elf, settings="", program=PROGRAM, board=HERE / "board.dtb", options=()):
    config = work / "config.txt"
    configure(config, board, elf, settings)
    args = [athrill, *options, "-c1", "-m", MEMORY, "-d", config, "-t", "4000000", program]
    result = subprocess.run(args, cwd=work, capture_output=True, timeout=30)
    return result.returncode, (result.stdout + result.stderr).replace(b"\r\n", b"\n")


def check(condition, output):
    if not condition:
        raise SystemExit(output[-2000:].decode(errors="replace"))


def compare(athrill, work, modes, program):
    expected = program.with_suffix(".expected").read_bytes()
    counts = set()
    for jit, poll, batch in itertools.product(["", JIT] if "jit" in modes else [""],
                                               ["", POLL] if "poll" in modes else [""], [1, 1024]):
        settings = jit + poll + f"DEBUG_FUNC_MAX_BATCH_CLOCKS {batch}\n"
        status, output = run(athrill, work, program, settings, program=program)
        check(status == 1 and expected in output and b"EXIT for timeout(4000000)" in output, output)
        if poll and batch > 1:
            check(re.search(rb"POLL FAST FORWARD loops=[1-9]", output), output)
        counts.add(re.search(rb"core 0: (\d+) instructions", output).group(1))
    check(len(counts) == 1, repr(counts).encode())
    print(f"{program.stem} has the same console, clocks and instruction count in all modes")


def variants(athrill, work, disabled, modes):
    data = PROGRAM.read_bytes()
    start, = struct.unpack_from("<I", data, 32)
    size, count = struct.unpack_from("<HH", data, 46)
    sections = [start + i * size for i in range(count)]
    table = next(p for p in sections if struct.unpack_from("<I", data, p + 4)[0] == 2)
    offset, length, link = struct.unpack_from("<III", data, table + 16)
    strings, = struct.unpack_from("<I", data, sections[link] + 16)
    for pos in range(offset, offset + length, 16):
        name, address, _, _, _, index = struct.unpack_from("<IIIBBH", data, pos)
        if data.startswith(INIT + b"\0", strings + name):
            break
    else:
        raise SystemExit("no init in test program")
    text = sections[index]
    base, code = struct.unpack_from("<II", data, text + 12)
    first = code + address - base
    elf = work / "symbols.elf"
    for settings in ["", JIT] if "jit" in modes else [""]:
        # Change a byte beyond the first instruction, in the ELF alone.
        changed = bytearray(data)
        changed[first + 12] ^= 1
        elf.write_bytes(changed)
        _, output = run(athrill, work, elf, settings)
        check(b"S3 not redirected: " + INIT in output, output)

        # As with objcopy --only-keep-debug, the code has no file bytes.
        # A segment with no file bytes may still have a page-aligned offset.
        symbols = bytearray(data)
        struct.pack_into("<I", symbols, text + 4, 8)  # SHT_NOBITS
        ph, = struct.unpack_from("<I", data, 28)
        ph_size, ph_count = struct.unpack_from("<HH", data, 42)
        for i in range(ph_count):
            struct.pack_into("<I", symbols, ph + i * ph_size + 4, 0x10000)
            struct.pack_into("<I", symbols, ph + i * ph_size + 16, 0)
        elf.write_bytes(symbols)
        _, output = run(athrill, work, elf, settings)
        check(EXPECTED in output and output.count(b"has no code: cannot check that it belongs to the program") == 1,
              output)
        # A jump to itself in place of ENTRY cannot be redirected.
        changed = bytearray(data)
        changed[first:first + 3] = bytes.fromhex("06ffff")
        program = work / "other.elf"
        program.write_bytes(changed)
        _, output = run(athrill, work, elf, settings, program=program)
        check(b"EXIT for timeout" in output and b"S3 enabled" not in output, output)

    _, output = run(athrill, work, None)
    check(b"S3 not redirected: esp_bt_controller_get_status" in output, output)
    _, output = run(athrill, work, PROGRAM, board=disabled)
    check(b"needs athrill,esp32-vhci enabled" in output, output)
    for name in (INIT, b"xTaskCreatePinnedToCore", b"vTaskDelete", b"vTaskDelay"):
        elf.write_bytes(data.replace(name + b"\0", b"_" * len(name) + b"\0"))
        _, output = run(athrill, work, elf)
        check(b"missing " + name in output, output)
    for pos in (32, table + 16, text + 16, sections[link] + 16, offset + 16):
        damaged = bytearray(data)
        struct.pack_into("<I", damaged, pos, 0xfffffff0)
        elf.write_bytes(damaged)
        _, output = run(athrill, work, elf)
        check(b"cannot use" in output and b"EXIT for timeout" not in output, output)
    for damaged in (data[:20], data[:table + 4] + bytes(4) + data[table + 8:]):
        elf.write_bytes(damaged)
        _, output = run(athrill, work, elf)
        check(b"cannot use" in output, output)
    print("Checked code, symbols alone, the disabled board and damaged ELFs")


def files(folder):
    return {p.relative_to(folder): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


def snapshot(athrill, work, modes):
    # At 40 MHz these cuts are in TX, RX, a callback's TX and the second RX.
    settings = JIT if "jit" in modes else ""
    elf = work / "symbols.elf"
    elf.write_bytes(PROGRAM.read_bytes())
    options = ["--max-delay-usec", "1"]
    machine = ["--machine", "--console-log", "console.txt"]
    moments = (44, 51, 56, 58)
    saves = [arg for time in moments for arg in ("--save", f"{time}us:at-{time}")]
    status, output = run(athrill, work, elf, settings, options=options + saves + ["--save", "95000us:end"] + machine)
    check(status == 0 and (work / "console.txt").read_bytes() == EXPECTED, output)

    final = files(work / "end")
    for time in moments:
        saved = work / f"at-{time}"
        manifest = json.loads((saved / "snapshot.json").read_text())
        part = next(p for p in manifest["machines"][0]["parts"] if p["type"] == "athrill,esp32-vhci")
        state = (saved / part["file"]).read_bytes()
        remaining, = struct.unpack_from("<I", state, 5)
        used, = struct.unpack_from("<I", state, 33)
        check(remaining or used, f"no partial packet at {time} us".encode())
        restore = options + ["--restore", saved, "--save", f"95000us:again-{time}"] + machine
        status, output = run(athrill, work, elf, settings, options=restore)
        check(status == 0 and files(work / f"again-{time}") == final, output)
        check(EXPECTED.endswith((work / "console.txt").read_bytes()), output)

    # The same name and addresses, but different file contents.
    elf.write_bytes(PROGRAM.read_bytes() + b"\0")
    for changed in (elf, None):
        status, output = run(athrill, work, changed, settings, options=options + ["--restore", saved] + machine)
        check(status != 0 and b"BLUETOOTH_ELF" in output, output)
    print("Restored partial packets in both directions and refused a different or absent ELF")


def main():
    athrill, disabled = (Path(path).resolve() for path in sys.argv[1:3])
    modes = sys.argv[3:]
    with tempfile.TemporaryDirectory() as name:
        work = Path(name)
        compare(athrill, work, modes, PROGRAM)
        compare(athrill, work, modes, HERE / "restart.elf")
        variants(athrill, work, disabled, modes)
        if "snapshot" in modes:
            snapshot(athrill, work, modes)


if __name__ == "__main__":
    main()
