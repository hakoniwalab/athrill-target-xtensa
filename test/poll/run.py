#!/usr/bin/env python3
"""Compare the same schedule with and without counting whole turns of a wait."""
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
MEMORY = HERE.parent / "board/memory.txt"
ONE = ("fifo", "memw", "mask", "memory", "short", "limit", "store", "live", "timer", "uart")
TWO = ("sleep", "write", "both")
REPORT = rb"POLL FAST FORWARD loops=(\d+) clocks=(\d+)\r?\n"


def run(athrill, board, folder, name, cores, batch, jit, poll, parallel=False):
    config = folder / "config.txt"
    config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board.as_posix()}\nDEVICE_CPU_FREQ 240\n"
                      f"DEBUG_FUNC_MAX_BATCH_CLOCKS {batch}\nDEVICE_CONFIG_XTENSA_INSTRUCTIONS 1\n"
                      f"DEVICE_CONFIG_POLL_FAST_FORWARD {int(poll)}\nDEBUG_FUNC_PARALLEL_CORES {int(parallel)}\n"
                      f"DEVICE_CONFIG_XTENSA_JIT {int(jit)}\nDEVICE_CONFIG_XTENSA_JIT_AFTER 0\n")
    end = 400000 if name == "fifo" else 30000
    result = subprocess.run([athrill, f"-c{cores}", "-m", MEMORY, "-d", config, "-t", str(end), HERE / f"{name}.elf"],
                            cwd=folder, capture_output=True, timeout=30)
    output = result.stdout.replace(b"\r\n", b"\n")
    label = f"{name} -c{cores} batch={batch} jit={jit} poll={poll} parallel={parallel}"
    # The firmware prints the flag it saw and the cycles it waited, in hex.
    prefix = {"fifo": b"S" + b"." * 128, "uart": b"S3"}.get(name, b"S")
    flag = b"1" if name in ("limit", "write", "timer", "uart") else b"0"
    if (result.returncode != 1 or f"EXIT for timeout({end}).".encode() not in output
            or not re.search(b"\n" + re.escape(prefix + flag) + rb"[0-9a-f]{4}\n", output)
            or len(re.findall(rb"XTENSA: core \d+: \d+ instructions", output)) != cores):
        raise SystemExit(f"{label}: {output[-600:]} {result.stderr[-600:]}")
    reports = re.findall(REPORT, result.stderr)
    if len(reports) != int(poll and not parallel):
        raise SystemExit(f"{label}: {reports}")
    if parallel and b"not used with DEBUG_FUNC_PARALLEL_CORES 1" not in result.stderr:
        raise SystemExit(f"{label}: missing warning")
    if reports:
        loops, clocks = map(int, reports[0])
        # Seven clocks fit a first turn and another only for the two-instruction loop.
        counted = name == "short" or (batch == 1024 and name not in ("limit", "store", "live", "write"))
        if (loops > 0) != counted or (clocks > 0) != counted:
            raise SystemExit(f"{label}: loops={loops} clocks={clocks}")
        if name == "both" and clocks >= batch:
            raise SystemExit(f"{label}: counted past the other core's turn")
    return output


def main():
    athrill, board = (pathlib.Path(arg).resolve() for arg in sys.argv[1:3])
    with tempfile.TemporaryDirectory() as work:
        folder = pathlib.Path(work)
        for name in ONE + TWO:
            for cores in ((1, 2) if name in ONE else (2,)):
                for batch in (1024, 7):
                    args = (athrill, board, folder, name, cores, batch)
                    expected = run(*args, False, False)
                    for jit in ([False, True] if "jit" in sys.argv[3:] else [False]):
                        for poll in (False, True):
                            if not (jit or poll):
                                continue
                            actual = run(*args, jit, poll)
                            if actual != expected:
                                raise SystemExit(f"{name} -c{cores} batch={batch} jit={jit} poll={poll}\n"
                                                 f"expected {expected[-500:]}\nactual {actual[-500:]}")
        run(athrill, board, folder, "short", 2, 1024, False, True, parallel=True)


if __name__ == "__main__":
    main()
