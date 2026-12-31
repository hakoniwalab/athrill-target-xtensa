#!/bin/sh
# Builds the test programs with Espressif's toolchain, and makes their expected
# output with Espressif's esp-emu, which runs the same files:
#   test/build.sh <folder of xtensa-esp32s3-elf-gcc> <esp-emu>
set -e
bin="$(cd "$1" && pwd)"
cd "$(dirname "$0")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

compile() {
  "$bin/xtensa-esp32s3-elf-gcc" -Wall -Wextra -ffreestanding -nostdlib "$@"
}

expect() {      # the program that esp-emu runs, the name of the expected output, options
  python3 -B ../tools/run_on_esp_emu.py --esp-emu "$emulator" --toolchain "$bin" $3 "$1" > "$2.expected"
  echo "$2: $(wc -l < "$2.expected") lines"
}

link() {
  output="$1"
  shift
  end="${end-instructions/print.S}"
  compile -static -Wl,--build-id=none \
    -Wl,--no-warn-rwx-segments -o "$output.elf" "$@" $end \
    -T "${script:-instructions/link.ld}" -lgcc -lm
}

build() {
  link "$@"
  expect "$output.elf" "$output"
}

# These programs compare runs of athrill3 itself. To build only these, pass --poll instead of esp-emu.
poll() {
  script=board/link.ld
  end=
  for name in fifo memw mask memory short limit store live timer uart sleep write both; do
    link "poll/$name" -O2 "-DPOLL_$name" -DCORE1_STACK_END=core1_stack+8192 \
      '-DHANDLERS="../board/handlers.S"' window/start.S poll/poll.c
  done
}

bluetooth() {
  script=board/link.ld
  end=
  # Make bluetooth/board.dtb and bluetooth/bus.dtb as for board/parts.dts.
  # Keep the assembler's file symbols independent of GCC's temporary names.
  compile -c window/start.S -o "$work/start.o"
  compile -c bluetooth/tasks.S -o "$work/tasks.o"
  link bluetooth/bluetooth -O2 -Wno-unused-parameter "$work/start.o" "$work/tasks.o" bluetooth/bluetooth.c
  for name in restart advertise scan; do
    link "bluetooth/$name" -O2 -Wno-unused-parameter "-D$(echo "$name" | tr 'a-z' 'A-Z')" \
      "$work/start.o" "$work/tasks.o" bluetooth/bluetooth.c
  done
}

if [ "$2" = --bluetooth ]; then
  bluetooth
  exit
fi
if [ "$2" = --poll ]; then
  poll
  exit
fi
emulator="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"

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

# With the board of athrill-device: the lines of the interrupts. INTENABLE does not change what the NMI does,
# except in esp-emu.
script=instructions/link.ld
lines="-DUART0_IS_REAL -O2 window/start.S interrupts/lines.c"
build interrupts/lines '-DHANDLERS="../interrupts/handlers.S"' $lines
link interrupts/nmi '-DHANDLERS="../interrupts/handlers.S"' -DNMI_ENABLED=0 $lines

# Both cores with the peripherals; core1 also stops core 1, which esp-emu does not do. board/core1.expected is
# what athrill3 prints, checked by hand against docs/design/state/esp32s3-core1.md of athrill-device.
script=board/link.ld
end=
board="-DCORE1_STACK_END=core1_stack+8192 -O2 window/start.S board/board.c"
link board/board '-DHANDLERS="../board/handlers.S"' $board
expect board/board.elf board/board --console
link board/core1 '-DHANDLERS="../board/handlers.S"' -DSTOP_CORE1 $board

# The clocks of the CPU. CCOUNT of esp-emu always goes at 240 MHz, so board/clock.expected is what athrill3 prints,
# checked by hand against clock.c.
link board/clock '-DHANDLERS="../board/handlers.S"' -O2 window/start.S board/clock.c

# GPIO, PWM, I2C and ADC. esp-emu has the first part, whose lines begin the expected output; the rest is what athrill3
# prints, checked by hand against parts.c. parts.dtb is parts.dts, with athrill-device next to this checkout:
#   cpp -nostdinc -undef -x assembler-with-cpp -I ../../athrill-device/boards/esp32s3 board/parts.dts > parts.pre.dts
#   dtc -I dts -O dtb -o board/parts.dtb parts.pre.dts
# and snapshot/board.dtb is snapshot/board.dts in the same way.
parts="-O2 window/start.S board/parts.c"
link board/parts '-DHANDLERS="../board/handlers.S"' $parts
link "$work/gpio" '-DHANDLERS="../board/handlers.S"' -DGPIO_ONLY $parts
expect "$work/gpio.elf" "$work/gpio" --console
sed '$d' "$work/gpio.expected" > "$work/first"
head -n "$(wc -l < "$work/first")" board/parts.expected | cmp - "$work/first"

# A program with a part in the flash, in the place of the ROM, and one that the ROM loads: test/boot/boot.c.
# boot.expected is what athrill3 prints with the ROM. Up to the reset of core 0, which esp-emu does not do, it is
# the same as what esp-emu prints: esp-emu --chip esp32s3 --firmware <image>
link boot/flash -T boot/flash.ld -O2 -mlongcalls window/start.S boot/boot.c
script=boot/link.ld
link boot/boot -T boot/flash.ld -O2 -mlongcalls -mtext-section-literals boot/start.S boot/boot.c
script=board/link.ld

# Characters typed on the console: test_programs.py types them
link board/input '-DHANDLERS="../board/input.S"' -O2 window/start.S board/input.c

# The ESP32-S3 companion ROM, with the expected output of the VHCI contract.
bluetooth
poll
