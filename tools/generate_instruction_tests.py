#!/usr/bin/env python3
"""Writes test/instructions/instructions.S: random short programs.

Usage: tools/generate_instruction_tests.py [--seed <n>] [--blocks <n>] <file>

Each block loads all registers with random values, executes a few random
instructions, and stores the registers and 64 bytes of memory. At the end the
program prints one line for each block. The same program runs on another
simulator (test/instructions/make_expected.py), whose results are the
expected ones.
"""
import argparse
import random

LENGTH = 8  # instructions in a block, helpers not counted
MEMORY = 64  # bytes at a1, which no instruction changes

THREE = ("add sub and or xor addx2 addx4 addx8 subx2 subx4 subx8 min max minu "
         "maxu moveqz movnez movltz movgez mull muluh mulsh mul16s mul16u salt "
         "saltu src add.n").split()
TWO = "neg abs sll srl sra nsa nsau mov.n".split()
BRANCH_TWO = "beq bne blt bge bltu bgeu bany bnone ball bnall bbc bbs".split()
BRANCH_ZERO = "beqz bnez bltz bgez beqz.n bnez.n".split()
SIGNED_CONSTANTS = (-1, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256)
UNSIGNED_CONSTANTS = (32768, 65536) + SIGNED_CONSTANTS[2:]
HALVES = "ll hl lh hh".split()
SPECIAL = "sar br acclo acchi m0 m1 m2 m3 scompare1".split()
BITS = {"sar": 0x3f, "br": 0xffff, "acchi": 0xff}
VALUES = (0, 1, 2, 31, 32, 0xffffffff, 0x7fffffff, 0x80000000, 0x8000, 0x7fff,
          0xffff, 0xffff8000)


class Writer:
    def __init__(self, seed):
        self.random = random.Random(seed)
        self.lines = []
        self.label = 0

    def put(self, text):
        self.lines.append("\t" + text)

    def one(self, choices):
        return self.random.choice(choices)

    def any(self):
        return f"a{self.random.randrange(16)}"

    def free(self):
        """A register that may change"""
        return self.one([f"a{n}" for n in range(16) if n != 1])

    def number(self, low, high):
        return self.random.randint(low, high)

    def value(self):
        kind = self.random.randrange(4)
        if kind == 0:
            return self.one(VALUES)
        if kind == 1:
            return self.random.randrange(-256, 256) & 0xffffffff
        return self.random.getrandbits(32)

    def new_label(self):
        self.label += 1
        return f".L{self.label}"

    def simple(self, in_loop=False):
        """One instruction that goes on behind it"""
        n = self.number
        kind = self.random.randrange(26)
        if in_loop and kind == 20:  # not allowed at the end of a loop
            kind = 21
        if kind < 7:
            self.put(f"{self.one(THREE)} {self.free()}, {self.any()}, {self.any()}")
        elif kind < 9:
            self.put(f"{self.one(TWO)} {self.free()}, {self.any()}")
        elif kind == 9:
            self.put(self.one((
                f"addi {self.free()}, {self.any()}, {n(-128, 127)}",
                f"addi.n {self.free()}, {self.any()}, {self.one([-1] + list(range(1, 16)))}",
                f"addmi {self.free()}, {self.any()}, {n(-128, 127) * 256}",
                f"movi {self.free()}, {n(-2048, 2047)}",
                f"movi.n {self.free()}, {n(-32, 95)}")))
        elif kind == 10:
            self.put(self.one((
                f"slli {self.free()}, {self.any()}, {n(1, 31)}",
                f"srli {self.free()}, {self.any()}, {n(0, 15)}",
                f"srai {self.free()}, {self.any()}, {n(0, 31)}",
                f"extui {self.free()}, {self.any()}, {n(0, 15)}, {n(1, 16)}",
                f"sext {self.free()}, {self.any()}, {n(7, 22)}",
                f"clamps {self.free()}, {self.any()}, {n(7, 22)}")))
        elif kind == 11:
            self.put(self.one((f"ssai {n(0, 31)}", *(
                f"{name} {self.any()}" for name in ("ssl", "ssr", "ssa8l", "ssa8b")))))
        elif kind == 12:
            divisor = self.free()
            self.put(f"movi {divisor}, {self.one((-1, 1, 3, -7, n(2, 2047), n(-2048, -2)))}")
            self.put(f"{self.one(('quos', 'quou', 'rems', 'remu'))} {self.free()}, "
                     f"{self.any()}, {divisor}")
        elif kind in (13, 14):
            self.memory()
        elif kind == 15:
            self.boolean()
        elif kind in (16, 17, 18):
            self.mac16()
        elif kind == 19:
            name = self.one(SPECIAL)
            change = "rsr" if name == "sar" else self.one(("rsr", "xsr"))
            self.put(f"{change}.{name} {self.free()}")
        elif kind == 20:
            self.other()
        else:
            name = self.one(THREE)
            register = self.free()
            self.put(f"{name} {register}, {register}, {self.any()}")

    def memory(self):
        n = self.number
        base = self.one([f"a{k}" for k in range(16) if k != 1])
        start = n(0, 3)
        self.put(f"addi {base}, a1, {start}")
        name, size = self.one((("l8ui", 1), ("l16ui", 2), ("l16si", 2), ("l32i", 4),
                               ("s8i", 1), ("s16i", 2), ("s32i", 4), ("l32i.n", 4),
                               ("s32i.n", 4), ("l32ai", 4), ("s32ri", 4), ("s32c1i", 4)))
        if name in ("l32ai", "s32ri", "s32c1i"):
            self.put(f"mov.n {base}, a1")
            start = 0
        offset = size * n(0, (MEMORY - 4 - start) // size)
        if name.endswith(".n"):
            offset = min(offset, 56)
        register = self.free()
        if name == "s32c1i" and self.random.random() < 0.6:
            other = self.free()
            self.put(f"l32i {other}, a1, {offset}")
            self.put(f"wsr.scompare1 {other}")
            self.put(f"mov.n {base}, a1")
        self.put(f"{name} {register}, {base}, {offset}")

    def other(self):
        kind = self.random.randrange(5)
        if kind == 0:
            self.put(self.one(("memw", "extw", "isync", "dsync", "esync", "rsync", "excw",
                               "nop", "nop.n")))
        elif kind == 1:
            self.put(f"wur.threadptr {self.any()}")
            self.put(f"rur.threadptr {self.free()}")
        elif kind == 2:
            level = self.free()
            self.put(f"rsil {level}, {self.number(0, 15)}")
            self.put(f"rsil {level}, 15")
        elif kind == 3:
            # Registers of this window through another one; a1 is not among them.
            steps = self.number(1, 3)
            self.put(f"rotw {steps}")
            self.put(f"addi a{self.number(0, 15 - 4 * steps)}, a{self.number(0, 15 - 4 * steps)}, "
                     f"{self.number(-128, 127)}")
            self.put(f"rotw -{steps}")
        else:
            function, end = self.new_label(), self.new_label()
            ret = self.one(("ret", "ret.n"))
            if self.random.random() < 0.5:
                self.put(f"call0 {function}")
            else:
                self.put(f"call0 {function}")
                self.put(f"addi a0, a0, {self.number(0, 100)}")
            self.put(f"j {end}")
            self.put(".balign 4")
            self.lines.append(f"{function}:")
            self.put(f"xor a{self.number(2, 15)}, {self.any()}, a0")
            self.put(ret)
            self.lines.append(f"{end}:")

    def boolean(self):
        b = [self.random.randrange(16) for _ in range(3)]
        four = 4 * self.random.randrange(4)
        eight = 8 * self.random.randrange(2)
        self.put(self.one((
            *(f"{name} b{b[0]}, b{b[1]}, b{b[2]}"
              for name in ("andb", "andbc", "orb", "orbc", "xorb")),
            *(f"{name} b{b[0]}, " + ":".join(f"b{four + k}" for k in range(4))
              for name in ("any4", "all4")),
            *(f"{name} b{b[0]}, " + ":".join(f"b{eight + k}" for k in range(8))
              for name in ("any8", "all8")),
            *(f"{name} {self.free()}, {self.any()}, b{b[0]}" for name in ("movt", "movf")))))

    def mac16(self):
        half = self.one(HALVES)
        first = f"m{self.number(0, 1)}"
        second = f"m{self.number(2, 3)}"
        kind = self.random.randrange(8)
        if kind == 0:
            self.put(f"umul.aa.{half} {self.any()}, {self.any()}")
        elif kind < 6:
            operands = self.one(("aa", "ad", "da", "dd"))
            left = self.any() if operands[0] == "a" else first
            right = self.any() if operands[1] == "a" else second
            self.put(f"{self.one(('mul', 'mula', 'muls'))}.{operands}.{half} {left}, {right}")
        else:
            base = self.free()
            self.put(f"addi {base}, a1, {4 * self.number(1, 14)}")
            move = self.one(("ldinc", "lddec"))
            to = f"m{self.number(0, 3)}"
            if kind == 6:
                self.put(f"{move} {to}, {base}")
            else:
                operands = self.one(("da", "dd"))
                right = self.any() if operands == "da" else second
                self.put(f"mula.{operands}.{half}.{move} {to}, {base}, {first}, {right}")

    def branch(self):
        end = self.new_label()
        kind = self.random.randrange(5)
        if kind == 0:
            self.put(f"{self.one(BRANCH_TWO)} {self.any()}, {self.any()}, {end}")
        elif kind == 1:
            self.put(f"{self.one(BRANCH_ZERO)} {self.any()}, {end}")
        elif kind == 2:
            name, constants = self.one((
                ("beqi", SIGNED_CONSTANTS), ("bnei", SIGNED_CONSTANTS),
                ("blti", SIGNED_CONSTANTS), ("bgei", SIGNED_CONSTANTS),
                ("bltui", UNSIGNED_CONSTANTS), ("bgeui", UNSIGNED_CONSTANTS)))
            self.put(f"{name} {self.any()}, {self.one(constants)}, {end}")
        elif kind == 3:
            self.put(f"{self.one(('bbci', 'bbsi'))} {self.any()}, {self.number(0, 31)}, {end}")
        else:
            self.put(f"{self.one(('bt', 'bf'))} b{self.number(0, 15)}, {end}")
        self.put(self.one(("addi", "addmi")) + f" {self.free()}, {self.any()}, 0")
        self.simple()
        self.lines.append(f"{end}:")

    def loop(self):
        """Sometimes with a branch out of it, or one as its last instruction"""
        end = self.new_label()
        count = self.free()
        name = self.one(("loop", "loopnez", "loopgtz"))
        self.put(f"movi {count}, {self.number(1 if name == 'loop' else -3 if name == 'loopgtz' else 0, 5)}")
        # The first instruction of the body must not cross a 4-byte border.
        begin = self.new_label()
        self.put(f"j {begin}")
        self.put(".balign 4")
        self.put(".space 1")
        self.lines.append(f"{begin}:")
        self.put(f"{name} {count}, {end}")
        self.simple(in_loop=True)
        kind = self.random.randrange(4)
        if kind == 0:
            self.put(f"beqz {self.any()}, {end}")
        elif kind == 1:
            out = self.new_label()
            self.put(f"bltz {self.any()}, {out}")
            self.simple(in_loop=True)
            self.lines.append(f"{end}:")
            self.simple(in_loop=True)
            self.lines.append(f"{out}:")
            return
        else:
            self.simple(in_loop=True)
        self.lines.append(f"{end}:")

    def block(self, number):
        state = [self.value() for _ in range(16)]
        special = [self.value() & BITS.get(name, 0xffffffff) for name in SPECIAL]
        special[0] = self.number(0, 32)  # above that, shifts are not defined (docs/undecided.md)
        memory = [self.value() for _ in range(MEMORY // 4)]
        self.lines.append("\t.section .rodata")
        self.lines.append(f"input{number}:")
        for word in special + memory + state:
            self.put(f".word 0x{word:08x}")
        self.lines.append("\t.section .text")
        self.lines.append(f"block{number}:")
        self.put("rsr.misc2 a0")
        for i, name in enumerate(SPECIAL):
            self.put(f"l32i a2, a0, {4 * i}")
            self.put(f"wsr.{name} a2")
        self.put("rsr.misc3 a1")
        place = 4 * len(SPECIAL)
        for i in range(len(memory)):
            self.put(f"l32i a2, a0, {place + 4 * i}")
            self.put(f"s32i a2, a1, {4 * i}")
        place += MEMORY
        for i in range(2, 16):
            self.put(f"l32i a{i}, a0, {place + 4 * i}")
        self.put("addmi a0, a0, 256")
        self.put("wsr.misc2 a0")
        self.put("addmi a0, a0, -256")
        self.put(f"l32i a0, a0, {place}")
        for _ in range(LENGTH):
            kind = self.random.randrange(10)
            if kind == 0:
                self.loop()
            elif kind < 3:
                self.branch()
            else:
                self.simple()
        # a0 goes to MISC0, and is then the place for the results
        self.put("wsr.misc0 a0")
        self.put("rsr.misc1 a0")
        for i in range(2, 16):
            self.put(f"s32i a{i}, a0, {4 * i}")
        self.put("rsr.misc0 a2")
        self.put("s32i a2, a0, 0")
        self.put(f"movi a2, {number}")
        self.put("s32i a2, a0, 4")
        for i, name in enumerate(SPECIAL + ["lcount"]):
            self.put(f"rsr.{name} a2")
            self.put(f"s32i a2, a0, {64 + 4 * i}")
        place = 64 + 4 * (len(SPECIAL) + 1)
        for i in range(MEMORY // 4):
            self.put(f"l32i a2, a1, {4 * i}")
            self.put(f"s32i a2, a0, {place + 4 * i}")
        self.put("addmi a0, a0, 256")
        self.put("wsr.misc1 a0")


START = """\
/* Generated by tools/generate_instruction_tests.py {arguments} */
	.section .text.entry, "ax"
	.global _start
_start:
	j	start
	.section .text
	.literal_position
	.align 4
start:
	movi	a2, 0xf			/* no window exceptions, no exception mode: loops work */
	wsr.ps	a2
	rsync
	movi	a2, results
	wsr.misc1	a2
	movi	a2, input0
	wsr.misc2	a2
	movi	a2, memory
	wsr.misc3	a2
	movi	a0, block0
	jx	a0
	.begin	no-transform
"""

END = """\
	.end	no-transform
	.global	finished
finished:
	movi	a2, print
	jx	a2
	.section .rodata
	.align 4
	.global	words, blocks
words:	.word {words}
blocks:	.word {blocks}
	.section .bss
	.align 4
memory:	.space {memory}
	.align 16
	.global	results
results:	.space 256 * {blocks}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--blocks", type=int, default=200)
    parser.add_argument("file")
    options = parser.parse_args()
    writer = Writer(options.seed)
    for number in range(options.blocks):
        writer.block(number)
    # Each block's input takes 256 bytes, so that a pointer can move with one instruction.
    lines = []
    for line in writer.lines:
        lines.append(line)
        if line == "\t.section .rodata":
            lines.append("\t.balign 256")
    words = 16 + len(SPECIAL) + 1 + MEMORY // 4
    text = START.format(arguments=f"--seed {options.seed} --blocks {options.blocks}")
    text += "\n".join(lines) + "\n"
    text += END.format(words=words, blocks=options.blocks, memory=MEMORY)
    with open(options.file, "w") as file:
        file.write(text)


if __name__ == "__main__":
    main()
