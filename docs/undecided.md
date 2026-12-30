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
| Interrupt lines from the interrupt matrix | INTERRUPT shows a level-triggered interrupt and the NMI as long as the line is high; INTCLEAR does not clear them. An edge-triggered one stays until INTCLEAR; a second source on a line that is high is no new edge |
| CCOUNT of core 1 | begins at 0 when the core starts |
| Clocks | one for each instruction, also for one that ends in an exception; none for one that finds a window overflow, for entering an interrupt, and for the wait behind `rsync` and the like. CCOUNT has a written value at the clock of the `wsr` |
| When an interrupt comes | before the instruction behind the one that made it possible |
| `ritlb1`, `rdtlb1`, `witlb`, `wdtlb`: the access rights of the eight regions of 512 MiB | 4 bits for each region, for fetches and for loads and stores; 2 after a reset; `ritlb1` and `rdtlb1` also give the region's address. `core-isa.h` has this kind of region (`XCHAL_HAVE_MIMIC_CACHEATTR`) |
| FPU: the estimates of `div0.s`, `recip0.s`, `sqrt0.s`, `rsqrt0.s` | 7 bits, by the first 7 bits of the fraction (the roots: 6). They are the reciprocal in the middle of each range, except two that are 1 higher |
| FPU: `nexp01.s`, `mkdadj.s`, `mksadj.s`, `addexp.s`, `addexpm.s`, `divn.s`, `const.s` | what they do was worked out from what esp-emu answers. `src/cpu/exec/xtensa_fpu.c` describes it. The results of the library's division and roots do not depend on these steps being the same as on the chip: they are the right ones of IEEE 754 |
| FPU: which NaN a result has | of two operands the second; `madd.s`, `msub.s`: the number to add first, then the second factor. Always quiet. A new one is 0x7fc00000 |
| FPU: an integer from a NaN, or from a number that does not fit | 0; the nearest that fits |

## Not as esp-emu does it

`test/exception/differences.S`, `test/board/board.c` (with STOP_CORE1), `test/board/clock.c` and `test/boot/boot.c` have those marked with *.

| Topic | Here | esp-emu | Why |
|---|---|---|---|
| Load and store at an address below 0x3c000000 * | exceptions 28 and 29 | exception 3 at address 0, and none at 0x20000000 | ESP-IDF's guide "Fatal Errors": LoadProhibited and StoreProhibited for a NULL pointer. The TRM's address map begins at 0x3c000000 |
| A jump to such an address * | exception 20 | not tried | the same guide: InstrFetchProhibited |
| Other addresses without memory or device | the simulator stops and says so | not tried | a model may be missing here, and the program should not be blamed |
| `entry` with PS.WOE off or PS.EXCM on * | exception 0 | it moves the window | no document; `retw` has exception 0 there in esp-emu too |
| INTSET for interrupts that are not made by software * | nothing | also sets timers, edge-triggered ones and the NMI | TRM, "CPU Interrupts": software interrupts are those made by writing special registers; `core-isa.h` has two of them, 7 and 29 |
| `waiti` while an enabled interrupt waits whose level is too low * | the processor goes on waiting | the instruction ends without an interrupt | no document says that such an interrupt ends it |
| `break`, `break.n` * | an interrupt of level 6 with DEBUGCAUSE, nothing from level 6 on | stops for GDB, so it was not compared | `core-isa.h`: XCHAL_DEBUGLEVEL; `corebits.h`: DEBUGCAUSE |
| NMI (interrupt 14) while INTENABLE has it off | it comes, at PS.INTLEVEL 0 to 6 | it does not come | TRM 9.3.4: the NMI cannot be masked that way. At level 7 it does not come here or there: it is of level 7 in `core-isa.h`, `XCHAL_INT14_LEVEL` |
| Core 1 after its start: RUNSTALL and RESETING of SYSTEM_CORE_1_CONTROL_0 * | it stands still, and goes on or starts again | they do nothing | TRM, "System Registers": the names and descriptions of the three bits |
| CONFIGID0, CONFIGID1 | the values of `core-isa.h` | 0 | `core-isa.h` |
| MEMCTL | keeps what is written | reads 0 | `specreg.h` has the register; nothing here depends on it |
| Shifts with SAR 33 to 63 (only `wsr.sar` and `xsr.sar` can set that) | 64 bits move by SAR | another result | no document; compilers do not make it, and the random tests keep SAR at 32 or below |
| PS after a reset | 0x1f: interrupt level 15 and EXCM | 0x0f | no document; a program sets PS before it needs it |
| Reset of core 1 alone (bit 4), and the stall of a core through RTC_CNTL_OPTIONS0 and RTC_CNTL_SW_CPU_STALL * | the core starts at the reset vector; it stands still, and goes on. A core that is reset in a stall stands before its first instruction | not compared | TRM, "Low-power Management": the names and descriptions of the bits |
| Reset of core 0 alone (RTC_CNTL_OPTIONS0 bit 5) * | core 0 starts at the reset vector, with cause 0x0c; peripherals and core 1 go on | nothing | TRM, "Reset and Clock": CPU Reset |
| The clock of the CPU * | what SYSCLK_CONF and CPU_PER_CONF select, for CCOUNT and the timers of both cores too | always 240 MHz | TRM, "Reset and Clock", tables 7.2-1 and 7.2-2 |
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
| What the rights of a region forbid | nothing: they are kept and read back. No document was found that says what each value allows. The mask ROM sets them and starts with it |
| `ritlb0`, `rdtlb0`, `pitlb`, `pdtlb` | the simulator stops and says so. esp-emu does not have the first two, and its answers to the others fit no document |
| `iitlb`, `idtlb` | nothing, as in esp-emu |
| The caches | every access to the window of the flash sees what the address table says now. A program that forgets to invalidate the cache works here, and not on the chip |
| A program with bytes at both addresses of the same memory | the simulator says so and does not start, when they differ and neither is zero |
| A reset of the chip | the cores, the interrupt matrix and the peripherals start again; all RAM keeps its bytes, as TRM 7.1 says for every reset but the one of the whole chip |
| A clock of the CPU above `DEVICE_CPU_FREQ` | the CPU has `DEVICE_CPU_FREQ`, and the simulator says so |
| `rer`, `wer`: the registers of the debug units | reads are 0 and writes do nothing, as in esp-emu for the register that says whether a debugger is there. ESP-IDF asks for that one |
| Breakpoints of the processor: IBREAKENABLE, DBREAKC, ICOUNTLEVEL other than 0 | the simulator stops and says so |
| `rfi 0`, `rfi 1` | the simulator stops and says so |
| CCOUNT of core 1 while it is stalled | it goes on. No document was found, and esp-emu does not stall the core |
| Characters typed on the console | they reach UART0 in a build for several machines only |
| PWM on a pin, and chips on I2C | esp-emu has neither. `test/board/parts.expected` was checked by hand against `test/board/parts.c` |
| Bytes, half words and unaligned words from 0x40000000 on | they work. TRM 4.3.1: the instruction bus has only aligned words, anything else is an exception; esp-emu has exception 3 |
| `ret`, `retw` with a nonzero unused field; `rfdo`, `rfdd` | exception 0: objdump accepts the first two, LLVM does not; the others are for the chip's debug mode |
