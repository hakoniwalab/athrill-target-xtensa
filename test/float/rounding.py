#!/usr/bin/env python3
"""The values for rounding.c and the right results, worked out with fractions.

Usage: test/float/rounding.py [--seed <number>] [--count <random cases for each
operation>] <folder for rounding_cases.h> <expected file>

Each line has the operation, its three operands, and for the four roundings
(to nearest, to 0, up, down) the result and the flags of FSR. What the
instructions do is in IEEE 754, except the sign and the bits of a NaN and the
integer for a NaN: docs/undecided.md.
"""
import argparse
import math
import pathlib
import random
from fractions import Fraction

NEAREST, TO_ZERO, UP, DOWN = range(4)
INEXACT, UNDERFLOW, OVERFLOW, DIVISION, INVALID = (0x80, 0x100, 0x200, 0x400, 0x800)
SIGN, INFINITY, NAN = 0x80000000, 0x7f800000, 0x7fc00000


def is_nan(word):
    return word & ~SIGN > INFINITY


def is_infinite(word):
    return word & ~SIGN == INFINITY


def value(word):
    """The number, which is finite"""
    exponent = word >> 23 & 0xff
    fraction = word & 0x7fffff
    number = (Fraction(fraction | 0x800000) * Fraction(2) ** (exponent - 150) if exponent
              else Fraction(fraction) * Fraction(2) ** -149)
    return -number if word & SIGN else number


def round_integer(number, rounding, root=False):
    """number, or its square root, as an integer, and whether that is not exact"""
    if root:
        below = math.isqrt(math.floor(number))
        exact = below * below == number
        half = (Fraction(2 * below + 1, 2)) ** 2
        above_half, at_half = number > half, number == half
    else:
        below = math.floor(number)
        exact = below == number
        above_half, at_half = number - below > Fraction(1, 2), number - below == Fraction(1, 2)
    if exact:
        return below, False
    more = {NEAREST: above_half or (at_half and below % 2 == 1), UP: True, DOWN: False,
            TO_ZERO: number < 0}[rounding]
    return below + more, True


def rounded(number, rounding, zero_sign=0, root=False):
    """The word for a number, or for its square root, and the flags"""
    if number == 0:
        return zero_sign, 0
    sign = SIGN if number < 0 else 0
    if sign:
        rounding = {UP: DOWN, DOWN: UP}.get(rounding, rounding)
    number = abs(number)
    size = number.numerator.bit_length() - number.denominator.bit_length()
    size = size // 2 if root else size
    # the exponent of the lowest bit, so that the integer has 24 bits, or fewer near 0
    for low in range(max(size - 25, -149), 300):
        scaled = number / Fraction(2) ** (2 * low if root else low)
        if scaled < (1 << (48 if root else 24)):
            break
    integer, inexact = round_integer(scaled, rounding, root)
    tiny = scaled < (1 << (46 if root else 23))
    flags = (INEXACT | (UNDERFLOW if tiny else 0)) if inexact else 0
    word = integer if tiny else ((low + 150) << 23) + integer - 0x800000
    if word >= INFINITY:
        flags = OVERFLOW | INEXACT
        word = INFINITY - (rounding in (TO_ZERO, DOWN))
    return sign | word, flags


def nan(words):
    """The result when an operand is a NaN: the last of them in this order, made quiet"""
    last = [word for word in words if is_nan(word)][-1]
    signaling = any(is_nan(word) and not word & 0x400000 for word in words)
    return last | 0x400000, INVALID if signaling else 0


def total(a, b, c, rounding, order):
    """a * b + c"""
    if any(map(is_nan, (a, b, c))):
        return nan(order)
    sign = (a ^ b) & SIGN
    if is_infinite(a) or is_infinite(b):
        if 0 in (a & ~SIGN, b & ~SIGN) or (is_infinite(c) and c & SIGN != sign):
            return NAN, INVALID
        return sign | INFINITY, 0
    if is_infinite(c):
        return c, 0
    product = value(a) * value(b)
    zero = SIGN if rounding == DOWN else 0
    if product == 0 and value(c) == 0 and sign == c & SIGN:
        zero = sign
    return rounded(product + value(c), rounding, zero)


def negative(word):
    return word if is_nan(word) else word ^ SIGN


ONE = 0x3f800000


def add(a, b, c, rounding):
    return total(a, ONE, b, rounding, (a, b))


def sub(a, b, c, rounding):
    return total(a, ONE, negative(b), rounding, (a, b))


def mul(a, b, c, rounding):
    # a zero to add that never changes the sign
    zero = (a ^ b) & SIGN
    return total(a, b, zero, rounding, (a, b))


def madd(a, b, c, rounding):
    return total(a, b, c, rounding, (a, b, c))


def msub(a, b, c, rounding):
    return total(negative(a), b, c, rounding, (a, b, c))


def nan_of_sequence(a, b=0):
    """What the library's sequences make of a NaN is their own; esp-emu has the same."""
    flags = INVALID if any(is_nan(word) and not word & 0x400000 for word in (a, b)) else 0
    return (a if is_nan(a) else b ^ SIGN) | 0x400000, flags


def div(a, b, c, rounding):
    sign = (a ^ b) & SIGN
    if is_nan(a) or is_nan(b):
        return nan_of_sequence(a, b)
    if (is_infinite(a) and is_infinite(b)) or (a & ~SIGN == 0 and b & ~SIGN == 0):
        return NAN, INVALID
    if is_infinite(a):
        return sign | INFINITY, 0
    if b & ~SIGN == 0:
        return sign | INFINITY, DIVISION
    if is_infinite(b):
        return sign, 0
    return rounded(value(a) / value(b), rounding, sign)


def sqrt(a, b, c, rounding):
    if is_nan(a):
        return nan_of_sequence(0, a)
    if a & ~SIGN == 0:
        return a, 0
    if a & SIGN:
        return NAN, INVALID
    if is_infinite(a):
        return a, 0
    return rounded(value(a), rounding, root=True)


def to_integer(places, direction, smallest, largest):
    def convert(a, b, c, rounding):
        if is_nan(a):
            return 0, INVALID
        if is_infinite(a):
            return (smallest if a & SIGN else largest) & 0xffffffff, INVALID
        integer, inexact = round_integer(value(a) * 2 ** places, direction)
        if not smallest <= integer <= largest:
            return max(smallest, min(largest, integer)) & 0xffffffff, INVALID
        return integer & 0xffffffff, INEXACT if inexact else 0
    return convert


def from_integer(places, signed):
    def convert(a, b, c, rounding):
        number = a - (1 << 32) if signed and a & SIGN else a
        return rounded(Fraction(number, 2 ** places), rounding)
    return convert


def compare(true_for, quiet):
    def convert(a, b, c, rounding):
        signaling = any(is_nan(word) and not word & 0x400000 for word in (a, b))
        if is_nan(a) or is_nan(b):
            return int("?" in true_for), INVALID if signaling or not quiet else 0
        big = Fraction(2) ** 200
        a, b = ((-big if word & SIGN else big) if is_infinite(word) else value(word)
                for word in (a, b))
        return int(("<" if a < b else "=" if a == b else ">") in true_for), 0
    return convert


INT = (-1 << 31, (1 << 31) - 1)
UNSIGNED = (0, (1 << 32) - 1)
OPERATIONS = {
    "add": add, "sub": sub, "mul": mul, "madd": madd, "msub": msub, "div": div, "sqrt": sqrt,
    "round0": to_integer(0, NEAREST, *INT), "round15": to_integer(15, NEAREST, *INT),
    "trunc0": to_integer(0, TO_ZERO, *INT), "trunc1": to_integer(1, TO_ZERO, *INT),
    "floor0": to_integer(0, DOWN, *INT), "floor15": to_integer(15, DOWN, *INT),
    "ceil0": to_integer(0, UP, *INT), "ceil15": to_integer(15, UP, *INT),
    "utrunc0": to_integer(0, TO_ZERO, *UNSIGNED), "utrunc15": to_integer(15, TO_ZERO, *UNSIGNED),
    "float0": from_integer(0, True), "float15": from_integer(15, True),
    "ufloat0": from_integer(0, False), "ufloat15": from_integer(15, False),
    "un": compare("?", True), "oeq": compare("=", True), "ueq": compare("=?", True),
    "olt": compare("<", False), "ult": compare("<?", True),
    "ole": compare("<=", False), "ule": compare("<=?", True),
}
THREE = ("madd", "msub")
ONE_OPERAND = ("sqrt", "round", "trunc", "floor", "ceil", "utrunc", "float", "ufloat")
SPECIAL = (0, SIGN, 1, 0x80000001, 0x007fffff, 0x00800000, 0x3f000000, ONE, 0xbf800000, 0x3f800001,
           0x40400000, 0x4b800001, 0x4effffff, 0x4f000000, 0xcf000000, 0x4f800000, 0x7f7fffff,
           0xff7fffff, INFINITY, SIGN | INFINITY, 0x7fc00123, 0xffc00456, 0x7f800789)


def cases(random_cases, count):
    pick = random_cases.choice

    def word():
        kind = random_cases.randrange(4)
        any_word = random_cases.getrandbits(32)
        if kind == 0:
            return any_word
        if kind == 1:   # near 1
            return any_word & 0x807fffff | random_cases.randrange(120, 135) << 23
        if kind == 2:   # few bits: exact results and ties
            return any_word & 0x80700000 | random_cases.randrange(100, 160) << 23
        return any_word & 0x80ffffff    # near 0

    for operation in OPERATIONS:
        single = operation.rstrip("0123456789") in ONE_OPERAND
        if single:
            yield from ((operation, a, 0, 0) for a in SPECIAL)
        else:
            for _ in range(count // 2):
                yield (operation, pick(SPECIAL), pick(SPECIAL),
                       pick(SPECIAL) if operation in THREE else 0)
        for _ in range(count):
            yield (operation, word(), 0 if single else word(), word() if operation in THREE else 0)
        if operation in ("div", "mul"):     # results near the smallest and the largest numbers
            for _ in range(count):
                a, b = (random_cases.getrandbits(32) & 0x807fffff for _ in range(2))
                high = random_cases.randrange(1, 255)
                want = pick((*range(-26, 4), 253, 254, 255))
                low = (want + 127 - high) if operation == "mul" else (high + 127 - want)
                if 0 < low < 255:
                    yield (operation, a | high << 23, b | low << 23, 0)
        if operation in ("add", "sub"):     # nothing is left: the sign of the zero
            for a in (0, SIGN, 1, ONE, 0xff7fffff):
                yield from ((operation, a, b, 0) for b in (a, a ^ SIGN))
        if operation in ("madd", "msub"):
            for a in (0, SIGN, 1, ONE, 0xff7fffff):
                yield from ((operation, a, b, c) for b in (ONE, ONE | SIGN) for c in (a, a ^ SIGN))
        if operation in ("madd", "msub"):   # nearly nothing is left
            for _ in range(count):
                a, b = (random_cases.getrandbits(23) | random_cases.randrange(60, 190) << 23
                        for _ in range(2))
                near = rounded(value(a) * value(b), pick(range(4)))[0]
                yield (operation, a, b, near ^ (SIGN if operation == "madd" else 0))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=20)
    parser.add_argument("folder", type=pathlib.Path)
    parser.add_argument("expected", type=pathlib.Path)
    options = parser.parse_args()
    names = list(OPERATIONS)
    header = ["static const Operation operations[] = {",
              *(f"\tOPERATION({name})," for name in names), "};", "static const Case cases[] = {"]
    lines = []
    for operation, a, b, c in cases(random.Random(options.seed), options.count):
        number = names.index(operation)
        line = [number, a, b, c]
        for rounding in range(4):
            result, flags = OPERATIONS[operation](a, b, c, rounding)
            line += [result, flags]
        header.append("\t{%dU, 0x%08xU, 0x%08xU, 0x%08xU}," % (number, a, b, c))
        lines.append(" ".join(f"{word:08x}" for word in line))
    header.append("};")
    (options.folder / "rounding_cases.h").write_text("\n".join(header) + "\n")
    options.expected.write_text("\n".join([*lines, "end"]) + "\n")


if __name__ == "__main__":
    main()
