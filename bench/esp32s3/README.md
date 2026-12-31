# Speed of ESP32-S3 emulators

`run.py` times three calculations and the start of AtomVM on Athrill with its two ways to go faster, and, if you name
them, on [esp-emulator](https://github.com/espressif/esp-emulator) and
[esp32sim](https://github.com/mikroverk/esp32sim). It prints the clocks and results, then two timing tables in Markdown.

What it measures is how fast an emulator calculates on your computer. It says nothing about the speed of a real chip.

| Program | What it does |
| --- | --- |
| `tables` | fills and sorts a table, CRC-32 bit by bit, follows a linked list, multiplies, takes a remainder |
| `chain` | 128 instructions in a row, each needs the result of the one before |
| `calls` | sorts a list through a function pointer, multiplies small matrices, a state machine on text, CRC-16 |

## Repeat it

You need git, CMake 3.18, a C and C++ compiler, pkg-config, libyaml, Python 3.10 or later, and Rust for esp32sim.
For pkg-config and libyaml use `brew install pkgconf libyaml` or `apt install pkg-config libyaml-dev`.
Start in an empty directory.

**1. Athrill.** Use the checkout with this benchmark. The commits in `versions.txt` belong together.

```sh
git clone https://github.com/hakoniwalab/athrill-target-xtensa.git
git clone https://github.com/toppers/athrill.git
git clone https://github.com/hakoniwalab/athrill-device.git
git clone https://github.com/zherczeg/sljit.git
for name in athrill athrill-device sljit; do
  git -C $name checkout -q $(awk -v name=$name '$1 == name { print $2 }' athrill-target-xtensa/versions.txt)
done

cmake -S athrill-target-xtensa -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
  -DATHRILL_ENABLE_JIT=ON -DATHRILL_ENABLE_POLL_FAST_FORWARD=ON -DATHRILL_DEVICE_ENABLE_TICK_SKIP=ON \
  -DATHRILL_SOURCE_DIR=$PWD/athrill \
  -DATHRILL_DEVICE_DIR=$PWD/athrill-device -DATHRILL_SLJIT_DIR=$PWD/sljit
cmake --build build --parallel 4
```

**2. The compiler.** Get the `xtensa-esp-elf` archive for your system from [Espressif's crosstool-NG releases](https://github.com/espressif/crosstool-NG/releases).
We used GCC 15.3.0 (`esp-15.3.0_20261030`). Unpack it here. The runner calls `xtensa-esp32s3-elf-gcc`,
the driver that selects the S3 for `xtensa-esp-elf-gcc`.

```sh
export PATH="$PWD/xtensa-esp-elf/bin:$PATH"
xtensa-esp32s3-elf-gcc --version
```

**3. The ROM of the chip, and AtomVM with `hello_world`.** The [AtomVM section](../../README.md#atomvm)
has the flash layout. The program starts at 0x210000, 33 blocks of 64 KiB.

```sh
curl -LO https://github.com/espressif/esp-rom-elfs/releases/download/20260528/esp-rom-elfs-20260528.tar.gz
tar xzf esp-rom-elfs-20260528.tar.gz esp32s3_rev0_rom.elf

curl -LO https://github.com/atomvm/AtomVM/releases/download/v0.6.6/AtomVM-esp32s3-v0.6.6.img
curl -LO https://github.com/atomvm/AtomVM/releases/download/v0.6.6/hello_world-v0.6.6.avm
cp AtomVM-esp32s3-v0.6.6.img atomvm.bin
dd if=hello_world-v0.6.6.avm of=atomvm.bin bs=65536 seek=33 conv=notrunc
```

**4. The other two emulators.** Leave out one, or both, and its option in step 5. This is esp-emulator for a Mac with
Apple silicon. Its [release](https://github.com/espressif/esp-emulator/releases/tag/v1.7.0) has the other systems.

```sh
curl -LO https://github.com/espressif/esp-emulator/releases/download/v1.7.0/esp-emu-1.7.0-aarch64-apple-darwin.tar.gz
tar xzf esp-emu-1.7.0-aarch64-apple-darwin.tar.gz --strip-components 1

git clone https://github.com/mikroverk/esp32sim.git
git -C esp32sim checkout -q d2f515c4959b33cae645e3f8885925f9360f42d1
cargo build --release --locked --manifest-path esp32sim/cli/Cargo.toml --target-dir esp32sim-build
```

**5. Measure**, with nothing else running.

```sh
athrill-target-xtensa/bench/esp32s3/run.py --athrill build/athrill3 \
  --board athrill-device/boards/esp32s3/esp32s3.dtb --rom esp32s3_rev0_rom.elf --atomvm atomvm.bin \
  --esp-emu ./esp-emu --esp32sim esp32sim-build/release/esp32sim \
  --version "esp-emulator 1.7.0" --version "esp32sim d2f515c"
```

Use `--cc` to give the path to `xtensa-esp-elf-gcc` or its S3 driver if they are outside your PATH. Omit `--atomvm` to time just the
calculations. `--rounds 1 --max-load 99` is a quick try on a busy computer.

## What is measured

- The mask ROM loads each program from flash. The same image goes to all three emulators.
  `tools/esp32s3_image.py` makes it. `tools/esp32s3_rom.py` puts the ROM data where Athrill expects it.
- Code starts at 0x40380000, which is also 0x3fc90000 on the data bus. Data starts 32 KiB further on, at
  0x3fc98000. Both stay clear of the ROM's workspace and stack. The program clears its own BSS, sets 240 MHz,
  reads CCOUNT before and after the calculation, prints the difference and the result, then prints `DONE`
  and waits with interrupts masked.
- The time is the CPU time of the emulator's process. Each program runs at two lengths. The difference in time
  divided by the difference in clocks leaves out the start and the end of the process. At 240 MHz Athrill
  counts one clock per instruction here.
- All emulators must print the same result. The runner prints each clock count. It stops if a count changes
  between rounds or Athrill's settings disagree. If another emulator counts different clocks, the runner
  says so and uses Athrill's instruction count for every column.
- The emulators run in turn, five rounds after one that does not count. Each round starts with the next emulator.
  The tables show the median and, in parentheses, the least.
- One more process stays busy during the measurement. esp-emulator sleeps between its steps to keep the pace
  of the chip. Without a busy neighbour the computer can lower its clock then, and esp-emulator can look slower.
- The runner refuses to start while the load average is above 2. Each emulator has a 120-second wall time limit.
- The three columns of Athrill are the same program with other settings: `DEVICE_CONFIG_XTENSA_JIT` and
  `DEVICE_CONFIG_POLL_FAST_FORWARD`, which counts the turns of a loop that waits for the UART at once
  ([how](https://github.com/toppers/athrill/blob/master/docs/poll-fast-forward.md)). All use two cores, `test/board/memory.txt`, `DEVICE_CPU_FREQ 240`, `DEBUG_FUNC_ENABLE_SKIP_CLOCK 1`
  and `DEVICE_CONFIG_DEVICE_TICK_SKIP 1`. The row "the same, with every tick" is the start of
  AtomVM without the tick skip. The first round also
  sets `DEVICE_CONFIG_XTENSA_JIT_REPORT 1` to check that the JIT ran native instructions. Every run has to say
  whether tick skipping and the fast-forward are on.
- For AtomVM all of them must print `hello_world`, the return value `ok` and the termination message. esp-emulator
  and esp32sim stop at the message. Athrill runs to 130 million simulation clocks, just past the message.
  AtomVM itself selects 160 MHz.
