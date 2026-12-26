"""Marks the DS hardware addresses in the game's sources: 0x04000008 becomes KH_HW(0x04000008).

src/console/kh_hw.h, included ahead of every source, maps the address into the
memory that stands for the DS's.

What is marked: an integer literal in an I/O, palette, VRAM, OAM, data TCM or
shared work area range. A literal behind a pointer cast is always one.
Otherwise it is left alone when it is a bit-mask or shift operand, a comparison
operand (range checks), a `case` label, a word of a data table, or the control
word of a BIOS copy call. A round value (low 16 bits zero, such as 0x04000000)
is as often a flag as an address: it is marked only in address arithmetic, in an
address-named macro, or as the initial value of a pointer or address variable. A
decimal number, or a number something is subtracted from, is never an address.
Files with inline assembly and DS Protect are not touched.
"""
import re

NEAR = re.compile(r"0[xX]0*(?:[4-7][0-9a-fA-F]{6}|27[EeFf][0-9a-fA-F]{4}|2[fF]{3}[0-9a-fA-F]{3})(?:[uUlL]*)\b")  # a quick look first

LEX = re.compile(r"""
    (?P<comment>/\*.*?\*/|//[^\n]*)
  | (?P<string>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
  | (?P<number>\b(?:0[xX][0-9a-fA-F]+|\d+)[uUlL]*\b)
  | (?P<ident>[A-Za-z_]\w*)
  | (?P<newline>\n)
  | (?P<space>[ \t\r\f\v]+|\\\n)
  | (?P<op><<=|>>=|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||[-+*/%&|^]=|.)
""", re.S | re.X)

ADDRESS_MACRO = re.compile(r"(?:^HW_|ADDR|^REG_|PLTT|VRAM|OAM|BASE|_REG\b|^HW\w*)", re.I)
ADDRESS_VAR = re.compile(r"(?:addr|ptr|base|dst|dest|src|vram|reg|pltt|oam|io)", re.I)
MASK_OPS = {"&", "|", "^", "<<", ">>", "&=", "|=", "^=", "~", "<<=", ">>="}
COMPARE_OPS = {"<", ">", "<=", ">=", "==", "!="}
BIOS_COPY = {"CpuSet", "CpuFastSet", "SVC_CpuSet", "SVC_CpuSetFast"}


def in_hw_range(value):
    return (0x04000000 <= value < 0x08000000
            or 0x027E0000 <= value < 0x027E4000
            or 0x027FF000 <= value < 0x02800000
            or 0x02FFF000 <= value < 0x03000000)


def literal_value(text):
    digits = text.rstrip("uUlL")
    try:
        return int(digits, 0)
    except ValueError:
        return None


def tokenize(text):
    out = []
    for m in LEX.finditer(text):
        kind = m.lastgroup
        out.append((kind, m.group(), m.start(), m.end()))
    return out


def significant(tokens):
    """Indices of tokens that are not whitespace or comments."""
    return [i for i, t in enumerate(tokens) if t[0] not in ("comment", "space", "newline")]


def line_of(tokens, i):
    """Tokens of the logical line holding token i (continuations joined)."""
    start = i
    while start > 0 and tokens[start - 1][0] != "newline":
        start -= 1
    end = i
    while end < len(tokens) and tokens[end][0] != "newline":
        end += 1
    return start, end


def decide(tokens, sig, k, brace_kinds, paren_calls):
    """Should the literal at sig[k] be wrapped? Returns a reason or None."""
    i = sig[k]
    value = literal_value(tokens[i][1])
    if value is None or not in_hw_range(value):
        return None
    prev = [tokens[sig[j]][1] for j in range(max(0, k - 8), k)]
    nxt = tokens[sig[k + 1]][1] if k + 1 < len(sig) else ""
    p1 = prev[-1] if prev else ""
    # Nobody writes an address in decimal: 99999999 is the most munny.
    if re.match(r"[1-9]", tokens[i][1]):
        return None
    # Something taken away from it: 0x4000000 - dot * 0x4000 is a quarter turn.
    if nxt == "-":
        return None
    # Already wrapped.
    if len(prev) >= 2 and prev[-2] == "KH_HW" and p1 == "(":
        return None
    start, _ = line_of(tokens, i)
    line_text = "".join(t[1] for t in tokens[start:i])
    directive = re.match(r"\s*#\s*(\w+)", line_text)
    if directive and directive.group(1) in ("if", "elif", "ifdef", "ifndef", "error", "pragma", "line"):
        return None
    # Behind a pointer cast: ( ... * ) literal, optionally with an opening parenthesis.
    j = len(prev) - 1
    if j >= 0 and prev[j] == "(":
        j -= 1
    if j >= 1 and prev[j] == ")" and "*" in prev[max(0, j - 5):j]:
        depth, m = 0, j
        while m >= 0:
            if prev[m] == ")":
                depth += 1
            elif prev[m] == "(":
                depth -= 1
                if depth == 0:
                    break
            m -= 1
        inner = prev[m + 1:j]
        if m >= 0 and inner and all(re.match(r"^(?:\w+|\*)$", t) for t in inner) and "*" in inner:
            return "cast"
    if p1 == "case" or p1 in MASK_OPS or nxt in MASK_OPS or p1 in COMPARE_OPS or nxt in COMPARE_OPS:
        return None
    if p1 == "~":
        return None
    if brace_kinds and brace_kinds[-1] == "init":
        return None
    if paren_calls and paren_calls[-1] in BIOS_COPY and nxt == ")":
        return None
    round_value = (value & 0xFFFF) == 0
    arithmetic = p1 in ("+", "-") or nxt in ("+", "-")
    if directive and directive.group(1) == "define":
        name = re.match(r"\s*#\s*define\s+(\w+)", line_text)
        if name and name.group(1).endswith("_MASK"):
            return None
        if name and ADDRESS_MACRO.search(name.group(1)):
            return "macro"
        if not round_value and name and not name.group(1).endswith(("MASK", "SHIFT", "FLAG", "FLAGS")):
            return "macro"
        return "arith" if arithmetic else None
    if arithmetic:
        return "arith"
    if p1 == "=":
        # Initial value or assignment: look at the declared name or the target.
        target = prev[-2] if len(prev) >= 2 else ""
        pointerish = "*" in prev[:-2] or ADDRESS_VAR.search(target or "")
        if pointerish or not round_value:
            return "init"
        return None
    if round_value:
        return None
    if p1 in ("(", ",", "return", "=", "?", ":"):
        return "value"
    return None


def rewrite(text):
    tokens = tokenize(text)
    sig = significant(tokens)
    brace_kinds, paren_calls = [], []
    wraps = []
    for k, i in enumerate(sig):
        kind, tok = tokens[i][0], tokens[i][1]
        if tok == "{":
            p1 = tokens[sig[k - 1]][1] if k else ""
            in_init = brace_kinds and brace_kinds[-1] == "init"
            brace_kinds.append("init" if p1 == "=" or (in_init and p1 in (",", "{")) else "block")
        elif tok == "}":
            if brace_kinds:
                brace_kinds.pop()
        elif tok == "(":
            p1 = tokens[sig[k - 1]][1] if k else ""
            paren_calls.append(p1 if tokens[sig[k - 1]][0] == "ident" else None)
        elif tok == ")":
            if paren_calls:
                paren_calls.pop()
        elif tok == ";" and brace_kinds and brace_kinds[-1] == "init":
            brace_kinds.pop()
        elif kind == "number":
            reason = decide(tokens, sig, k, brace_kinds, paren_calls)
            if reason:
                wraps.append(i)
    if not wraps:
        return text, 0
    out, last = [], 0
    for i in wraps:
        s, e = tokens[i][2], tokens[i][3]
        out.append(text[last:s])
        out.append("KH_HW(%s)" % text[s:e])
        last = e
    out.append(text[last:])
    return "".join(out), len(wraps)


def has_inline_asm(text):
    stripped = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    return bool(re.search(r"\b(?:asm|__asm|__asm__)\b", stripped))


def left_alone(path, text):
    lower = path.lower()
    return "ov104" in lower or "dsprot" in lower or lower.endswith("nitro/types.h") or has_inline_asm(text)


def mark(path, text):
    """The source with its addresses marked, and how many there are."""
    if not NEAR.search(text) or left_alone(path, text):
        return text, 0
    return rewrite(text)
