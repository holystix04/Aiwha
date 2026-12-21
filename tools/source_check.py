#!/usr/bin/env python3
"""
Our source against the Xbox functions its address comments name.

usage: tools/source_check.py [--src DIR] [--files PREFIX ...] [--kind KIND ...] [--functions REGEX]
                             [--by file|kind|function|module] [--list] [--summary] [--all] [--report PATH]

Each function in src/ whose definition, or declaration, follows a comment that starts with an
Xbox address (`// 0x0004a330`) is compared with the Xbox function at that address on three
cheap signals:

- string: the string literals in our body, against the strings the Xbox function loads;
- callee: the functions the Xbox function calls, by our name for them (the address comments
  give it) or the Xbox's, against the names our body uses; and the functions our body calls
  by qualified name or as free functions whose address is known, against the Xbox's callees;
- constant: the numbers in our body against the Xbox function's immediates and float
  constants, both ways for floats and from our side for integers, allowing for what the
  compiler does to a constant (a compare against n-1, a count shifted by its packed flags,
  a division made a multiplication, a distance compared squared).

A function our body calls that the Xbox inlined counts as called when its own body names
what is missing, one level down, and a function the Xbox calls counts as named when one of
the functions our body calls names it. Macros are expanded once, so P_GET_INT names Step.

A comment may name the Xbox's several copies of one function ("0x... and 0x..."); a row is
then reported only where ours differs from every copy, and a copy that only calls another is
taken for a wrapper and left out. A callee of under 20 bytes is not compared: the linker folds
every accessor like it into one, so its name says nothing. An Xbox-only string or float that
COMMON or more functions lack the same way is taken for a macro's or an inlined helper's.

It also reports:
- address: a comment whose address is not the start of an Xbox function, or an address line
  above the one nearest a function in the same comment (a comment left behind);
- duplicate: one address on two of our functions whose bodies differ (the Xbox linker folds
  identical functions, so identical bodies under one address are expected).

What it cannot see: branches, conditions, operators, field offsets, and the order of things.
It is a pointer to where to read, not a verdict.

A row a reader has settled goes in progress/source/settled/<area>.csv, one file per reading
area so that two readers never edit one file (address, kind, side, value, note), where value is
the row's value as listed (a string's is its sha1:hash, a duplicate's leaves out the line
numbers) or * for every row of that kind on that address. Rows are kept sorted by address, kind, side and value: --sort-settled sorts them, and a
file out of order is reported. Settled rows are left out of the report; a settled row that
matches nothing is listed so it can be removed. --strict exits 1 while any row shown (after
--files, --kind and --functions) or any stale settled row is left.

The Xbox functions are progress/functions.csv's, except those progress/source/extents.csv
gives a real extent for (address, start, size, note): the table cuts, merges or leaves out some
functions, and a table entry inside an extent is taken for part of that function.

Output:
- the rows on stdout with --list (filtered by --files and --kind), else counts --by file
  (the default), kind or function. A listed row whose Xbox entry tools/functions_check.py
  flags, and which has no extents line, ends in "table?" (--list runs that check, about half
  a minute more);
- $AIWHA_CACHE/source-check.csv, every row, strings included (it quotes the Xbox
  executable's strings, so it stays out of the repository);
- progress/source/summary.md with --summary: the counts per file and kind, no strings.

It needs the Xbox executable at $AIWHA_CACHE/xbox/Default.xbe (~/.cache/aiwha by default),
put there by tools/setup_env.py, and the python environment the PC ledger uses (capstone).
--src runs it on another checkout's src/, with this checkout's tables of Xbox functions.
"""

import argparse
import bisect
import collections
import csv
import hashlib
import math
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import codefeat  # noqa: E402
import functions_check  # noqa: E402
import pc_ledger  # noqa: E402

CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
OUT = ROOT / "progress" / "source"
SETTLED = OUT / "settled"
SETTLED_FIELDS = ["address", "kind", "side", "value", "note"]
SUMMARY = OUT / "summary.md"
EXTENTS = OUT / "extents.csv"
REPORT = CACHE / "source-check.csv"
SKIP = ("TextRows",)
KINDS = ("string", "callee", "constant", "address", "duplicate")

ADDR = re.compile(r"\b0x00([0-9a-fA-F]{6})\b")
LEAD = re.compile(r"^\s*//\s*0x00[0-9a-fA-F]{6}\b")
# the addresses a comment starts with: one, or the Xbox's copies of one function ("0x... and 0x...")
LIST = re.compile(r"^\s*//\s*(0x00[0-9a-fA-F]{6}(?:\s*(?:,\s*(?:and\s+)?|and\s+|or\s+)0x00[0-9a-fA-F]{6})*)")
_LEX = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])+'""", re.S)
NAME = re.compile(r"((?:[A-Za-z_]\w*(?:<[^<>;{}()]*>)?\s*::\s*)*(?:~\s*)?(?:operator\s*(?:\(\)|[^\s(]+)|[A-Za-z_]\w*))"
                  r"\s*\(")
IDENT = re.compile(r"[A-Za-z_]\w*")
CALL = re.compile(r"(->|\.|::)?\s*\b([A-Za-z_]\w*)\s*(?:<[^<>;{}()]*>)?\s*\(")
# DECLARE_CLASS(Class, Super, ...) or class Class : public Super
PARENT = re.compile(r"\bDECLARE_(?:ABSTRACT_)?CLASS\(\s*(\w+)\s*,\s*(\w+)|"
                    r"\b(?:class|struct)\s+(?:\w+_API\s+)?(\w+)\s*:\s*(?:public\s+)?(\w+)")
# a named constant: const FLOAT MinNodeSize = 100.f; or const FPlane Bounds(0.f, 0.f, 0.f, 262144.f);
CONST = re.compile(r"\b(?:static\s+)?const(?:expr)?\s+(?:static\s+)?[A-Za-z_][\w:]*\s+([A-Za-z_]\w*)\s*"
                   r"(?:=\s*([^;{}()]+|[A-Za-z_]\w*\([^;{}()]*\))|\(([^;{}()]*)\))\s*;")
# helpers the Xbox calls by a name our source spells another way
CALLEE_ALIASES = {"ZeroBox": {"FBox"}}
QCALL = re.compile(r"(?<![\w:])((?:[A-Za-z_]\w*\s*::\s*)+[A-Za-z_]\w*)\s*\(")
NUMBER = re.compile(r"(?<![\w.])(0[xX][0-9a-fA-F]+|\d+\.\d*(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?|\d+[eE][-+]?\d+|\d+)"
                    r"([uUlLfF]*)(?![\w.])")
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "catch", "do", "else", "case", "new", "delete",
            "throw", "decltype", "alignof", "static_assert", "defined", "__declspec", "__attribute__", "alignas",
            "static_cast", "reinterpret_cast", "const_cast", "dynamic_cast", "operator", "template", "typename"}
TRIVIAL_FLOATS = {0.0, 1.0, -1.0, 0.5, -0.5, 2.0}
# constants the compiler brings: an unsigned int's conversion to float, FLT_MAX and FLT_MIN
COMPILER_FLOATS = {4.29497e+09, 3.40282e+38, -3.40282e+38, 1.17549e-38}
# an Xbox-only string or float found in this many functions is an inlined helper's or a macro's
COMMON = 8


# --- reading our source -----------------------------------------------------------------

def lex(text):
    """(code, code_with_strings): comments blanked to spaces in both, string and character
    literals also blanked in code. Both keep the text's length and line breaks."""
    code, keep = [], []
    last = 0
    for m in _LEX.finditer(text):
        code.append(text[last:m.start()])
        keep.append(text[last:m.start()])
        t = m.group(0)
        if t.startswith("//") or t.startswith("/*"):
            blank = re.sub(r"[^\n]", " ", t)
            code.append(blank)
            keep.append(blank)
        else:
            code.append(t[0] + re.sub(r"[^\n]", " ", t[1:-1]) + t[-1])
            keep.append(t)
        last = m.end()
    code.append(text[last:])
    keep.append(text[last:])
    return "".join(code), "".join(keep)


def unescape(s):
    return re.sub(r"\\(.)", lambda m: {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}.get(m.group(1), m.group(1)), s)


class Scope:
    __slots__ = ("kind", "name", "start", "end")

    def __init__(self, kind, name, start):
        self.kind, self.name, self.start, self.end = kind, name, start, None


def scopes(code):
    """Every brace pair, labelled: class (with its name), namespace, function (a body) or other."""
    out, stack, boundary = [], [], 0
    depth_paren = 0
    for k, c in enumerate(code):
        if c == "(":
            depth_paren += 1
        elif c == ")":
            depth_paren = max(0, depth_paren - 1)
        elif c == ";" and depth_paren == 0:
            boundary = k + 1
        elif c == "{":
            head = code[boundary:k]
            in_body = any(s.kind in ("function", "other") for s in stack)
            if in_body:
                kind, name = "other", None
            else:
                h = re.sub(r"^\s*(?:(?:public|protected|private)\s*:\s*)+", "", _strip_pp(head))
                m = re.search(r"\b(class|struct|union)\s+(?:[A-Z_]+_API\s+)?([A-Za-z_]\w*)[^;(){}]*$", h)
                if re.search(r"\bnamespace\b[^;(){}]*$|\bextern\s+\"C\"\s*$", h):
                    kind, name = "namespace", None
                elif m and "(" not in h[m.start():]:
                    kind, name = "class", m.group(2)
                elif re.search(r"\benum\b", h):
                    kind, name = "other", None
                elif "(" in h and not re.search(r"=\s*$", h.strip()):
                    kind, name = "function", None
                else:
                    kind, name = "other", None
            s = Scope(kind, name, k)
            stack.append(s)
            out.append(s)
            boundary = k + 1
            depth_paren = 0
        elif c == "}":
            if stack:
                stack.pop().end = k
            boundary = k + 1
            depth_paren = 0
    return out


def _strip_pp(text):
    return re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)


def head_name(head):
    """The qualified name a function header declares, without template arguments."""
    h = _strip_pp(head)
    h = re.sub(r"^\s*(?:(?:public|protected|private)\s*:\s*)+", "", h)
    h = re.sub(r"^\s*template\s*<[^{};]*?>\s*", "", h)
    m = re.search(r"\bDECLARE_FUNCTION\s*\(\s*(\w+)\s*\)", h)
    if m:
        return m.group(1), ""
    for m in NAME.finditer(h):
        n = re.sub(r"\s", "", m.group(1))
        if n.split("::")[-1] in KEYWORDS or n in ("__declspec", "alignas", "DECLSPEC_ALIGN"):
            continue
        k = m.end() - 1
        depth, j = 0, k
        while j < len(h):
            if h[j] == "(":
                depth += 1
            elif h[j] == ")":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        return pc_ledger.srcindex.strip_templates(n), h[k + 1:j]
    return None, ""


def param_count(params):
    p = params.strip()
    if p in ("", "void"):
        return 0
    depth, n = 0, 1
    for c in p:
        if c in "(<":
            depth += 1
        elif c in ")>":
            depth -= 1
        elif c == "," and depth == 0:
            n += 1
    return n


class Body:
    """One function body of ours."""
    __slots__ = ("file", "line", "name", "text", "code", "addrs", "_strings", "_idents", "_numbers")

    def __init__(self, file, line, name, text, code):
        self.file, self.line, self.name, self.text, self.code = file, line, name, text, code
        self.addrs = set()
        self._strings = self._idents = self._numbers = None

    def strings(self):
        if self._strings is None:
            # preprocessor lines out, and literals that only whitespace parts joined, as the compiler joins them
            text = _strip_pp(self.text)
            text = re.sub(r'"\)?\s*(?:TEXT\(\s*)?"', "", text)
            self._strings = {unescape(m.group(1)) for m in re.finditer(r'"((?:\\.|[^"\\\n])*)"', text)}
        return self._strings

    def idents(self):
        if self._idents is None:
            self._idents = set(IDENT.findall(self.code))
        return self._idents

    def numbers(self):
        if self._numbers is None:
            self._numbers = our_numbers(self.code)
        return self._numbers


class Source:
    def __init__(self, src):
        self.src = src
        self.defs = collections.defaultdict(list)   # qualified name -> [(Body, param count)]
        self.by_simple = collections.defaultdict(list)
        self.claims = []  # [address, file, line, name, Body or None, parameter count, the comment's addresses]
        self.stray = []                             # (file, line, text) of address lines above another
        self.macros = {}
        self.parent = {}                            # class -> the class it derives from
        self.consts = collections.defaultdict(str)  # name of a named constant -> its initialisers
        self.headers = {}
        for path in src.rglob("*.h"):
            self.headers.setdefault(path.name, path)
        self._included = {}
        for path in sorted(src.rglob("*")):
            if path.suffix not in (".h", ".cpp", ".c", ".inl") or any(s in path.parts for s in SKIP):
                continue
            self._read(path)
        self._resolve()

    def _read(self, path):
        text = path.read_text(errors="replace")
        code, keep = lex(text)
        rel = path.relative_to(self.src.parent).as_posix()
        for m in PARENT.finditer(code):
            self.parent.setdefault(m.group(1) or m.group(3), m.group(2) or m.group(4))
        for m in re.finditer(r"^[ \t]*#[ \t]*define[ \t]+(\w+)((?:[^\n]*\\\n)*[^\n]*)", code, re.M):
            self.macros[m.group(1)] = m.group(2)
        sc = scopes(code)
        line_at = _line_index(text)
        cls_file = path.stem if path.parent.name == "CppText" else None

        # the nesting after each brace, for looking a position's context up
        events = sorted([(s.start + 1, 0, s) for s in sc] + [(s.end, 1, s) for s in sc if s.end is not None],
                        key=lambda e: (e[0], e[1]))
        marks, states, stack = [], [], []
        for at, close, s in events:
            if close:
                if s in stack:
                    stack.remove(s)
            else:
                stack.append(s)
            names = [t.name for t in stack if t.kind == "class"]
            marks.append(at)
            states.append((any(t.kind in ("function", "other") for t in stack), names[-1] if names else cls_file))

        def context(pos):
            k = bisect.bisect_right(marks, pos) - 1
            return states[k] if k >= 0 else (False, cls_file)

        # named constants outside any body (a body's own are in its text already)
        for m in CONST.finditer(code):
            if not context(m.start())[0]:
                self.consts[m.group(1)] += " " + (m.group(2) or m.group(3))
        by_open = {s.start: s for s in sc}
        # every function definition outside a body, for looking declarations up
        for s in sc:
            if s.kind != "function":
                continue
            body, cls = context(s.start)
            if body:
                continue
            j = max(code.rfind(";", 0, s.start), code.rfind("}", 0, s.start), code.rfind("{", 0, s.start))
            name, params = head_name(code[j + 1:s.start])
            if not name:
                continue
            if cls and "::" not in name:
                name = f"{cls}::{name}"
            end = s.end if s.end is not None else len(code)
            b = Body(rel, line_at(s.start), name, keep[j + 1:end + 1], code[j + 1:end + 1])
            self.defs[name].append((b, param_count(params)))
            self.by_simple[name.split("::")[-1]].append(b)
        # the address comments
        lines = text.split("\n")
        starts = [0]
        for ln in lines:
            starts.append(starts[-1] + len(ln) + 1)
        i = 0
        while i < len(lines):
            if not lines[i].lstrip().startswith("//"):
                i += 1
                continue
            j = i
            while j < len(lines) and lines[j].lstrip().startswith("//"):
                j += 1
            block = lines[i:j]
            lead = [ln for ln in block if LEAD.match(ln)]
            if lead:
                # the address line nearest the function is its own; another above it in the same
                # block is a comment left behind by a function that moved
                group = tuple(int(a, 16) for a in ADDR.findall(LIST.match(lead[-1]).group(1)))
                pos = starts[j] if j < len(starts) else len(code)
                body_ctx, cls = context(pos)
                if not body_ctx:
                    for a in group:
                        self._claim(a, group, rel, j + 1, code, keep, pos, by_open, cls, line_at)
                    if len(lead) > 1:
                        self.stray.append((rel, i + 1 + block.index(lead[0]), lead[0].strip()))
            i = j

    def _claim(self, addr, group, rel, line, code, keep, pos, by_open, cls, line_at):
        k = pos
        depth = 0
        while k < len(code):
            c = code[k]
            if c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
            elif depth == 0 and c in ";{}":
                break
            k += 1
        if k >= len(code) or code[k] == "}":
            return
        head = code[pos:k]
        if "(" not in head:
            return
        name, params = head_name(head)
        if not name:
            return
        if cls and "::" not in name:
            name = f"{cls}::{name}"
        if code[k] == "{" and k in by_open and by_open[k].kind == "function":
            s = by_open[k]
            end = s.end if s.end is not None else len(code)
            body = Body(rel, line_at(k), name, keep[pos:end + 1], code[pos:end + 1])
            self.claims.append([addr, rel, line, name, body, param_count(params), group])
        elif code[k] == ";":
            if re.search(r"=\s*(0|default|delete)\s*$", head.strip()):
                return
            self.claims.append([addr, rel, line, name, None, param_count(params), group])

    def _resolve(self):
        """Declarations to their definitions, by name and number of parameters."""
        for c in self.claims:
            if c[4] is not None:
                continue
            found = self.defs.get(c[3], [])
            if len(found) > 1:
                found = [f for f in found if f[1] == c[5]] or found
            if len(found) == 1:
                c[4] = found[0][0]
        for c in self.claims:
            if c[4] is not None:
                c[4].addrs.add(c[0])

    def included(self, body):
        """The identifiers and strings of the headers a body includes, as FName::StaticInit
        includes UnNames.h."""
        idents, strings = set(), set()
        for m in re.finditer(r'#[ \t]*include[ \t]*"([^"]+)"', body.text):
            name = Path(m.group(1)).name
            if name not in self._included:
                path = self.headers.get(name)
                if path is None:
                    self._included[name] = (set(), set())
                else:
                    code, keep = lex(path.read_text(errors="replace"))
                    b = Body("", 0, "", keep, code)
                    self._included[name] = (b.idents(), b.strings())
            i, s = self._included[name]
            idents |= i
            strings |= s
        return idents, strings

    def expand(self, idents):
        """Identifiers with the macros among them expanded, twice over."""
        out = set(idents)
        for _ in range(2):
            more = set()
            for i in out:
                if i in self.macros:
                    more |= set(IDENT.findall(self.macros[i]))
            out |= more
        return out


def _line_index(text):
    nl = [k for k, c in enumerate(text) if c == "\n"]
    import bisect

    def line_at(pos):
        return bisect.bisect_right(nl, pos - 1) + 1
    return line_at


# --- constants -----------------------------------------------------------------------------

def our_numbers(code):
    """(ints, floats) written in a body; integers inside an array's brackets are sizes."""
    ints, floats = set(), set()
    for m in NUMBER.finditer(code):
        lit, suffix = m.group(1), m.group(2)
        before = code[:m.start()].rstrip()
        after = code[m.end():].lstrip()
        if before.endswith("[") and after.startswith("]"):
            continue
        neg = before.endswith("-") and not re.search(r"[\w)\]]\s*-$", before)
        if lit.lower().startswith("0x"):
            v = int(lit, 16)
            ints.add(-v if neg else v)
        elif re.search(r"[.eE]", lit) or "f" in suffix.lower():
            v = float(lit)
            floats.add(-v if neg else v)
        else:
            v = int(lit)
            ints.add(-v if neg else v)
    return ints, floats


def r6(x):
    try:
        return float(f"{x:.6g}")
    except (OverflowError, ValueError):
        return x


def f32(x):
    try:
        return r6(struct.unpack("<f", struct.pack("<f", x))[0])
    except (OverflowError, struct.error):
        return r6(x)


def magic(c):
    """The multipliers MSVC divides by c with."""
    out = set()
    if c > 1:
        for s in range(0, 8):
            m = (1 << (32 + s)) // c + 1
            out.add(m & 0xFFFFFFFF)
    return out


def int_forms(c):
    forms = {c, c - 1, c + 1, -c, ~c & 0xFFFFFFFF, c & 0xFFFFFFFF, (c - 1) & 0xFFFFFFFF, (-c) & 0xFFFFFFFF}
    for k in range(1, 5):
        forms.add(c << k)
        forms.add((c << k) & 0xFFFFFFFF)
    forms |= magic(c)
    return forms


def folded(x, ints, floats):
    """x times or divided by each other number of ours, as the compiler folds constants."""
    out = set()
    for y in list(floats) + [float(i) for i in ints]:
        if y in (0.0, 1.0) or y == x:
            continue
        for v in (x * y, x / y, y / x if x else 0.0):
            out.add(r6(v))
            out.add(r6(-v))
    return out


def float_forms(x):
    out = {r6(x), r6(-x), f32(x), f32(-x), r6(x / 2), r6(x * 2)}
    if abs(x) < 1e5:
        # a distance compared squared; not for the huge starting values of searches
        out.add(r6(x * x))
    if x:
        out |= {r6(1 / x), f32(1 / x), r6(-1 / x)}
    return out


# --- the check -------------------------------------------------------------------------------

def simple(name):
    n = pc_ledger.name_key(name)
    n = pc_ledger.srcindex.strip_templates(n)
    return n.split("::")[-1]


def skip_callee(n):
    return (not n or n.startswith(("FUN_", "thunk_", "LAB_", "_", "~", "operator")) or n.startswith("`")
            or not re.fullmatch(r"[A-Za-z]\w*", n))


def load_extents():
    """address -> (start, size) of the Xbox functions progress/functions.csv has wrong"""
    out = {}
    with open(EXTENTS) as f:
        for row in csv.DictReader(f):
            out[int(row["address"], 16)] = (int(row["start"], 16), int(row["size"]))
    return out


def apply_extents(xbox, extents):
    """Puts the extents in place of the table's: a table entry inside one is a piece of that
    function, not a function of its own, and the function is read from its real start to its end."""
    for start, size in extents.values():
        for t in [t for t in xbox.size if start < t < start + size]:
            del xbox.size[t]
            xbox.name.pop(t, None)
            xbox.lib.discard(t)
    for a, (start, size) in extents.items():
        xbox.size[a] = size
    xbox.starts = set(xbox.size) | {start for start, _ in extents.values()}
    xbox._sorted = sorted(xbox.size)
    xbox._feat.clear()
    for a, (start, size) in extents.items():
        xbox._feat[a] = codefeat.features(xbox.image, start, lambda v, s=start, e=start + size: s <= v < e,
                                          xbox.starts)


class Check:
    def __init__(self, src):
        self.xbox = pc_ledger.Xbox()
        self.extents = load_extents()
        apply_extents(self.xbox, self.extents)
        self.source = Source(src)
        self.ours = collections.defaultdict(set)      # address -> our qualified names
        self.addrs_of = collections.defaultdict(set)  # qualified or simple name -> addresses
        for c in self.source.claims:
            self.ours[c[0]].add(c[3])
            self.addrs_of[c[3]].add(c[0])
            self.addrs_of[c[3].split("::")[-1]].add(c[0])
        self.classes = {n.split("::")[0] for c in self.source.claims for n in [c[3]] if "::" in n}

    def lineage(self, cls):
        """cls and the classes above it"""
        out = []
        while cls and cls not in out:
            out.append(cls)
            cls = self.source.parent.get(cls)
        return out

    def xname(self, a):
        names = self.ours.get(a)
        if names:
            return sorted(names)[0]
        return self.xbox.name.get(a, "")

    def xcallees(self, a, depth=1):
        """The Xbox function's callees, and theirs to depth."""
        out, todo = set(), [(a, 0)]
        while todo:
            x, d = todo.pop()
            if x not in self.xbox.size:
                continue
            for c in self.xbox.features(x).calls:
                if isinstance(c, tuple) or c in out:
                    continue
                out.add(c)
                if d < depth:
                    todo.append((c, d + 1))
        return out

    def run(self):
        rows = []
        seen = set()
        bodies_at = collections.defaultdict(dict)
        for addr, file, line, name, body, _, group in self.source.claims:
            if body is not None:
                bodies_at[addr][(body.file, body.line)] = body
        for file, line, text in self.source.stray:
            a = int(ADDR.search(text).group(1), 16)
            rows.append(self._row(file, line, "", a, "address", "ours", f"{a:08x}",
                                  "a second address line above the one nearest the function: a comment left behind"))
        for addr, file, line, name, body, _, group in self.source.claims:
            if addr not in self.xbox.size:
                if (addr, "address") not in seen and self.xbox.text[0] <= addr < self.xbox.text[1]:
                    seen.add((addr, "address"))
                    rows.append(self._row(file, line, name, addr, "address", "ours", f"{addr:08x}"))
                continue
            if body is None:
                continue
            key = (group, body.file, body.line)
            if key in seen:
                continue
            seen.add(key)
            copies = [a for a in group if a in self.xbox.size and self.xbox.ordinary(a)]
            # one that only passes the call on to another of the group is a wrapper, not a copy
            copies = [a for a in copies if not set(self.xbox.features(a).calls) & (set(group) - {a})] or copies
            if not copies:
                continue
            # a function the Xbox has several copies of differs only where it differs from them all
            found = [self.compare(a, body) for a in copies]
            common = set.intersection(*({(r["kind"], r["side"], r["value"]) for r in f} for f in found))
            rows += [r for r in found[0] if (r["kind"], r["side"], r["value"]) in common]
        for addr, bodies in bodies_at.items():
            if len(bodies) < 2:
                continue
            norm = {}
            for b in bodies.values():
                i, f = b.numbers()
                norm.setdefault((frozenset(b.strings()), frozenset(i), frozenset(f)), b)
            if len(norm) > 1:
                first = min(bodies.values(), key=lambda b: (b.file, b.line))
                others = ", ".join(sorted(f"{b.name} ({b.file}:{b.line})" for b in bodies.values() if b is not first))
                rows.append(self._row(first.file, first.line, first.name, addr, "duplicate", "ours", others))
        # what many functions lack the same way comes from a macro or a helper, not a misreading
        spread = collections.defaultdict(set)
        for r in rows:
            if r["side"] == "xbox" and r["kind"] in ("string", "constant"):
                spread[(r["kind"], r["value"])].add(r["address"])
        return [r for r in rows if not (r["side"] == "xbox" and r["kind"] in ("string", "constant") and
                                        len(spread[(r["kind"], r["value"])]) >= COMMON)]

    def _row(self, file, line, name, addr, kind, side, value, detail=""):
        return {"file": file, "line": line, "function": name, "address": f"{addr:08x}", "kind": kind,
                "side": side, "value": value, "detail": detail}

    def below(self, body, depth=3):
        """The bodies of the functions ours calls, to depth, for what the Xbox inlined: a name
        defined up to four times is followed, a commoner one is not."""
        src = self.source
        seen, out, frontier = set(), [], [body]
        for _ in range(depth):
            nxt = []
            for b in frontier:
                for n in src.expand(b.idents()):
                    if n in seen:
                        continue
                    seen.add(n)
                    cands = src.by_simple.get(n, [])
                    if 0 < len(cands) <= 4:
                        nxt += [c for c in cands if c is not body]
            out += nxt
            frontier = nxt
            if len(out) > 400:
                break
        return out

    def compare(self, addr, body):
        x = self.xbox.features(addr)
        rows = []
        src = self.source
        inc_idents, inc_strings = src.included(body)
        idents = src.expand(body.idents() | inc_idents)
        below = self.below(body)
        below_idents, below_strings, below_ints, below_floats = set(), set(), set(), set()
        for b in below:
            below_idents |= b.idents()
            below_strings |= b.strings()
            i, f = b.numbers()
            below_ints |= i
            below_floats |= f
        below_idents = src.expand(below_idents)
        xcalls = [c for c in x.calls if not isinstance(c, tuple)]
        # the definition's own head is not a call
        qualified = {re.sub(r"\s", "", m.group(1)) for m in QCALL.finditer(body.code)} - {body.name}
        unqualified = {m.group(2) for m in CALL.finditer(body.code) if m.group(1) != "::"} - \
            {q.split("::")[-1] for q in qualified}
        xbelow, xbelow_strings, xbelow_floats, xbelow_ints = set(), set(), set(), set()
        for c in self.xcallees(addr, 2):
            if c in self.xbox.size and self.xbox.ordinary(c):
                fc = self.xbox.features(c)
                xbelow |= {d for d in fc.calls if not isinstance(d, tuple)}
                xbelow_strings |= set(fc.strings)
                xbelow_floats |= {r6(v) for v in list(fc.floats) + list(fc.loaded)}
                xbelow_ints |= set(fc.imms)

        def out(kind, side, value, detail=""):
            rows.append(self._row(body.file, body.line, body.name, addr, kind, side, value, detail))

        # strings
        ours = {s for s in body.strings() if len(re.findall(r"[A-Za-z0-9]", s)) >= 2}
        xs = {s for s in x.strings if len(re.findall(r"[A-Za-z0-9]", s)) >= 2}
        for s in sorted(xs - ours - below_strings - inc_strings):
            # a name a macro makes a string of, as the replication lists' and the name table's
            if s in idents or s in below_idents:
                continue
            if "NAME_" + s in idents or "NAME_" + s in below_idents or re.search(r"\.(cpp|h|c)$|\\", s):
                continue
            out("string", "xbox", s)
        for s in sorted(ours - xs - xbelow_strings):
            if any(s in t for t in xs):
                continue
            out("string", "ours", s)

        # callees the Xbox makes
        for c in sorted(set(xcalls)):
            if not self.xbox.ordinary(c) or c == addr:
                continue
            # a body of a few bytes is an accessor the linker folds with every other like it,
            # so its name says nothing
            if self.xbox.size.get(c, 0) < 20:
                continue
            n = simple(self.xname(c))
            if skip_callee(n) or n in self.classes:
                continue
            # a name our source does not define is one the Xbox's tables gave a helper ours inlines
            if n not in src.by_simple and n not in self.addrs_of:
                continue
            forms = {n, re.sub(r"^(event|exec|delegate)", "", n)}
            own = body.name.split("::")[0] if "::" in body.name else None
            quals = {src.parent.get(own) if q.split("::")[0] == "Super" else q.split("::")[0]
                     for q in qualified if q.split("::")[-1] in forms} - {None}
            mine = {o.split("::")[0] for o in self.ours.get(c, ()) if "::" in o}
            # a call on a class reaches the function of the nearest class above it that has one
            if quals and mine and not any(m in self.lineage(q) for q in quals for m in mine) and \
                    not forms & unqualified:
                # ours calls it by name, but on another class: AActor::Destroy against UObject::Destroy
                out("callee", "xbox", sorted(mine)[0] + "::" + n, f"{c:08x}")
                continue
            if (forms | CALLEE_ALIASES.get(n, set())) & (idents | below_idents):
                continue
            if any(simple(o) in idents for o in self.ours.get(c, ())):
                continue
            out("callee", "xbox", n, f"{c:08x}")

        # callees ours names that the Xbox does not call
        xreach = set(xcalls) | xbelow
        for m in QCALL.finditer(body.code):
            q = pc_ledger.srcindex.strip_templates(re.sub(r"\s", "", m.group(1)))
            # a call on a named class reaches that function itself, so the Xbox must call it directly
            self._ours_call(q, addr, set(xcalls), out)
        for m in CALL.finditer(body.code):
            if m.group(1):
                continue
            n = m.group(2)
            if n in KEYWORDS or n in self.classes or n in src.macros:
                continue
            self._ours_call(n, addr, xreach, out, free=True)

        # constants
        xints = set(x.imms)
        xfloats = {r6(v) for v in list(x.floats) + list(x.loaded)}
        xall_f = xfloats | {r6(float(v)) for v in xints if abs(v) < 1 << 24} | xbelow_floats
        xall_i = xints | xbelow_ints | {int(v) for v in xfloats if v == int(v) and abs(v) < 1 << 31}
        ints, floats = (set(v) for v in body.numbers())
        named = set()                               # what a named constant at file scope holds
        for i in idents:
            if i in src.macros:
                mi, mf = our_numbers(src.macros[i])
                ints |= {v for v in mi if abs(v) > 16}
                floats |= mf
            if i in src.consts:
                mi, mf = our_numbers(src.consts[i])
                named |= mf | {float(v) for v in mi}
        for c in sorted(ints):
            if -16 <= c <= 16 or c in (255, 65535):
                continue
            if self.xbox.image.lo <= c < self.xbox.image.hi:
                # the Xbox's reading takes an immediate in its own address range for a data
                # reference, so it can only be found among those
                continue
            if int_forms(c) & xall_i or float_forms(float(c)) & xall_f:
                continue
            if c > 0 and c & (c - 1) == 0 and c.bit_length() - 1 in xall_i:
                # a power of two the compiler made a shift
                continue
            if folded(float(c), ints, floats) & xall_f:
                continue
            out("constant", "ours", str(c))
        for v in sorted(floats):
            if v in TRIVIAL_FLOATS:
                continue
            if float_forms(v) & xall_f or (v == int(v) and int_forms(int(v)) & xall_i):
                continue
            if folded(v, ints, floats) & xall_f:
                continue
            out("constant", "ours", f"{v:g}")
        our_f = set()
        # a named constant can be read from memory where it is used, so its value only answers the Xbox's
        allf = floats | {float(c) for c in ints} | below_floats | {float(c) for c in below_ints} | named
        for v in allf:
            our_f |= float_forms(v)
        for v in sorted(xfloats):
            if v in TRIVIAL_FLOATS or math.isnan(v) or math.isinf(v) or v in COMPILER_FLOATS:
                continue
            if v in our_f:
                continue
            # a product or quotient of two of ours the compiler folded
            if any(v in folded(a, set(), allf) for a in allf):
                continue
            out("constant", "xbox", f"{v:g}")
        return rows

    def _ours_call(self, q, addr, xreach, out, free=False):
        targets = self.addrs_of.get(q)
        if not targets or addr in targets:
            return
        if free and any("::" in n for t in targets for n in self.ours.get(t, ())):
            # a bare name that is also a member somewhere: a member call, maybe virtual
            return
        if targets & xreach:
            return
        # a small function the Xbox may have inlined
        if all(self.xbox.size.get(t, 0) < 160 for t in targets):
            return
        out("callee", "ours", q, " ".join(f"{t:08x}" for t in sorted(targets)))


# --- output -----------------------------------------------------------------------------------

# a duplicate row names the other functions with their file and line; the line moves with any edit
# above it, so the key leaves it out (a settled value may still carry it)
LINE_NUMBER = re.compile(r":\d+\)")


def value_key(row):
    if row["kind"] == "string":
        return "sha1:" + hashlib.sha1(row["value"].encode()).hexdigest()[:10]
    if row["kind"] == "duplicate":
        return LINE_NUMBER.sub(")", row["value"])
    return row["value"]


def settled_value(s):
    return LINE_NUMBER.sub(")", s["value"]) if s["kind"] == "duplicate" else s["value"]


def settled_order(r):
    return (r["address"].lower(), r["kind"], r["side"], r["value"])


def load_settled():
    """every area's settled rows, each tagged with its file; also the files' problems"""
    out, problems = [], []
    for path in sorted(SETTLED.glob("*.csv")) if SETTLED.is_dir() else []:
        with path.open(newline="") as f:
            reader = csv.DictReader(f)
            if reader.fieldnames != SETTLED_FIELDS:
                problems.append(f"{path.relative_to(ROOT)}: the header must be {','.join(SETTLED_FIELDS)}")
                continue
            rows = list(reader)
        for n, r in enumerate(rows, 2):
            if r["kind"] not in KINDS or r["side"] not in ("xbox", "ours", "*") or \
                    not re.fullmatch(r"[0-9a-fA-F]{8}", r["address"] or ""):
                problems.append(f"{path.relative_to(ROOT)}:{n}: not a settled row: {','.join(r.values())}")
            r["file"] = path
        if [settled_order(r) for r in rows] != sorted(settled_order(r) for r in rows):
            problems.append(f"{path.relative_to(ROOT)}: rows out of order (--sort-settled sorts them)")
        out += rows
    return out, problems


def sort_settled():
    for path in sorted(SETTLED.glob("*.csv")):
        with path.open(newline="") as f:
            rows = list(csv.DictReader(f))
        rows.sort(key=settled_order)
        with path.open("w", newline="") as f:
            w = csv.DictWriter(f, SETTLED_FIELDS, lineterminator="\n")
            w.writeheader()
            for r in rows:
                w.writerow({k: r.get(k, "") for k in SETTLED_FIELDS})


def apply_settled(rows, settled):
    used = [False] * len(settled)
    keep = []
    for row in rows:
        hit = False
        for k, s in enumerate(settled):
            if s["address"].lower() == row["address"] and s["kind"] == row["kind"] and \
                    s["side"] in (row["side"], "*") and settled_value(s) in (value_key(row), "*"):
                used[k] = hit = True
        if not hit:
            keep.append(row)
    stale = [s for k, s in enumerate(settled) if not used[k]]
    return keep, stale


def module_of(file):
    parts = file.split("/")
    return "/".join(parts[:2]) if len(parts) > 2 else parts[0]


def summary_table(rows, key, label):
    counts = collections.defaultdict(collections.Counter)
    for r in rows:
        counts[key(r)][r["kind"]] += 1
    lines = [f"| {label} | " + " | ".join(KINDS) + " | total |",
             "|---|" + "---:|" * (len(KINDS) + 1)]
    for k in sorted(counts):
        c = counts[k]
        lines.append(f"| {k} | " + " | ".join(str(c[x]) for x in KINDS) + f" | {sum(c.values())} |")
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--src", type=Path, default=ROOT / "src")
    ap.add_argument("--files", nargs="+", default=[], help="only files whose path starts with one of these")
    ap.add_argument("--kind", nargs="+", default=[], choices=KINDS)
    ap.add_argument("--functions", help="only functions whose name matches this regular expression")
    ap.add_argument("--by", choices=("file", "kind", "function", "module"), default="file")
    ap.add_argument("--list", action="store_true", help="list the rows, sorted by file, line and kind")
    ap.add_argument("--all", action="store_true", help="settled rows too")
    ap.add_argument("--summary", action="store_true", help="write progress/source/summary.md")
    ap.add_argument("--report", type=Path, default=REPORT, help="where to write every row (default %(default)s)")
    ap.add_argument("--sort-settled", action="store_true", help="sort the settled files' rows, then run")
    ap.add_argument("--strict", action="store_true",
                    help="exit 1 while a row shown, a stale settled row or a settled file's problem is left")
    args = ap.parse_args()

    if args.sort_settled:
        sort_settled()

    check = Check(args.src.resolve())
    rows = check.run()
    settled, problems = load_settled()
    if not args.all:
        rows, stale = apply_settled(rows, settled)
    else:
        stale = []
    rows.sort(key=lambda r: (r["file"], int(r["line"]), KINDS.index(r["kind"]), r["side"], str(r["value"])))

    report = args.report
    report.parent.mkdir(parents=True, exist_ok=True)
    fields = ["file", "line", "function", "address", "kind", "side", "value", "key", "detail"]
    with report.open("w", newline="") as f:
        w = csv.DictWriter(f, fields)
        w.writeheader()
        for r in rows:
            w.writerow({**r, "key": value_key(r)})

    shown = [r for r in rows if (not args.files or any(r["file"].startswith(p) or
                                                       r["file"].startswith("src/" + p) for p in args.files))
             and (not args.kind or r["kind"] in args.kind)
             and (not args.functions or re.search(args.functions, r["function"]))]
    claims = check.source.claims
    bodies = {(c[4].file, c[4].line) for c in claims if c[4] is not None}
    head = (f"{len({c[0] for c in claims})} addresses in comments, {len(bodies)} bodies read, "
            f"{sum(1 for c in claims if c[4] is None)} declarations with no definition found, "
            f"{len(check.source.stray)} comments left above another; "
            f"{len(rows)} rows, {len(settled) - len(stale)} settled rows used")
    print(head, file=sys.stderr)
    if args.list:
        # a row on a table entry tools/functions_check.py flags, with no extents line: check the extent first
        flagged = set().union(*functions_check.check().values()) if shown else set()
        for r in shown:
            v = r["value"].replace("\n", "\\n") if r["kind"] == "string" else r["value"]
            a = int(r["address"], 16)
            print(f"{r['file']}:{r['line']}  {r['function']}  {r['address']}  {r['kind']}  {r['side']}  {v}"
                  + (f"  ({r['detail']})" if r["detail"] else "")
                  + ("  table?" if a in flagged and a not in check.extents else ""))
    else:
        keyf = {"file": lambda r: r["file"], "kind": lambda r: r["kind"], "function": lambda r: r["function"],
                "module": lambda r: module_of(r["file"])}[args.by]
        counts = collections.defaultdict(collections.Counter)
        for r in shown:
            counts[keyf(r)][r["kind"]] += 1
        for k in sorted(counts, key=lambda k: (-sum(counts[k].values()), k)):
            c = counts[k]
            print(f"{sum(c.values()):6d}  {k}  " + " ".join(f"{x}={c[x]}" for x in KINDS if c[x]))
    for s in stale:
        print(f"stale settled row: {s['file'].relative_to(ROOT)}: {s['address']} {s['kind']} {s['side']} {s['value']}",
              file=sys.stderr)
    for p in problems:
        print(p, file=sys.stderr)
    if args.summary:
        OUT.mkdir(parents=True, exist_ok=True)
        text = ["# Our source against the Xbox functions its comments name", "",
                "Written by `tools/source_check.py --summary`. Counts only: list a file's rows with",
                "`tools/source_check.py --list --files <path>`. Run on " + head + ".", "",
                "## By module", ""]
        text += summary_table(rows, lambda r: module_of(r["file"]), "Module")
        text += ["", "## By file", ""]
        text += summary_table(rows, lambda r: r["file"], "File")
        SUMMARY.write_text("\n".join(text) + "\n")
    if args.strict:
        # with --files, only the stale rows on addresses those files claim count against them
        def mine(path):
            return not args.files or any(path.startswith(p) or path.startswith("src/" + p) for p in args.files)
        claimed = collections.defaultdict(set)
        for c in claims:
            claimed[f"{c[0]:08x}"].add(c[1])
        left = len(shown) + len(problems) + sum(
            1 for s in stale if not args.files or any(mine(f) for f in claimed[s["address"].lower()]))
        if left:
            print(f"--strict: {left} left", file=sys.stderr)
            sys.exit(1)


if __name__ == "__main__":
    main()
