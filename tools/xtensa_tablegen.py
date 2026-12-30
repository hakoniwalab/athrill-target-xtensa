#!/usr/bin/env python3
"""Read the instruction definitions in LLVM's Xtensa TableGen files.

This is not a TableGen. It reads the forms those files use: classes with
parameters, let, foreach, defvar, bit ranges, string pasting and !mul. It
stops with an error at anything else that an instruction depends on, so that
a new form cannot be lost without a word.

Usage: xtensa_tablegen.py <directory with the .td files> [more.td ...]
prints how many instructions each feature has.
"""
import collections
import pathlib
import re
import sys

ROOT_CLASS = "XtensaInst"
TOKEN = re.compile(r"""
    (?P<space>\s+|//[^\n]*|/\*.*?\*/)
  | (?P<code>\[\{.*?\}\])
  | (?P<string>"(?:\\.|[^"\\])*")
  | (?P<number>0x[0-9A-Fa-f]+|0b[01]+|\d+)
  | (?P<name>[A-Za-z_][A-Za-z_0-9]*)
  | (?P<bang>![A-Za-z_]+)
  | (?P<mark>\.\.\.|[{}()\[\]<>;:,=\-#$?@.])
""", re.VERBOSE | re.DOTALL)
OPEN = {"{": "}", "(": ")", "[": "]", "<": ">"}

Token = collections.namedtuple("Token", "kind text line")
Class = collections.namedtuple("Class", "name parameters parents lets body scope")
# One operand: its kind (a register class or an immediate of the .td files),
# its name, and for every bit of its value the bit of the instruction.
Operand = collections.namedtuple("Operand", "kind name bits output")
Instruction = collections.namedtuple(
    "Instruction", "name mnemonic assembly size mask match operands "
    "features tied fields loose may_load may_store")


class Reference(collections.namedtuple("Reference", "field bit")):
    """A bit that takes the value of a bit of another field."""


class Error(Exception):
    pass


def tokenize(text, path):
    tokens = []
    position = 0
    line = 1
    while position < len(text):
        match = TOKEN.match(text, position)
        if not match:
            raise Error(f"{path}:{line}: cannot read {text[position:][:20]!r}")
        if match.lastgroup != "space":
            tokens.append(Token(match.lastgroup, match.group(),
                                f"{path.name}:{line}"))
        line += match.group().count("\n")
        position = match.end()
    return tokens


class Stream:
    def __init__(self, tokens):
        self.tokens = tokens
        self.position = 0

    def peek(self, ahead=0):
        index = self.position + ahead
        return self.tokens[index].text if index < len(self.tokens) else None

    def next(self):
        self.position += 1
        return self.tokens[self.position - 1]

    def accept(self, text):
        if self.peek() == text:
            self.position += 1
            return True
        return False

    def expect(self, text):
        token = self.next()
        if token.text != text:
            raise Error(f"{token.line}: {text!r} expected, not {token.text!r}")

    def until(self, *ends):
        """Tokens up to one of the ends outside all brackets, not included."""
        start = self.position
        depth = []
        while self.position < len(self.tokens):
            text = self.peek()
            if not depth and text in ends:
                return self.tokens[start:self.position]
            if text in OPEN:
                depth.append(OPEN[text])
            elif depth and text == depth[-1]:
                depth.pop()
            self.position += 1
        raise Error(f"{self.tokens[start].line}: no {ends}")

    def inside(self, opening):
        """The tokens between a bracket and its partner."""
        self.expect(opening)
        content = self.until(OPEN[opening])
        self.expect(OPEN[opening])
        return content


def split(tokens, separator=","):
    parts = []
    stream = Stream(tokens + [Token("mark", separator, "")])
    while stream.position < len(stream.tokens):
        parts.append(stream.until(separator))
        stream.expect(separator)
    return parts if tokens else []


def number(text):
    return int(text, 0)


def string(text):
    return text[1:-1].replace("\\t", "\t").replace('\\"', '"')


class Reader:
    def __init__(self):
        self.classes = {}
        self.instructions = []
        self.skipped = collections.Counter()

    def read(self, path):
        self.directory = path.parent
        self.statements(Stream(tokenize(path.read_text(), path)), {}, [])

    # Statements

    def statements(self, stream, scope, lets):
        while stream.peek() is not None:
            self.statement(stream, scope, lets)

    def block_or_statement(self, stream, scope, lets):
        if stream.peek() == "{":
            self.statements(Stream(stream.inside("{")), scope, lets)
        else:
            self.statement(stream, scope, lets)

    def statement(self, stream, scope, lets):
        token = stream.next()
        word = token.text
        if word == "include":
            path = self.directory / string(stream.next().text)
            # LLVM's own target-independent files are not here.
            if path.is_file():
                self.read(path)
        elif word == "class":
            self.class_statement(stream, scope, lets)
        elif word == "def":
            self.def_statement(stream, scope, lets)
        elif word == "defm":
            stream.until(";")
            stream.expect(";")
            self.skipped["defm"] += 1
        elif word == "let":
            assignments = stream.until("in")
            stream.expect("in")
            added = [self.assignment(part, scope)
                     for part in split(assignments)]
            self.block_or_statement(stream, scope, lets + added)
        elif word == "defvar":
            name = stream.next().text
            stream.expect("=")
            scope[name] = self.value(stream.until(";"), scope)
            stream.expect(";")
        elif word == "foreach":
            name = stream.next().text
            stream.expect("=")
            values = stream.until("in")
            stream.expect("in")
            start = stream.position
            for value in self.foreach_values(values):
                stream.position = start
                self.block_or_statement(stream, {**scope, name: value}, lets)
        else:
            raise Error(f"{token.line}: unknown statement {word!r}")

    @staticmethod
    def foreach_values(tokens):
        braces = tokens[0].text == "{"
        texts = [token.text for token in (tokens[1:-1] if braces else tokens)]
        if braces and "-" not in texts and "..." not in texts:
            return [number(text) for text in texts if text != ","]
        if len(texts) == 3 and texts[1] in ("-", "..."):
            return range(number(texts[0]), number(texts[2]) + 1)
        raise Error(f"{tokens[0].line}: unknown foreach")

    def assignment(self, tokens, scope):
        """name or name{high-low} = value, kept with the scope it is in."""
        name = tokens[0].text
        stream = Stream(tokens[1:])
        bits = stream.inside("{") if stream.peek() == "{" else None
        stream.expect("=")
        return name, bits, stream.tokens[stream.position:], scope

    def parents(self, stream):
        result = []
        while True:
            name = stream.next().text
            arguments = split(stream.inside("<")) \
                if stream.peek() == "<" else []
            result.append((name, arguments))
            if not stream.accept(","):
                return result

    def body(self, stream):
        if stream.accept(";"):
            return []
        return stream.inside("{")

    def class_statement(self, stream, scope, lets):
        name = stream.next().text
        parameters = []
        if stream.peek() == "<":
            for part in split(stream.inside("<")):
                texts = [token.text for token in part]
                default = None
                if "=" in texts:
                    equal = texts.index("=")
                    default = part[equal + 1:]
                    part = part[:equal]
                parameters.append((part[-1].text, default))
        parents = self.parents(stream) if stream.accept(":") else []
        self.classes[name] = Class(name, parameters, parents, lets,
                                   self.body(stream), dict(scope))

    def def_statement(self, stream, scope, lets):
        name_tokens = stream.until(":", ";", "{")
        if not name_tokens:
            stream.until(";")
            stream.expect(";")
            self.skipped["patterns and aliases"] += 1
            return
        name = str(self.paste(name_tokens, scope, names=True))
        parents = self.parents(stream) if stream.accept(":") else []
        body = self.body(stream)
        if not any(self.is_instruction(parent) for parent, _ in parents):
            self.skipped["other definitions"] += 1
            return
        fields = {"features": []}
        for parent, arguments in parents:
            self.inherit(fields, parent, arguments, scope)
        for let in lets:
            self.assign(fields, *let)
        self.run_body(fields, body, scope)
        if fields.get("isPseudo") == 1 or fields.get("isCodeGenOnly") == 1:
            self.skipped["pseudo instructions"] += 1
            return
        self.instructions.append(self.instruction(name, fields))

    def is_instruction(self, name):
        if name == ROOT_CLASS:
            return True
        found = self.classes.get(name)
        return found is not None and any(self.is_instruction(parent)
                                         for parent, _ in found.parents)

    # Evaluation

    def inherit(self, fields, name, arguments, scope):
        if name == "Requires":
            fields["features"] = [token.text for token in arguments[0]
                                  if token.kind == "name"]
            return
        found = self.classes.get(name)
        if found is None:
            if name != "Instruction":
                raise Error(f"class {name} is not defined")
            return
        local = dict(found.scope)
        if len(arguments) > len(found.parameters):
            raise Error(f"too many arguments for {name}")
        for index, (parameter, default) in enumerate(found.parameters):
            if index < len(arguments):
                local[parameter] = self.value(arguments[index], scope)
            elif default is not None:
                local[parameter] = self.value(default, local)
            else:
                raise Error(f"{name}: no value for {parameter}")
        for parent, parent_arguments in found.parents:
            self.inherit(fields, parent, parent_arguments, local)
        for let in found.lets:
            self.assign(fields, *let)
        self.run_body(fields, found.body, local)

    def run_body(self, fields, body, scope):
        stream = Stream(body)
        while stream.peek() is not None:
            word = stream.next()
            if word.text == "let":
                tokens = stream.until(";")
                self.assign(fields, *self.assignment(tokens, scope))
            elif word.text in ("field", "bits"):
                if word.text == "field":
                    stream.expect("bits")
                width = number(stream.inside("<")[0].text)
                name = stream.next().text
                fields[name] = [None] * width
                if stream.accept("="):
                    raise Error(f"{word.line}: value of a new field")
            else:
                raise Error(f"{word.line}: {word.text!r} in a definition")
            stream.expect(";")

    def assign(self, fields, name, bits, value, scope):
        current = fields.get(name)
        if name == "Predicates":
            fields["features"] = [token.text for token in value
                                  if token.kind == "name"]
        elif not isinstance(current, list):
            if bits is not None:
                raise Error(f"{value[0].line}: {name} has no bits")
            fields[name] = self.value(value, scope)
        else:
            high, low = self.bit_range(bits) if bits is not None \
                else (len(current) - 1, 0)
            current[low:high + 1] = self.bits(value, scope, fields,
                                              high - low + 1)

    @staticmethod
    def bit_range(tokens):
        texts = [token.text for token in tokens]
        if len(texts) == 1:
            return number(texts[0]), number(texts[0])
        if len(texts) == 3 and texts[1] == "-" and \
                number(texts[0]) >= number(texts[2]):
            return number(texts[0]), number(texts[2])
        raise Error(f"{tokens[0].line}: unknown bit range {texts}")

    def bits(self, tokens, scope, fields, width):
        first = tokens[0]
        where = first.line
        if first.kind == "name" and isinstance(fields.get(first.text), list):
            source = fields[first.text]
            high, low = len(source) - 1, 0
            if len(tokens) > 1:
                stream = Stream(tokens[1:])
                high, low = self.bit_range(stream.inside("{"))
                if stream.peek() is not None or high >= len(source):
                    raise Error(f"{where}: unknown bits of {first.text}")
            result = [Reference(first.text, bit)
                      for bit in range(low, high + 1)]
        else:
            value = self.value(tokens, scope)
            if not isinstance(value, int) or value >> width:
                raise Error(f"{where}: {value!r} is no value of {width} bits")
            result = [value >> bit & 1 for bit in range(width)]
        if len(result) != width:
            raise Error(f"{where}: {len(result)} bits for {width}")
        return result

    def value(self, tokens, scope):
        """A number, a string, a name, or the tokens themselves."""
        if len(tokens) == 1:
            token = tokens[0]
            if token.kind == "number":
                return number(token.text)
            if token.kind == "string":
                return string(token.text)
            if token.kind == "name":
                return scope.get(token.text, token.text)
        if tokens and tokens[0].kind == "bang":
            return self.bang(tokens, scope)
        if tokens and tokens[0].text == "(":
            return self.dag(tokens, scope)
        if any(token.text == "#" for token in tokens) and \
                tokens[0].text not in OPEN:
            return self.paste(tokens, scope)
        return tokens

    def bang(self, tokens, scope):
        if tokens[0].text != "!mul":
            raise Error(f"{tokens[0].line}: {tokens[0].text} is not known")
        result = 1
        for part in split(Stream(tokens[1:]).inside("(")):
            result *= self.value(part, scope)
        return result

    def paste(self, tokens, scope, names=False):
        values = []
        for part in split(tokens, "#"):
            if len(part) > 1:
                raise Error(f"{part[0].line}: cannot paste this")
            if part:
                values.append(self.value(part, scope))
        if len(values) == 1 and not names:
            return values[0]
        return "".join(str(value) for value in values)

    def dag(self, tokens, scope):
        """(outs AR:$r, mem32:$addr) as [(kind, name), ...]."""
        content = Stream(tokens).inside("(")
        if content[0].text not in ("outs", "ins"):
            return tokens
        operands = []
        for part in split(content[1:]):
            kind = scope.get(part[0].text, part[0].text)
            texts = [token.text for token in part[1:]]
            if len(texts) != 3 or texts[:2] != [":", "$"]:
                raise Error(f"{part[0].line}: unknown operand")
            operands.append((kind, texts[2]))
        return operands

    # The result

    def instruction(self, name, fields):
        def resolve(bit):
            while isinstance(bit, Reference):
                target = fields[bit.field][bit.bit]
                if target is None:
                    return bit
                bit = target
            return bit

        size = fields["Size"]
        code = [resolve(bit) for bit in fields["Inst"]]
        if len(code) != size * 8:
            raise Error(f"{name}: {len(code)} bits, {size} bytes")
        mask = match = 0
        positions = collections.defaultdict(dict)
        loose = []
        for position, bit in enumerate(code):
            if isinstance(bit, int):
                mask |= 1 << position
                match |= bit << position
            elif bit is None:
                loose.append(position)
            elif bit.bit in positions[bit.field]:
                raise Error(f"{name}: {bit} is there twice")
            else:
                positions[bit.field][bit.bit] = position
        operands = []
        named = set()
        for output, key in ((True, "OutOperandList"), (False, "InOperandList")):
            for kind, operand in fields[key]:
                bits = positions.get(operand, {})
                named.add(operand)
                if bits:
                    operands.append(Operand(kind, operand, bits, output))
        assembly = fields["AsmString"]
        return Instruction(
            name, assembly.split("\t")[0].strip(), assembly, size, mask, match,
            operands, fields["features"], fields.get("Constraints", ""),
            sorted(set(positions) - named), loose,
            fields.get("mayLoad", 0) == 1, fields.get("mayStore", 0) == 1)


def load(directory, extra=()):
    reader = Reader()
    reader.read(pathlib.Path(directory) / "Xtensa.td")
    for path in extra:
        reader.read(pathlib.Path(path))
    return reader


def main():
    reader = load(sys.argv[1], sys.argv[2:])
    counts = collections.Counter(
        "+".join(instruction.features) or "always"
        for instruction in reader.instructions)
    for feature, count in counts.most_common():
        print(f"{count:4} {feature}")
    print(f"{len(reader.instructions):4} instructions")
    for reason, count in reader.skipped.items():
        print(f"     left out: {count} {reason}")
    for instruction in reader.instructions:
        for word, what in ((instruction.fields, "fields that are no operand"),
                           (instruction.loose, "bits without a value")):
            if word:
                print(f"{instruction.name}: {what}: {word}")


if __name__ == "__main__":
    main()
