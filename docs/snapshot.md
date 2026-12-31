# Snapshots

A build for several machines can save its machines at a moment of the shared time and go on from there, as often as you like. Both runs need the same program, board, memory map, settings and `--max-delay-usec`. The format can change.

## AtomVM

With the ROM, the flash image and the settings of the [README](../README.md#atomvm), save in the middle of the start:

```sh
run="--machine -c2 -m test/board/memory.txt -d device_config.txt -t 180000000 rom.elf"
build-machines/athrill3 --save 450ms:ready $run
build-machines/athrill3 --restore ready $run
```

The second run goes on with the rest of the console output, up to `hello_world`. Several machines, also with other CPUs, are saved together: give each its `--machine`.

## What is in it

| Part | |
|---|---|
| `cpu` | of each core all registers, CCOUNT and the timers, whether it sleeps or is stopped, and the number of its instructions; the clock that the program selected; what the devices asked for and the next clock does, such as the reset of a core |
| `interrupt-controller` | the interrupt matrix |
| `core-control` | the start of core 1 |
| `bluetooth` | the size and hash of the ELF for the companion ROM, when configured |
| the others | Athrill's clock, console and memory, and the models of athrill-device |

Decoded instructions and what follows from the rest are made again. [state-not-saved.txt](state-not-saved.txt) has every member that is left out, with the reason, and [state-versions.txt](state-versions.txt) the values in their order. CTest `state-fields` compares both with the source; it needs clang.

A save is refused after the simulator has stopped a core and after a device has failed. A restore checks the values before anything runs.

## How it is checked

- `test/snapshot/run.py` restores the test programs at many moments and compares every file of the next save, and the rest of the console with that of the first run. At 1 MHz a moment is one clock, so there are saves behind any instruction: in window and exception handlers, in loops, while core 1 is stopped, and at the clock in which a program, the RTC controller or the watchdog resets a core or the chip.
- `test/snapshot/atomvm.py` does the same at ten moments from the mask ROM to AtomVM.
