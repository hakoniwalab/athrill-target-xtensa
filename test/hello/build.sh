#!/bin/sh
# Builds hello.elf with Espressif's toolchain:
#   test/hello/build.sh <folder of xtensa-esp32s3-elf-gcc>
set -e
gcc="$(cd "$1" && pwd)/xtensa-esp32s3-elf-gcc"
cd "$(dirname "$0")"
build() {
  "$gcc" -nostdlib -static -Wl,--build-id=none -T link.ld "$@" start.S
}
build -o hello.elf
# The same with an instruction on both sides of a 4 KiB border
build -Wl,--defsym=START=0x40378fec -o border.elf
