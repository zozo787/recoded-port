"""Relocatable WebAssembly objects (LLVM's "linking" section): read, change
names, signatures and data segments, write back. For wasm_build.py; llvm-objcopy
does none of this for WebAssembly."""

FUNCTION, DATA, GLOBAL, SECTION, TAG, TABLE = range(6)
WEAK, LOCAL, HIDDEN, UNDEFINED, EXPLICIT_NAME, NO_STRIP, ABSOLUTE = 1, 2, 4, 0x10, 0x40, 0x80, 0x200


def leb(b, p):
    r = s = 0
    while True:
        x = b[p]
        p += 1
        r |= (x & 127) << s
        s += 7
        if x < 128:
            return r, p


def uleb(v):
    o = bytearray()
    while True:
        x = v & 127
        v >>= 7
        if v:
            o.append(x | 128)
        else:
            o.append(x)
            return bytes(o)


def string(b, p):
    n, p = leb(b, p)
    return b[p:p + n].decode(), p + n


def pack(s):
    s = s.encode()
    return uleb(len(s)) + s


class Symbol:
    __slots__ = ("kind", "flags", "name", "index", "offset", "size")

    def __init__(self, kind, flags, name, index=0, offset=0, size=0):
        self.kind, self.flags, self.name = kind, flags, name
        self.index, self.offset, self.size = index, offset, size

    @property
    def undefined(self):
        return bool(self.flags & UNDEFINED)

    @property
    def visible(self):
        return not self.flags & LOCAL


class Object:
    def __init__(self, data):
        self.sections = []   # [id, bytes] in order; None bytes: written from the fields below
        self.types = []      # (params, results) as bytes
        self.imports = []    # [module, field, kind, descriptor bytes, type index or None]
        self.functions = []  # type index of each function defined
        self.symbols = []
        self.segments = []   # [name, alignment (log 2), flags]
        self.linking = []    # other parts of the linking section
        self.calls, self.addresses = set(), set()  # symbol indices, by relocation
        p = 8
        while p < len(data):
            sid = data[p]
            n, q = leb(data, p + 1)
            self._section(sid, data[q:q + n])
            p = q + n

    def _section(self, sid, b):
        q = 0
        if sid == 1:
            c, q = leb(b, 0)
            for _ in range(c):
                k, q = leb(b, q + 1)
                a = b[q:q + k]
                k, q = leb(b, q + k)
                self.types.append((a, b[q:q + k]))
                q += k
            b = None
        elif sid == 2:
            c, q = leb(b, 0)
            for _ in range(c):
                mod, q = string(b, q)
                field, q = string(b, q)
                kind = b[q]
                s = q + 1
                ty = None
                if kind == 0:
                    ty, q = leb(b, s)
                elif kind == 1:
                    lim, q = leb(b, s + 1)
                    _, q = leb(b, q)
                    if lim & 1:
                        _, q = leb(b, q)
                elif kind == 2:
                    lim, q = leb(b, s)
                    _, q = leb(b, q)
                    if lim & 1:
                        _, q = leb(b, q)
                else:
                    q = s + 2
                self.imports.append([mod, field, kind, b[s:q], ty])
            b = None
        elif sid == 3:
            c, q = leb(b, 0)
            for _ in range(c):
                t, q = leb(b, q)
                self.functions.append(t)
        elif sid == 0:
            name, q = string(b, 0)
            if name == "linking":
                self._linking(b, q)
                b = None
                sid = "linking"
            elif name.startswith("reloc."):
                _, q = leb(b, q)
                c, q = leb(b, q)
                for _ in range(c):
                    kind = b[q]
                    _, q = leb(b, q + 1)
                    index, q = leb(b, q)
                    if kind in (3, 4, 5, 8, 9, 11, 14, 15, 16, 17, 21, 22, 23, 25):
                        _, q = leb(b, q)
                    if kind == 0:
                        self.calls.add(index)
                    elif kind in (1, 2, 12, 18, 19, 24):
                        self.addresses.add(index)
        self.sections.append([sid, b])

    def _linking(self, b, q):
        funcs = [i for i in self.imports if i[2] == 0]
        version, q = leb(b, q)
        assert version == 2
        while q < len(b):
            part = b[q]
            n, q = leb(b, q + 1)
            e = q + n
            if part == 8:
                c, q = leb(b, q)
                for _ in range(c):
                    kind = b[q]
                    flags, q = leb(b, q + 1)
                    s = Symbol(kind, flags, None)
                    if kind == DATA:
                        s.name, q = string(b, q)
                        if not flags & UNDEFINED:
                            s.index, q = leb(b, q)
                            s.offset, q = leb(b, q)
                            s.size, q = leb(b, q)
                    else:
                        s.index, q = leb(b, q)
                        if kind != SECTION:
                            if not flags & UNDEFINED or flags & EXPLICIT_NAME:
                                s.name, q = string(b, q)
                            elif kind == FUNCTION:
                                s.name = funcs[s.index][1]
                    self.symbols.append(s)
                self.linking.append((8, None))
            elif part == 5:
                c, q = leb(b, q)
                for _ in range(c):
                    name, q = string(b, q)
                    align, q = leb(b, q)
                    flags, q = leb(b, q)
                    self.segments.append([name, align, flags])
                self.linking.append((5, None))
            else:
                self.linking.append((part, b[q:e]))
            q = e

    def signature(self, s):
        """(params, results) of a function symbol."""
        funcs = [i for i in self.imports if i[2] == 0]
        t = funcs[s.index][4] if s.index < len(funcs) else self.functions[s.index - len(funcs)]
        return self.types[t]

    def set_signature(self, s, signature):
        """The type an undefined function is imported with (nothing here calls it)."""
        if signature not in self.types:
            self.types.append(signature)
        [i for i in self.imports if i[2] == 0][s.index][4] = self.types.index(signature)

    def rename(self, s, name):
        if s.kind == FUNCTION and s.flags & UNDEFINED and not s.flags & EXPLICIT_NAME:
            [i for i in self.imports if i[2] == 0][s.index][1] = name
        s.name = name

    def add_data_alias(self, name, base, offset):
        """A symbol at an offset from another one of this object."""
        for s in self.symbols:
            if s.kind == DATA and s.undefined and s.name == name:  # it names itself so already
                s.flags &= ~UNDEFINED
                break
        else:
            s = Symbol(DATA, 0, name)
            self.symbols.append(s)
        s.index, s.offset, s.size = base.index, base.offset + offset, 0

    def add_function_alias(self, name, base):
        self.symbols.append(Symbol(FUNCTION, 0, name, base.index))

    def add_absolute(self, name, value):
        self.symbols.append(Symbol(DATA, ABSOLUTE, name, 0, value, 0))

    def bytes(self):
        out = bytearray(b"\0asm\1\0\0\0")
        for sid, b in self.sections:
            if sid == 1:
                b = uleb(len(self.types)) + b"".join(
                    b"\x60" + uleb(len(p)) + p + uleb(len(r)) + r for p, r in self.types)
            elif sid == 2:
                b = uleb(len(self.imports)) + b"".join(
                    pack(m) + pack(f) + bytes([k]) + (uleb(t) if k == 0 else d) for m, f, k, d, t in self.imports)
            elif sid == "linking":
                sid, b = 0, pack("linking") + uleb(2)
                parts = list(self.linking)
                if self.symbols and not any(p == 8 for p, _ in parts):
                    parts.append((8, None))
                for part, x in parts:
                    if part == 5:
                        x = uleb(len(self.segments)) + b"".join(pack(n) + uleb(a) + uleb(f) for n, a, f in self.segments)
                    elif part == 8:
                        x = uleb(len(self.symbols)) + b"".join(map(self._symbol, self.symbols))
                    b += bytes([part]) + uleb(len(x)) + x
            out += bytes([sid]) + uleb(len(b)) + b
        return bytes(out)

    @staticmethod
    def _symbol(s):
        b = bytes([s.kind]) + uleb(s.flags)
        if s.kind == DATA:
            b += pack(s.name)
            if not s.flags & UNDEFINED:
                b += uleb(s.index) + uleb(s.offset) + uleb(s.size)
            return b
        b += uleb(s.index)
        if s.kind != SECTION and (not s.flags & UNDEFINED or s.flags & EXPLICIT_NAME):
            b += pack(s.name)
        return b


def fillers(segments):
    """An object of nothing but zero bytes: [(segment name, log 2 alignment, size)]."""
    body = uleb(len(segments)) + b"".join(
        b"\0" + b"\x41" + b"\0" + b"\x0b" + uleb(n) + b"\0" * n for _, _, n in segments)
    info = uleb(len(segments)) + b"".join(pack(s) + uleb(a) + uleb(0) for s, a, _ in segments)
    # One symbol per segment, kept, so that the linker does not drop it.
    syms = uleb(len(segments)) + b"".join(
        bytes([DATA]) + uleb(LOCAL | NO_STRIP) + pack("kh_fill_%d" % i) + uleb(i) + uleb(0) + uleb(n)
        for i, (_, _, n) in enumerate(segments))
    link = pack("linking") + uleb(2) + b"\x05" + uleb(len(info)) + info + b"\x08" + uleb(len(syms)) + syms
    memory = uleb(1) + pack("env") + pack("__linear_memory") + b"\x02\x00\x01"
    count = uleb(len(segments))
    out = bytearray(b"\0asm\1\0\0\0")
    for sid, b in ((2, memory), (12, count), (11, body), (0, link)):
        out += bytes([sid]) + uleb(len(b)) + b
    return bytes(out)
