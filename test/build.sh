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

link() {
  output="$1"
  shift
  "$bin/xtensa-esp32s3-elf-gcc" -Wall -Wextra -ffreestanding -nostdlib -static -Wl,--build-id=none \
    -Wl,--no-warn-rwx-segments -T instructions/link.ld -o "$output.elf" "$@" instructions/print.S -lgcc
}

build() {
  link "$@"
  python3 -B ../tools/run_on_esp_emu.py --esp-emu "$emulator" --toolchain "$bin" "$output.elf" > "$output.expected"
  echo "$output: $(wc -l < "$output.expected") lines"
}

python3 -B ../tools/generate_instruction_tests.py --seed 1 --blocks 200 "$work/instructions.S"
build instructions/instructions "$work/instructions.S"
build window/window-O2 -O2 window/start.S window/window.c
build window/window-O0 -O0 window/start.S window/window.c
build window/interrupts-O2 -O2 -DINTERRUPTS window/start.S window/window.c
build window/interrupts-O0 -O0 -DINTERRUPTS window/start.S window/window.c
build exception/exception exception/exception.S

# esp-emu does something else here. exception/differences.expected is what athrill3
# prints, checked by hand against docs/undecided.md.
link exception/differences -DDIFFERENCES exception/exception.S
