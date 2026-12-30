#!/usr/bin/env python3
"""AtomVM uses the Wi-Fi of the ESP32-S3: with the access point and the computer behind it of the model.

Usage: test/wifi/wifi.py <athrill3> <esp32s3-wifi.dtb of athrill-device> <esp32s3_rev0_rom.elf>
           <flash image with AtomVM> <run, other-name, password, or snapshot-0 to snapshot-7>

run: it joins, gets an address, and gets its data back, the same in each run, with and without clock skipping.
other-name, password: it does not join, and with a password the simulator says to take the password out.
snapshot: restored at two of the sixteen moments of all that, it goes on as if nothing had happened.

The three programs are wifi.erl for the network of the model, for another name and with a password. They are those of
athrill-target-riscv, where test/esp32c3/build-wifi.sh makes them.
"""
from concurrent.futures import ThreadPoolExecutor
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
TEST = HERE.parent
sys.path.append(str(TEST / "snapshot"))
import atomvm  # noqa: E402

PROGRAM = 0x210000
LINES = (b"joined", b"{address,{192,168,77,2}}", b"udp_done", b"tcp_done", atomvm.DONE)
ADVICE = b"The network has no password"
END = 10000
# ms: from before the search for the network to the end of the TCP connection
TIMES = [700, 1200, 1279, 1281, 1283, 1285, 1287, 1300, 1339, 1800, 2310, 2360, 3000, 3900, 4100, 5200, 6000]


def main():
    athrill, board, rom, image = (pathlib.Path(name).resolve() for name in sys.argv[1:5])
    with tempfile.TemporaryDirectory(dir=pathlib.Path.cwd()) as name:
        work = pathlib.Path(name)
        subprocess.run([sys.executable, "-B", TEST.parent / "tools/esp32s3_rom.py", rom, work / "rom.elf"], check=True)

        def program(name):
            flash = work / f"{name}.bin"
            flash.write_bytes(image.read_bytes()[:PROGRAM].ljust(PROGRAM, b"\xff") + (HERE / f"{name}.avm").read_bytes())
            return flash

        def console(flash, skip, number=0):
            """What the program prints, without the lines of athrill3 around it, and the simulator's messages."""
            config = work / f"{number}.txt"
            config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 240\n"
                              f"DEVICE_CONFIG_FLASH_main {flash.as_posix()}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK {skip}\n")
            result = subprocess.run([str(part) for part in (
                athrill, "-c2", "-m", TEST / "board/memory.txt", "-d", config, "-t", END * atomvm.CLOCKS_PER_MS,
                work / "rom.elf")], cwd=work, stdin=subprocess.DEVNULL, capture_output=True)
            return result.stdout.partition(b"AtomVM init.")[2].partition(b"EXIT for timeout")[0], result.stderr

        flash, what = program("wifi"), sys.argv[5]
        if what.startswith("snapshot-"):
            first = 2 * int(what[9:])
            assert len(TIMES) == 17, "CMakeLists.txt has eight parts"
            raise SystemExit(atomvm.compare(athrill, board, rom, flash, 1, TIMES[first:first + 3], END, b"tcp_done",
                                            b"tcp_done") != 0)
        if what != "run":
            printed, messages = console(program(f"wifi-{what}"), 1)
            lines = printed.splitlines()
            stayed = b"not_joined" in lines and b"joined" not in lines
            advice = messages.count(ADVICE)
            print(f"{what}: {'does not join' if stayed else 'FAILED'}, told to take the password out: {advice}")
            raise SystemExit(not (stayed and advice == (what == "password")))
        with ThreadPoolExecutor() as pool:  # at the same time: they have nothing to do with each other
            runs = list(pool.map(lambda run: console(flash, run[1], run[0]), enumerate((1, 1, 0))))
        text = [printed for printed, _ in runs]
        lines = text[0].splitlines()
        found = [line in lines for line in LINES]
        print(f"joined, address, UDP, TCP, end: {found}")
        print(f"the same again: {text[1] == text[0]}, without clock skipping: {text[2] == text[0]}")
        good = all(found) and text[0] == text[1] == text[2] and ADVICE not in runs[0][1]
        if not good:
            print((text[0] + runs[0][1]).decode(errors="replace")[-3000:])
    raise SystemExit(not good)


if __name__ == "__main__":
    main()
