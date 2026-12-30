# Decided without a real chip

What public documents do not settle, or where only another simulator was asked. Each needs a look at a real ESP32-S3 one day. "esp-emu" is Espressif's simulator, version 1.7.0.

| Topic | Here | esp-emu | Why |
|---|---|---|---|
| `loopnez`, `loopgtz` that skip the loop | LCOUNT stays | the same | only seen on esp-emu |
| A jump as the last instruction of a loop | LCOUNT stays, the jump is taken, also to the instruction behind the loop | the same | only seen on esp-emu |
| Upper 24 bits when ACCHI is read | the sign of its 8 bits | the same | only seen on esp-emu |
| Shifts with SAR 33 to 63 (only `wsr.sar` and `xsr.sar` can set that) | 64 bits move by SAR | another result | compilers do not make it; the random tests keep SAR at 32 or below |
| PS after a reset | 0x1f: interrupt level 15 and EXCM | 0x0f | a program sets PS before it needs it |
| Low 10 bits of VECBASE | read as zero | kept | vectors are aligned |
| PS bits 12 to 15 | kept | kept | reserved |
| `s32nb` | a store like `s32i` | an illegal instruction | the assembler for the ESP32-S3 has it |
| `ret`, `retw` with a nonzero unused field | no instruction | not tried | objdump accepts it, LLVM does not |
| `rfdo`, `rfdd` | no instruction | not tried | only for the chip's debug mode |

These stop the simulator with a message until exceptions other than the window's are there: division by zero, `movsp` while the caller's registers are on the stack, `entry` and `retw` without a window.
