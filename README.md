# athrill-target-xtensa

The Xtensa target of [Athrill](https://github.com/toppers/athrill). Its first chip is to be the ESP32-S3, which has two Xtensa LX7 cores.

**The official image of [AtomVM](https://github.com/atomvm/AtomVM) 0.6.6 runs unmodified, from the chip's mask ROM to the end of `hello_world`.** The plan, its stages and what counts as done are in [the first issue](https://github.com/hakoniwalab/athrill-target-xtensa/issues/1).

| | |
|---|---|
| Works | the integer instructions with the register window, loops, booleans and MAC16; exceptions, the interrupt levels, the timers of the core and `waiti`; the single-precision FPU; two cores; with a board of athrill-device the UARTs, the system timer, the timer groups, GPIO, I2C, SPI2, SPI3, LEDC, ADC and DMA, Wi-Fi without a password, the interrupt matrix and the start of core 1; the clock that the program selects for the CPU; [snapshots](docs/snapshot.md); the start from the mask ROM, the flash with its window at two addresses, and resets of the chip and of each core by the program and the watchdogs |
| Decoded, but not executed | the 128-bit instructions of the ESP32-S3 (PIE). The simulator stops with the name of the instruction |
| Not there | the other peripherals, the external RAM, the cache, Bluetooth other than [LE](#bluetooth-le), and Wi-Fi with a password. Only a build for several machines takes characters typed on the console |
| Not compared | with a real chip. The instructions were compared with Espressif's esp-emu, see [below](#how-the-instructions-are-checked) |

The goal is to run that image together with a robot in a simulation, and to save and restore both at any moment.

- **Here:** the processor, the start of a program from the mask ROM and the flash image, and their tests.
- **In [athrill-device](https://github.com/hakoniwalab/athrill-device):** the peripherals, such as UART and timers.
- **Other ESP32 chips:** the ESP32-C3 has a RISC-V processor and belongs to [athrill-target-riscv](https://github.com/hakoniwalab/athrill-target-riscv).

ESP32 and Espressif are trademarks of Espressif Systems, Xtensa is a trademark of Cadence Design Systems. This project is not connected with them.

## Build and test

It needs CMake, a C and C++ compiler, Python 3, and next to this checkout [Athrill](https://github.com/toppers/athrill) (or `-DATHRILL_SOURCE_DIR=<folder>`) and [athrill-device](https://github.com/hakoniwalab/athrill-device) with its `boards/esp32s3` (or `-DATHRILL_DEVICE_DIR=<folder>`), at the commits in [versions.txt](versions.txt), which were tested together. CMake finds libyaml through `pkg-config`: install both, with `brew install pkgconf libyaml` or `apt install pkg-config libyaml-dev`.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

For several machines in one process (`--machine`), each with its own cores and memory, use a build folder of its own:

```sh
cmake -S . -B build-machines -DATHRILL_ENABLE_MULTI_INSTANCE=ON
cmake --build build-machines
ctest --test-dir build-machines
```

`tools/hako.py` drives CMake from Python. It builds for several machines, with the [JIT](#faster-a-jit), the [fast-forward of waiting loops](#faster-waiting-loops) and the tick skip; each still needs its line in `device_config.txt`. `build` builds only `athrill3`, `smoke` checks the program of `test/board`, `test` builds and runs the CTest suite, and `install` installs `athrill3-esp32s3`. It takes [sljit](https://github.com/zherczeg/sljit) and [libyaml](https://github.com/yaml/libyaml) from checkouts next to this one. On Windows it builds with Zig and Ninja, without the JIT.

```sh
python3 tools/hako.py doctor
python3 tools/hako.py build
python3 tools/hako.py smoke
python3 tools/hako.py test
python3 tools/hako.py --install-dir ../install install
```

On Windows the compiler is [Zig](https://ziglang.org), with Ninja and the toolchain file of athrill-device: [the CI](.github/workflows/ctest.yml) has the commands.

## The board

`device_config.txt` names the Devicetree of the chip's peripherals, in athrill-device:

```text
DEVICE_CONFIG_DEVICE_TREE <athrill-device>/boards/esp32s3/esp32s3.dtb
DEVICE_CPU_FREQ 240
DEBUG_FUNC_ENABLE_SKIP_CLOCK 1
```

```sh
build/athrill3 -c2 -m test/board/memory.txt -d device_config.txt -t 60000000 test/board/board.elf
```

`-t` is a limit in clocks: the run ends there with exit status 1.

`DEVICE_CPU_FREQ` is the clock of the simulation, also for `-t`. The CPU starts at 20 MHz, as the chip does, and has at most `DEVICE_CPU_FREQ`; the program selects its clock. Core 1 waits until core 0 starts it. What there is: [boards/esp32s3](https://github.com/hakoniwalab/athrill-device/tree/main/boards/esp32s3). Without a Devicetree both cores start together, and the only device is a console at the address of UART0.

`test/board/board.c` is an example: each core has alarms of the system timer and of a timer group, the cores interrupt each other, and both print with interrupts of the UART. `test/board/parts.c` switches a pin, counts the periods of a PWM on another one, and writes and reads a memory on I2C, and converts a voltage; `test/board/parts.dts` adds the memory and the voltage to the board. `test/board/clock.c` measures the clocks of the CPU.

In a build for several machines, `athrill3 --test` can type on UART0 and wait for what the program prints. `test/test_programs.py` has an example (`TYPED`).

### Two cores and time

Athrill runs up to 1,024 instructions of a core before it looks at the devices again. The devices, the timers and the interrupts have the same clocks as with one look in every clock. Only two things are different while both cores run: what one core writes to memory may reach the other one up to 1,024 clocks late, and the numbers of clocks in a wait for the other core change a little. Every run is the same as the one before.

`DEBUG_FUNC_MAX_BATCH_CLOCKS 1` in `device_config.txt` has one look in every clock, and one instruction of each core in turn. It takes about twice as long.

This is new since v0.1.0, and with it the form of a [snapshot](docs/snapshot.md): one of v0.1.0 is refused. Save it again with this version.

### Bluetooth LE

Enable `&bluetooth` in the board as in [test/bluetooth/board.dts](test/bluetooth/board.dts) and give the ELF of the program in `device_config.txt`:

```
DEVICE_CONFIG_ESP32_BLUETOOTH_ELF program.elf
```

The simulator redirects the ESP-IDF controller and VHCI calls to a 4 KiB companion ROM at `0x41ff0000`. It uses the program's FreeRTOS functions to run the callbacks on core 0. The ROM and the VHCI registers at `0x600f0000` are additions to the chip. The ELF needs its symbol table. With code, the simulator checks up to the first 16 bytes of each function. With symbols alone it checks for `entry a1` and prints a notice. A restore needs the same ELF.

An unmodified NimBLE program of ESP-IDF 5.5.5 runs this way: `bluetoothctl` of a simulated Raspberry Pi running Raspberry Pi OS connects to it, writes, and gets its notifications.

To let machines hear each other, give each `&bluetooth` node the same `athrill,bus` name and use `--device-bus` and `--bus-config` to provide a bus of that name and type `radio`. A restart of core 0 returns the configured controller to idle and clears its callbacks and task handle.

The [Bluetooth models](https://github.com/hakoniwalab/athrill-device/blob/main/docs/bluetooth.md) describe the radio bus and the commands. To rebuild the ROM, give `src/device/build_bluetooth_rom.sh` the folder of `xtensa-esp32s3-elf-gcc`.

### Faster: a JIT

The JIT is a build option and off by default. It turns the program into code of the host with [sljit](https://github.com/zherczeg/sljit), which it needs next to `athrill`, at the commit in [versions.txt](versions.txt).

```sh
cmake -S . -B build-jit -DATHRILL_ENABLE_JIT=ON -DATHRILL_DEVICE_ENABLE_TICK_SKIP=ON
cmake --build build-jit
```

Switch it on in `device_config.txt`, for each machine that uses it:

```text
DEVICE_CONFIG_XTENSA_JIT 1
DEVICE_CONFIG_DEVICE_TICK_SKIP 1
```

The second line, with its own build option, works without the JIT too: devices that wait for nothing are not asked in every step.

The console, the clocks, the interrupts and the snapshots are the same as without the JIT. A snapshot does not say whether the JIT was on. The tests compare both: `jit-diff` after each short run of instructions, `batches-jit` with whole programs, `snapshot-jit-*` with saved files.

Calculations, branches, loops, calls with the register window, and loads and stores of memory are translated. The other instructions, such as most of the floating point and all accesses to devices, run in C as before. Code is translated when it has been reached 16 times (`DEVICE_CONFIG_XTENSA_JIT_AFTER`). `DEVICE_CONFIG_XTENSA_JIT_REPORT 1` prints at the end how much ran where. The JIT is tested on macOS and Linux, not on Windows.

### Faster: waiting loops

A program often waits in a loop that reads a register of the UART until there is room for the next character. Athrill can count the turns of such a loop at once, up to the next moment at which something can change. Build with `-DATHRILL_ENABLE_POLL_FAST_FORWARD=ON` and add to `device_config.txt`:

```text
DEVICE_CONFIG_POLL_FAST_FORWARD 1
```

Both are off by default, and it works with and without the JIT. The console, the clocks, the interrupts and the snapshots are the same as without it; a snapshot can be restored with the setting on or off. The tests `poll`, `batches-poll` and `snapshot-poll` compare them, also while both cores run. At the end `POLL FAST FORWARD loops=… clocks=…` on stderr says how often it counted and how many clocks of the simulation. [Which loops, and why the results are the same](https://github.com/toppers/athrill/blob/master/docs/poll-fast-forward.md).

## The mask ROM and the flash

The ROM is Espressif's and not part of this repository. `esp32s3_rev0_rom.elf` is in [esp-rom-elfs](https://github.com/espressif/esp-rom-elfs/releases); its data has to be moved to where the ROM has it:

```sh
tools/esp32s3_rom.py esp32s3_rev0_rom.elf rom.elf
build/athrill3 -c2 -m test/board/memory.txt -d device_config.txt -t 60000000 rom.elf
```

With this line in `device_config.txt` the ROM loads what is in the flash; without it the flash is empty, and the ROM says so until the watchdog resets the chip:

```text
DEVICE_CONFIG_FLASH_main flash.bin
```

`tools/esp32s3_image.py` makes such a file from a program like `test/boot/boot.c`. `test/board/memory.txt` has the memory of the chip. SRAM 1, the upper part of the ROM and the window of the flash are in it twice, once for each bus, and the simulator joins them.

### AtomVM

The ROM and AtomVM are not part of this repository. Get them from their projects:

- `esp32s3_rev0_rom.elf` from Espressif's [esp-rom-elfs](https://github.com/espressif/esp-rom-elfs/releases), as above
- `AtomVM-esp32s3-v0.6.6.img` and `hello_world-v0.6.6.avm` from [AtomVM's releases](https://github.com/atomvm/AtomVM/releases/tag/v0.6.6)

The image goes into the flash as it is, and the program behind it, at 0x210000:

```sh
tools/esp32s3_rom.py esp32s3_rev0_rom.elf rom.elf
cp AtomVM-esp32s3-v0.6.6.img flash.bin
dd if=hello_world-v0.6.6.avm of=flash.bin bs=65536 seek=33 conv=notrunc

cat > device_config.txt <<EOF
DEVICE_CONFIG_DEVICE_TREE <athrill-device>/boards/esp32s3/esp32s3.dtb
DEVICE_CONFIG_FLASH_main flash.bin
DEVICE_CPU_FREQ 240
DEBUG_FUNC_ENABLE_SKIP_CLOCK 1
EOF

build/athrill3 -c2 -m test/board/memory.txt -d device_config.txt -t 180000000 rom.elf
```

```text
AtomVM init.
Starting application...
hello_world
AtomVM finished with return value: ok
```

Warnings about calibration come from the eFuses, which are empty here. For voltages from the ADC take a [board with a calibration](https://github.com/hakoniwalab/athrill-device/tree/main/boards/esp32s3#voltages-of-the-adc). The flash image is only read: what a program writes is gone at the end.

Several machines, or this one alone, can be saved in the middle of the start and go on from there: [snapshots](docs/snapshot.md).

### Wi-Fi

**This Wi-Fi has no password, by design. Give your program an empty one**, and it joins:

```erlang
network:start([{sta, [{ssid, <<"myssid">>}, {psk, <<>>}]}])
```

Keep the empty `psk`: AtomVM v0.6.6 crashes at the start of Wi-Fi if it is missing. If a program still has a password, it does not join, and the simulator says so.

With `boards/esp32s3/esp32s3-wifi.dtb` instead of `esp32s3.dtb` the chip has Wi-Fi, and an access point `myssid` is near. A small computer behind it gives an address and returns what it gets on port 7 of UDP and TCP. All of it is in the simulation, so each run is the same. `test/wifi/wifi.erl` is an example. A cable to the host, and what is known about the radio: [ESP32-S3 board](https://github.com/hakoniwalab/athrill-device/tree/main/boards/esp32s3#wi-fi).

### As a test

Give CMake `-DXTENSA_ESP32S3_ROM=<esp32s3_rev0_rom.elf>` to have the start from the ROM as a test, and `-DXTENSA_ATOMVM_FLASH=<flash.bin>` for AtomVM, also with Wi-Fi.

## Speed of the ESP32-S3

How fast three emulators run ESP32-S3 programs on the same computer. The numbers are about the emulators. They say nothing about the speed of a real chip.

CPU time per emulated instruction in nanoseconds, the median of 15 runs and the least in parentheses. Less is faster.

| ns per instruction | Athrill, JIT and fast-forward | Athrill, JIT | Athrill, interpreter | esp-emulator | esp32sim |
| --- | ---: | ---: | ---: | ---: | ---: |
| Tables: sort, CRC-32, linked list | 0.87 (0.86) | 0.87 (0.87) | 11.92 (11.81) | 5.05 (4.99) | 4.04 (3.98) |
| Chain: each instruction needs the one before | 1.07 (1.06) | 1.07 (1.06) | 9.56 (9.46) | 4.47 (4.41) | 2.06 (2.03) |
| Calls: list sort, matrices, text, CRC-16 | 0.97 (0.96) | 0.97 (0.96) | 11.67 (11.60) | 5.00 (4.96) | 3.87 (3.82) |

| seconds of CPU time | Athrill, JIT and fast-forward | Athrill, JIT | Athrill, interpreter | esp-emulator | esp32sim |
| --- | ---: | ---: | ---: | ---: | ---: |
| AtomVM, from power on to the end of `hello_world` | 0.195 (0.190) | 0.334 (0.326) | 1.186 (1.179) | 0.135 (0.133) | 0.160 (0.159) |
| the same, without `DEVICE_CONFIG_DEVICE_TICK_SKIP 1` | 0.280 (0.275) | 0.419 (0.414) | 1.272 (1.264) | | |

With its JIT Athrill is the fastest at the calculations. AtomVM starts fastest on esp-emulator: the program waits there for the UART, and also with the fast-forward Athrill takes longer than both others. Without the JIT it is the slowest in every row.

All three columns of Athrill have `DEVICE_CONFIG_DEVICE_TICK_SKIP 1`. It leaves out the ticks of devices that wait for nothing. It is off unless you set it, and the last row shows the start without it.

Apple M2 Pro, macOS 27.2.1, 2026-12-31. The computer was busy with other work: load average 21.5 before and 17.7 after, so these are 15 runs instead of 5. Athrill v3.3.1, athrill-target-xtensa v0.2.0, athrill-device v0.3.0, [esp-emulator](https://github.com/espressif/esp-emulator) 1.7.0, [esp32sim](https://github.com/mikroverk/esp32sim) d2f515c. In the calculations all of them printed the same results and counted the same clocks. [bench/esp32s3](bench/esp32s3/README.md) has the programs and the steps to repeat it from an empty directory.

## The decoder

- `tools/generate_xtensa_instructions.py <llvm/lib/Target/Xtensa>` makes `src/cpu/decoder/xtensa_instructions.{h,c}` from the TableGen files of LLVM. Without `llvm-tblgen`: `tools/xtensa_tablegen.py` reads the forms that these files use.
- `tools/xtensa_additional_instructions.td` has the 11 instructions that LLVM lacks.
- `test/compare_objdump.py` compares names, lengths and operands with the `objdump` of Espressif's toolchain. Give CMake `-DXTENSA_OBJDUMP=<xtensa-esp32s3-elf-objdump>` to have it as a test. `test/decoder_vectors.txt` has examples of every instruction for machines without the toolchain.

## How the instructions are checked

The same program runs here and on Espressif's [esp-emu](https://github.com/espressif/esp-emulator), and both have to print the same: 200 random programs of 8 instructions, C programs whose calls are deeper than the registers, the same C programs while interrupts of three levels come all the time, exceptions and interrupts one by one with what the processor tells their handlers, every instruction of the FPU on special and random values, two cores that share memory while their timers interrupt them, each interrupt line and the NMI, two cores with the UART, the timers and the interrupt matrix, a pin with its interrupts, and the mask ROM that loads a program from the flash. Rounding in the four modes and the flags of the FPU, which esp-emu does not have, are compared with fractions worked out in Python (`test/float/rounding.py`), also for the division and the square root of GCC's library. `test/build.sh` makes the programs and the expected output; `ctest` needs neither the toolchain nor esp-emu. Where the public documents and esp-emu leave something open, [docs/undecided.md](docs/undecided.md) says what this simulator does.

## License

[MIT](LICENSE), except the tables generated from LLVM, `src/cpu/decoder/xtensa_instructions.{h,c}`: the names, encodings and operands in them come from the LLVM Project, under [Apache-2.0 WITH LLVM-exception](LICENSES/LLVM.txt). Each file says so at its top.
