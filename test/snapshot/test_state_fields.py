#!/usr/bin/env python3
"""The check of the state's members finds one that is no longer saved. The arguments are the command of the check."""
import pathlib
import shutil
import subprocess
import sys
import tempfile

REMOVED = (("xtensa_state.c", "ATHRILL_STATE_U32(io, reg, lcount, ALL_BITS);", "CpuRegisterType.lcount"),
           ("xtensa_state.c", "ATHRILL_STATE_BOOL(io, core, was_halt);", "TargetCoreType.was_halt"),
           ("device.c", "ATHRILL_STATE_BOOL(io, device, reset_core[i]);", "XtensaDeviceState.reset_core"))


def main():
    if not shutil.which("clang"):
        sys.exit(77)
    with tempfile.TemporaryDirectory() as folder:
        for name, line, member in REMOVED:
            command = sys.argv[1:]
            place = next(i for i, part in enumerate(command) if part.endswith(f"/src/cpu/{name}")
                         or part.endswith(f"/src/device/{name}"))
            source = pathlib.Path(command[place]).read_text()
            if line not in source:
                raise SystemExit(f"{name} does not have: {line}")
            changed = pathlib.Path(folder) / name
            changed.write_text(source.replace(line, ""))
            command[place] = str(changed)
            result = subprocess.run([sys.executable, "-B", *command], capture_output=True, text=True)
            if result.returncode != 1 or f"{name}: {member} is missing" not in result.stderr:
                raise SystemExit(f"{member}: not found missing\n{result.stderr}")
            print(f"found: {member}")


if __name__ == "__main__":
    main()
