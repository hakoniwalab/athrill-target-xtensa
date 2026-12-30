# Decided without a real chip

What public documents do not settle, or where only another simulator was asked. Each needs a look at a real ESP32-S3 one day. "esp-emu" is Espressif's simulator, version 1.7.0; "TRM" is the ESP32-S3 Technical Reference Manual 1.8; `core-isa.h`, `corebits.h` and `specreg.h` are those of ESP-IDF for this chip.

## As esp-emu does it

No public document was found that says it.

| Topic | Here and in esp-emu |
|---|---|
| `loopnez`, `loopgtz` that skip the loop | LCOUNT stays |
| A jump, or a return from an exception, to the instruction behind a loop | LCOUNT stays, the loop is left |
| Upper 24 bits when ACCHI is read | the sign of its 8 bits |
| `l32ai`, `s32ri`, `s32c1i` at an address that is not a multiple of 4 | they work. `core-isa.h` says that ordinary loads and stores do (`XCHAL_UNALIGNED_LOAD_HW`), but not whether these do; `corebits.h` has an exception for it (cause 9), which never happens here |
| Clocks | one for each instruction, also for one that ends in an exception; none for one that finds a window overflow, for entering an interrupt, and for the wait behind `rsync` and the like. CCOUNT has a written value at the clock of the `wsr` |
| When an interrupt comes | before the instruction behind the one that made it possible |
| FPU: the estimates of `div0.s`, `recip0.s`, `sqrt0.s`, `rsqrt0.s` | 7 bits, by the first 7 bits of the fraction (the roots: 6). They are the reciprocal in the middle of each range, except two that are 1 higher |
| FPU: `nexp01.s`, `mkdadj.s`, `mksadj.s`, `addexp.s`, `addexpm.s`, `divn.s`, `const.s` | what they do was worked out from what esp-emu answers. `src/cpu/exec/xtensa_fpu.c` describes it. The results of the library's division and roots do not depend on these steps being the same as on the chip: they are the right ones of IEEE 754 |
| FPU: which NaN a result has | of two operands the second; `madd.s`, `msub.s`: the number to add first, then the second factor. Always quiet. A new one is 0x7fc00000 |
| FPU: an integer from a NaN, or from a number that does not fit | 0; the nearest that fits |

## Not as esp-emu does it

`test/exception/differences.S` has those marked with *.

| Topic | Here | esp-emu | Why |
|---|---|---|---|
| Load and store at an address below 0x3c000000 * | exceptions 28 and 29 | exception 3 at address 0, and none at 0x20000000 | ESP-IDF's guide "Fatal Errors": LoadProhibited and StoreProhibited for a NULL pointer. The TRM's address map begins at 0x3c000000 |
| A jump to such an address * | exception 20 | not tried | the same guide: InstrFetchProhibited |
| Other addresses without memory or device | the simulator stops and says so | not tried | a model may be missing here, and the program should not be blamed |
| `entry` with PS.WOE off or PS.EXCM on * | exception 0 | it moves the window | no document; `retw` has exception 0 there in esp-emu too |
| INTSET for interrupts that are not made by software * | nothing | also sets timers, edge-triggered ones and the NMI | TRM, "CPU Interrupts": software interrupts are those made by writing special registers; `core-isa.h` has two of them, 7 and 29 |
| `waiti` while an enabled interrupt waits whose level is too low * | the processor goes on waiting | the instruction ends without an interrupt | no document says that such an interrupt ends it |
| `break`, `break.n` * | an interrupt of level 6 with DEBUGCAUSE, nothing from level 6 on | stops for GDB, so it was not compared | `core-isa.h`: XCHAL_DEBUGLEVEL; `corebits.h`: DEBUGCAUSE |
| CONFIGID0, CONFIGID1 | the values of `core-isa.h` | 0 | `core-isa.h` |
| MEMCTL | keeps what is written | reads 0 | `specreg.h` has the register; nothing here depends on it |
| Shifts with SAR 33 to 63 (only `wsr.sar` and `xsr.sar` can set that) | 64 bits move by SAR | another result | no document; compilers do not make it, and the random tests keep SAR at 32 or below |
| PS after a reset | 0x1f: interrupt level 15 and EXCM | 0x0f | no document; a program sets PS before it needs it |
| Low 10 bits of VECBASE | read as zero | kept | `core-isa.h`: the vectors take 0x400 bytes, so a base is aligned to that |
| `s32nb` | a store like `s32i` | an illegal instruction | the assembler for the ESP32-S3 has it |

| FPU: rounding | as FCR says, in `add.s`, `sub.s`, `mul.s`, `madd.s`, `msub.s`, `float.s`, `ufloat.s`, `divn.s` | always to nearest | newlib's `sys/fenv.h` for Xtensa has the four modes and their numbers |
| FPU: `maddn.s` | rounds to nearest, whatever FCR says, and raises no flag | rounds to nearest | no document. It is in the sequences of the library only, and with this their results are right in all four modes, with the right flags |
| FPU: flags in FSR | as IEEE 754 has them; for a division and a root those of the whole operation, made by `divn.s`, `mkdadj.s` and `mksadj.s`. A result is tiny when it is so before rounding | none | `sys/fenv.h` has the places of the flags, no document has which instruction raises which. The bits of FCR that enable exceptions have no effect: no document was found about such an exception |
| `rur`, `wur` of FCR and FSR while CPENABLE has the FPU off * | exception 32 | they work | `tie.h` has both among the registers of coprocessor 0 |
| `divn.s` with operands that no sequence makes: a sum of exactly 0, or one from about 2 to the power of 384 on | 0; infinity | a small number; 0 | arithmetic |

## Not here

| Topic | What happens |
|---|---|
| Breakpoints of the processor: IBREAKENABLE, DBREAKC, ICOUNTLEVEL other than 0 | the simulator stops and says so |
| `rfi 0`, `rfi 1` | the simulator stops and says so |
| The NMI (interrupt 14) | the TRM says that nothing masks it; there is no source for it yet, and INTENABLE would mask it |
| `ret`, `retw` with a nonzero unused field; `rfdo`, `rfdd` | exception 0: objdump accepts the first two, LLVM does not; the others are for the chip's debug mode |
