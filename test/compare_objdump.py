#!/usr/bin/env python3
"""Compare the decoder with the objdump of Espressif's Xtensa toolchain.

objdump runs as a separate program; only its output is read. The names, the
lengths and all operands have to agree.

  compare_objdump.py --dump DUMP --objdump OBJDUMP elf FILE...
      every instruction that objdump finds in the code of the files
  compare_objdump.py --dump DUMP --objdump OBJDUMP sweep [--count N]
      all 16-bit codes and N random codes of each kind, with what objdump
      knows and the decoder does not, and the other way round
  compare_objdump.py --dump DUMP --objdump OBJDUMP vectors FILE
      write FILE: a few codes of every instruction with objdump's text
  compare_objdump.py --dump DUMP check FILE
      the decoder against such a file, without objdump
"""
import argparse
import collections
import pathlib
import random
import re
import struct
import subprocess
import sys
import tempfile

BASE = 0x40000000
LINE = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f ]*)\t([^\t]*)(?:\t(.*))?$")
# What objdump knows and the decoder leaves out on purpose.
LEFT_OUT = {
    # Return from the debug mode of the chip, which has no debugger here.
    "rfdo", "rfdd",
}
# A field that the instructions do not use: the decoder wants the zero that
# the assembler writes there, objdump takes any value.
UNUSED_FIELD = {"ret": 0xf00, "retw": 0xf00, "ret.n": 0xf00, "retw.n": 0xf00}
# Registers without a name are no error of the decoder: the CPU decides.
REGISTER_ACCESS = {"rsr", "wsr", "xsr", "rur", "wur"}
SPECIAL = re.compile(r"(rsr|wsr|xsr|rur|wur)\.(.+)")


def length_of(code):
    op0 = code & 15
    return 3 if op0 < 8 else 2 if op0 < 14 else 4


def ask_decoder(dump, codes):
    """[(address, code)] to the text of the decoder."""
    text = "".join(f"{address:x} {code:x}\n" for address, code in codes)
    result = subprocess.run([dump], input=text, capture_output=True,
                            text=True, check=True).stdout.splitlines()
    if len(result) != len(codes):
        raise SystemExit("the decoder did not answer every code")
    return result


def disassemble(objdump, path, sections=()):
    """address -> (name, operands) of objdump."""
    options = ["-d"] + [word for name in sections for word in ("-j", name)]
    process = subprocess.Popen([objdump, *options, "-z", path],
                               stdout=subprocess.PIPE, text=True)
    for line in process.stdout:
        match = LINE.match(line.rstrip("\n"))
        if match and match.group(3).strip() and match.group(3) != ".byte":
            yield (int(match.group(1), 16), match.group(3).strip(),
                   match.group(4) or "")
    if process.wait():
        raise SystemExit("objdump failed")


def normal(name, operands):
    """objdump's text in the form of decoder_dump, special registers open."""
    words = []
    text = re.sub(r"\s*(<[^>]*>|\([^)]*\))", "", operands)
    for word in filter(None, (part.strip() for part in text.split(","))):
        if re.fullmatch(r"0x[0-9a-f]+", word):
            number = int(word, 16)
            # objdump writes a negative number with its 32 bits.
            word = str(number - (1 << 32) if number >> 31 else number)
        words.append(word)
    return name, words


class Comparison:
    def __init__(self):
        self.same = collections.Counter()
        self.left_out = collections.Counter()
        self.different = []
        self.unknown = collections.defaultdict(list)
        self.surplus = collections.defaultdict(list)
        # Numbers of the special registers, as objdump names them.
        self.registers = {}

    def operand_same(self, word, mine):
        if mine.startswith("@"):
            return re.fullmatch(r"[0-9a-f]+", word) is not None and \
                int(word, 16) == int(mine[1:], 16)
        if ":" in word:
            # all4, any4, all8, any8: objdump names the whole group.
            group = word.split(":")
            return mine in group and group == [
                f"b{int(group[0][1:]) + i}" for i in range(len(group))]
        return word == mine

    def one(self, code, name, operands, text):
        """TRUE when both agree."""
        name, words = normal(name, operands)
        mine_name, _, rest = text.partition(" ")
        mine = rest.split(",") if rest else []
        special = SPECIAL.fullmatch(name)
        if mine_name.startswith("?"):
            if name in LEFT_OUT or code & UNUSED_FIELD.get(name, 0):
                self.left_out[name] += 1
                return True
            self.unknown[special.group(1) if special else name].append(code)
            return False
        if special and mine_name == special.group(1):
            name = mine_name
            file = "sr" if name.endswith("sr") else "ur"
            register = mine.pop() if mine[-1].startswith(file) \
                else mine.pop(0)
            known = self.registers.setdefault((name, special.group(2)),
                                              register)
            if known != register:
                name = f"{special.group(0)} is {known} and"
        if name == mine_name and len(words) == len(mine) and \
                all(map(self.operand_same, words, mine)):
            self.same[name] += 1
            return True
        self.different.append(f"{code:08x}: objdump: {name} "
                              f"{','.join(words)}; decoder: {text}")
        return False

    def report(self):
        print(f"{sum(self.same.values())} codes agree, "
              f"{len(self.same)} instructions")
        for name, count in sorted(self.left_out.items()):
            print(f"left out on purpose: {name}: {count} codes")
        for name, codes in sorted(self.unknown.items()):
            print(f"only objdump: {name}: {len(codes)} codes, "
                  f"as {codes[0]:06x}")
        for name, codes in sorted(self.surplus.items()):
            print(f"only the decoder: {name}: {len(codes)} codes, "
                  f"as {codes[0]:06x}")
        print(f"{len(self.different)} codes differ")
        for line in self.different[:40]:
            print("  " + line)
        return bool(self.different or self.unknown or self.surplus)


def code_sections(data):
    """The code sections of a little-endian ELF32 file."""
    offset, = struct.unpack_from("<I", data, 32)
    size, count, names = struct.unpack_from("<HHH", data, 46)
    headers = [struct.unpack_from("<10I", data, offset + i * size)
               for i in range(count)]
    for header in headers:
        if header[1] == 1 and header[2] & 4:
            start = headers[names][4] + header[0]
            name = data[start:data.index(b"\0", start)].decode()
            yield name, header[3], data[header[4]:header[4] + header[5]]


def compare_elf(arguments):
    failed = False
    for path in arguments.files:
        result = Comparison()
        sections = list(code_sections(pathlib.Path(path).read_bytes()))
        ends = sorted((start, start + len(data)) for _, start, data in sections
                      if data)
        if any(one[1] > other[0] for one, other in zip(ends, ends[1:])):
            raise SystemExit(f"{path}: sections share addresses; link it")
        found = []
        for address, name, operands in disassemble(arguments.objdump, path):
            content = next(data[address - start:address - start + 4]
                           for _, start, data in sections
                           if start <= address < start + len(data))
            code = int.from_bytes(content, "little")
            code &= (1 << 8 * length_of(code)) - 1
            found.append((address, code, name, operands))
        texts = ask_decoder(arguments.dump, [item[:2] for item in found])
        for (_, code, name, operands), text in zip(found, texts):
            result.one(code, name, operands, text)
        print(pathlib.Path(path).name)
        failed |= result.report()
    return failed


def write_object(path, codes):
    """An object file with each code at a symbol of its own.

    objdump starts anew at each symbol, so that no code is lost behind one
    of another length. Returns the addresses.
    """
    text = bytearray()
    symbols = bytearray(16)
    addresses = []
    for index, code in enumerate(codes):
        start = len(text) + index % 4
        text += bytes(index % 4) + code.to_bytes(4, "little") + \
            bytes(8 - index % 4)
        addresses.append(BASE + start)
        symbols += struct.pack("<IIIBBH", 1, start, 0, 0x12, 0, 1)
    names = b"\0.text\0.symtab\0.strtab\0"
    strings = b"\0s\0"
    parts = [b"", bytes(text), bytes(symbols), strings, names]
    offsets = []
    position = 52
    for part in parts:
        offsets.append(position)
        position += len(part) + -len(part) % 4
    rows = [(0,) * 10,
            (1, 1, 6, BASE, offsets[1], len(text), 0, 0, 4, 0),
            (7, 2, 0, 0, offsets[2], len(symbols), 3, 1, 4, 16),
            (15, 3, 0, 0, offsets[3], len(strings), 0, 0, 1, 0),
            (15, 3, 0, 0, offsets[4], len(names), 0, 0, 1, 0)]
    header = b"\x7fELF\1\1\1" + bytes(9) + struct.pack(
        "<HHIIIIIHHHHHH", 1, 94, 1, 0, 0, position, 0x300, 52, 0, 0, 40, 5, 4)
    path.write_bytes(header + b"".join(
        part + bytes(-len(part) % 4) for part in parts) +
        b"".join(struct.pack("<10I", *row) for row in rows))
    return addresses


def table_codes(count, generator):
    """Codes of every instruction in the decoder's table."""
    table = pathlib.Path(__file__).resolve().parents[1] / \
        "src/cpu/decoder/xtensa_instructions.c"
    codes = []
    for name, mask, match in re.findall(
            r'\{"([^"]+)", 0x([0-9a-f]+)U, 0x([0-9a-f]+)U', table.read_text()):
        mask, match = int(mask, 16), int(match, 16)
        if name in REGISTER_ACCESS:
            # Most numbers have no register; the sweep covers the others.
            codes += [match | (3 << 8 | 4 << 4) if name[1:] == "sr" else
                      match | (0x3e70 if name == "rur" else 0xe740)]
            continue
        for _ in range(count if mask != 0xffffff else 1):
            codes.append(match | generator.getrandbits(32) & ~mask &
                         (1 << 8 * length_of(match)) - 1)
    return codes


def sweep_codes(count, generator):
    codes = table_codes(8 * count, generator)
    codes += [op0 | rest << 4 for op0 in range(8, 14) for rest in range(4096)]
    for op0 in (0, 3, 4):
        # op1, op2, r and t in full, s at random.
        for rest in range(65536):
            for _ in range(count):
                codes.append(op0 | (rest & 15) << 4 |
                             generator.randrange(16) << 8 | (rest >> 4) << 12)
    # Fields of op0 = 0 that hold more of the operation.
    for op2, op1 in ((0, 0), (4, 0), (5, 0), (0, 1), (15, 1), (14, 3), (15, 3),
                     (15, 10), (7, 0), (1, 3), (0, 3), (6, 1)):
        codes += [rest << 4 | op1 << 16 | op2 << 20 for rest in range(4096)]
    for op0 in (1, 2, 5, 6, 7):
        codes += [op0 | generator.getrandbits(20) << 4
                  for _ in range(20000 * count)]
    for op0 in (14, 15):
        codes += [op0 | generator.getrandbits(28) << 4
                  for _ in range(100000 * count)]
    return codes


def run_objdump(arguments, codes):
    with tempfile.TemporaryDirectory() as directory:
        path = pathlib.Path(directory) / "codes.o"
        addresses = write_object(path, codes)
        wanted = dict(zip(addresses, range(len(codes))))
        answers = [None] * len(codes)
        for address, name, operands in disassemble(arguments.objdump, path):
            if address in wanted:
                answers[wanted[address]] = name, operands
    short = [code & (1 << 8 * length_of(code)) - 1 for code in codes]
    texts = ask_decoder(arguments.dump, list(zip(addresses, codes)))
    return addresses, short, answers, texts


def compare_sweep(arguments):
    generator = random.Random(arguments.seed)
    codes = sweep_codes(arguments.count, generator)
    _, short, answers, texts = run_objdump(arguments, codes)
    result = Comparison()
    neither = unnamed = 0
    for code, answer, text in zip(short, answers, texts):
        if answer is not None:
            result.one(code, *answer, text)
        elif text.startswith("?"):
            neither += 1
        elif text.split(" ")[0] in REGISTER_ACCESS:
            unnamed += 1
        else:
            result.surplus[text.split(" ")[0]].append(code)
    print(f"{len(codes)} codes, {neither} of them unknown to both, "
          f"{unnamed} with a special register that objdump does not name")
    for (name, register), number in sorted(result.registers.items()):
        if arguments.registers:
            print(f"{name} {register} {number}")
    return result.report()


def write_vectors(arguments):
    codes = table_codes(4, random.Random(arguments.seed))
    addresses, short, answers, _ = run_objdump(arguments, codes)
    lines = ["# address, code, name and operands of Espressif's objdump. "
             "Written by test/compare_objdump.py vectors.\n"]
    for address, code, answer in zip(addresses, short, answers):
        if answer is None:
            raise SystemExit(f"objdump does not know {code:x}")
        words = re.sub(r"\s*<[^>]*>", "", answer[1])
        lines.append(f"{address:x} {code:x} {answer[0]} {words}".rstrip() +
                     "\n")
    pathlib.Path(arguments.file).write_text("".join(lines))
    print(f"{len(codes)} codes")
    return False


def check_vectors(arguments):
    result = Comparison()
    rows = [line.split(None, 3) for line in
            pathlib.Path(arguments.file).read_text().splitlines()[1:]]
    codes = [(int(row[0], 16), int(row[1], 16)) for row in rows]
    texts = ask_decoder(arguments.dump, codes)
    for (_, code), row, text in zip(codes, rows, texts):
        result.one(code, row[2], row[3] if len(row) > 3 else "", text)
    return result.report()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dump", required=True)
    parser.add_argument("--objdump")
    commands = parser.add_subparsers(dest="command", required=True)
    elf = commands.add_parser("elf")
    elf.add_argument("files", nargs="+")
    elf.set_defaults(run=compare_elf)
    sweep = commands.add_parser("sweep")
    sweep.add_argument("--count", type=int, default=2)
    sweep.add_argument("--seed", type=int, default=1)
    sweep.add_argument("--registers", action="store_true")
    sweep.set_defaults(run=compare_sweep)
    vectors = commands.add_parser("vectors")
    vectors.add_argument("--seed", type=int, default=1)
    vectors.add_argument("file")
    vectors.set_defaults(run=write_vectors)
    check = commands.add_parser("check")
    check.add_argument("file")
    check.set_defaults(run=check_vectors)
    arguments = parser.parse_args()
    if arguments.command != "check" and not arguments.objdump:
        parser.error("--objdump is needed")
    sys.exit(arguments.run(arguments))


if __name__ == "__main__":
    main()
