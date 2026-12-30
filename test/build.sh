#!/bin/sh
# Builds the test programs with Espressif's toolchain, and makes their expected
# output with Espressif's esp-emu, which runs the same files:
#   test/build.sh <folder of xtensa-esp32s3-elf-gcc> <esp-emu>
set -e
bin="$(cd "$1" && pwd)"
emulator="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
cd "$(dirname "$0")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

compile() {
  "$bin/xtensa-esp32s3-elf-gcc" -Wall -Wextra -ffreestanding -nostdlib "$@"
}

expect() {      # the program that esp-emu runs, the name of the expected output
  python3 -B ../tools/run_on_esp_emu.py --esp-emu "$emulator" --toolchain "$bin" "$1" > "$2.expected"
  echo "$2: $(wc -l < "$2.expected") lines"
}

link() {
  output="$1"
  shift
  compile -static -Wl,--build-id=none \
    -Wl,--no-warn-rwx-segments -T "${script:-instructions/link.ld}" -o "$output.elf" "$@" instructions/print.S -lgcc -lm
}

build() {
  link "$@"
  expect "$output.elf" "$output"
}

python3 -B ../tools/generate_instruction_tests.py --seed 1 --blocks 200 "$work/instructions.S"
build instructions/instructions "$work/instructions.S"
build window/window-O2 -O2 window/start.S window/window.c
build window/window-O0 -O0 window/start.S window/window.c
build window/interrupts-O2 -O2 -DINTERRUPTS window/start.S window/window.c
build window/interrupts-O0 -O0 -DINTERRUPTS window/start.S window/window.c
build exception/exception exception/exception.S
build float/float -O2 window/start.S float/float.c

# The four roundings and the flags, which esp-emu does not have
python3 -B float/rounding.py "$work" float/rounding.expected
link float/rounding -O2 -Wno-unused-function -I "$work" -I float window/start.S float/rounding.c

# esp-emu does something else here. exception/differences.expected is what athrill3
# prints, checked by hand against docs/undecided.md.
link exception/differences -DDIFFERENCES exception/exception.S

# Two copies of the window test with interrupts, one for each core, and what the cores share
window_copy() {
  copy="$work/core$1.o"
  compile "$2" -DINTERRUPTS -r -o "$copy" window/start.S window/window.c
  "$bin/xtensa-esp32s3-elf-objcopy" --prefix-symbols="core$1_" --rename-section .vectors=".vectors$1" \
    --rename-section .text.entry=.text.copy "$copy"
  "$bin/xtensa-esp32s3-elf-objcopy" --redefine-sym "core$1_print=go_on" \
    --redefine-sym "core$1___umoddi3=__umoddi3" --add-symbol "vectors$1=.vectors$1:0,global" "$copy"
}

window_copy 0 -O2
window_copy 1 -O0
script=cores/link.ld
link cores/cores -O2 cores/start.S cores/cores.c "$work/core0.o" "$work/core1.o"
link "$work/cores" -O2 -DCORE1_IS_OFF cores/start.S cores/cores.c "$work/core0.o" "$work/core1.o"
expect "$work/cores.elf" cores/cores
# Each copy has the same results as alone
{ sed '$d' window/interrupts-O2.expected; sed '$d' window/interrupts-O0.expected; } > "$work/alone"
head -n "$(wc -l < "$work/alone")" cores/cores.expected | cmp - "$work/alone"
