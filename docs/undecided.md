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

## Not here

| Topic | What happens |
|---|---|
| Breakpoints of the processor: IBREAKENABLE, DBREAKC, ICOUNTLEVEL other than 0 | the simulator stops and says so |
| `rfi 0`, `rfi 1` | the simulator stops and says so |
| The NMI (interrupt 14) | the TRM says that nothing masks it; there is no source for it yet, and INTENABLE would mask it |
| `ret`, `retw` with a nonzero unused field; `rfdo`, `rfdd` | exception 0: objdump accepts the first two, LLVM does not; the others are for the chip's debug mode |
