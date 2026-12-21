#!/usr/bin/env python3
"""The PC ledger: every function of the PC release's binaries, matched to the Xbox
executable this project decompiled, and what that says about our source.

usage: tools/pc_ledger.py [--readme] [--redundant] [--show MODULE:ADDRESS [MODULE:ADDRESS ...]]
       tools/pc_ledger.py --overrides
       tools/pc_ledger.py --unlisted

Needs the game set up with tools/setup_env.py and the PC function lists made by
tools/pc_functions.sh. Writes progress/pc/<binary>.csv, one row per function:

  address   the function's address in the PC binary
  size      its size in bytes
  status    same      it does what its Xbox counterpart does: our source stands
            review    it has a counterpart, but the code differs in a way that may matter
            changed   reviewed: it really differs, and our source needs the PC behaviour
            new       nothing on the Xbox matches it, our source does not have it, and the
                      game reaches it: still to write
            unused    as new, but nothing the game runs reaches it (only the editor, the
                      binaries the port replaces, or nothing at all)
            inline    a function from our headers, or a member the compiler generates
                      (copy constructor, operator=), that the Xbox build always inlined
            replaced  in a binary the port replaces (renderer, window, audio, GameSpy)
            library   C runtime, D3DX, exception-handling and other compiler-generated code
  xbox      the Xbox counterpart's address
  how       how the two were matched (name, vtable, calls, string), and for same and
            review, what differs (see codefeat.py for what is compared)
  name      the function's name, from the PC exports or the Xbox symbols

A person's decision on a function overrides the tools: progress/pc/reviewed.csv
lists them (binary, address, status, note), and progress/pc/pairs.csv (binary, address,
xbox, note) pairs a function with its Xbox counterpart where the tools pair it wrongly or
not at all; an empty xbox there means it has none. --show prints both functions' features
side by side, for reviewing one; give it several MODULE:ADDRESS to see them all from
one run of the ledger.

--overrides lists the virtuals a PC class overrides that our class does not: the Xbox linker
merges identical functions, so a PC override can pair with another class's copy and read
as same while our class inherits its base's. For each exported PC vtable, a slot whose
function is not the one in the same slot of the nearest ancestor with an exported vtable
(the ancestors from our source's DECLARE_CLASS and base classes) is an override; our class,
or one between it and that ancestor, must define the virtual. It writes nothing.
A PC class our source has under another name is listed in progress/pc/classes.csv (pc, ours,
note); each virtual the PC class itself defines must then be defined on ours, under the PC's
name or with the Xbox address it pairs with noted on it.
progress/pc/overrides.csv (binary, address, note) settles a PC override ours does not need,
with the reason. Every run of the ledger counts the rest in its summary (and so in README.md),
lists them, and ends with an error while there are any, after writing its files, so a lost
override cannot come back unnoticed; an overrides.csv row that no longer matches one is an
error too.

--unlisted counts, for each binary, the code that gets no row: functions Ghidra does not list and
no listed function calls, jumps to or points at. It writes nothing.
"""

import bisect
import collections
import csv
import difflib
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import codefeat  # noqa: E402
import pe  # noqa: E402
import progress  # noqa: E402
import srcindex  # noqa: E402

CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
SYSTEM = CACHE / "steam" / "GameData" / "System"
UNPACKED = CACHE / "pc" / "unpacked"
FUNCTIONS = CACHE / "pc" / "functions"
OUT = ROOT / "progress" / "pc"
REVIEWED = OUT / "reviewed.csv"
PAIRS = OUT / "pairs.csv"
SETTLED = OUT / "overrides.csv"
CLASSES = OUT / "classes.csv"
README = ROOT / "README.md"

# the binaries the ledger covers, and whether the port carries their code or replaces it
BINARIES = {
    "core.dll": "game", "engine.dll": "game", "ctgame.dll": "game", "ctmarkers.dll": "game",
    "gameplay.dll": "game", "ipdrv.dll": "game", "xgame.dll": "game", "xinterface.dll": "game",
    "SWRepublicCommando.exe": "game",
    "d3ddrv.dll": "replaced", "windrv.dll": "replaced", "alaudio.dll": "replaced", "gamespymgr.dll": "replaced",
}
# packed on disk, so it is read from the copy tools/unpack_pc_exe.py makes of it
PACKED = {"SWRepublicCommando.exe"}
# libraries linked into a binary whose functions have no names to tell them by: address ranges,
# end not included
LINKED_LIBRARIES = {
    "SWRepublicCommando.exe": [
        (0x1090BC48, 0x1094026A),  # D3DX 8, with its copies of libjpeg, libpng and zlib
        (0x10940A6C, 0x10941110),  # the C runtime's start-up code
    ],
}

CRT_DLLS = {"msvcr71.dll", "msvcp71.dll", "kernel32.dll", "user32.dll", "advapi32.dll", "winmm.dll", "gdi32.dll",
            "shell32.dll", "ole32.dll", "wsock32.dll", "ws2_32.dll", "version.dll", "dsound.dll", "dinput8.dll",
            "d3d8.dll", "ddraw.dll", "imm32.dll", "comctl32.dll", "comdlg32.dll", "oleaut32.dll"}
LIBRARY_NAMES = re.compile(r"^(`|Catch@|Unwind@|_DllMain@|__CRT_INIT@|__SEH_|_atexit$|__onexit$|__ArrayUnwind$|__all"
                           r"|__aull|__chkstk|__alloca|_alloca_probe|__ehhandler|__security|__purecall|___)")


# --- names -----------------------------------------------------------------------------

def demangle(names):
    names = list(names)
    if not names:
        return {}
    text = subprocess.run(["llvm-undname", "--no-calling-convention", "--no-access-specifier",
                           "--no-return-type"], input="\n".join(names), capture_output=True, text=True).stdout
    out = {}
    for block in text.split("\n\n"):
        lines = block.strip().split("\n")
        if len(lines) == 2 and not lines[1].startswith("error"):
            out[lines[0]] = lines[1]
    return out


def name_key(name):
    """A function's qualified name without its parameters: what both sides' names agree on."""
    name = re.sub(r"^(virtual |static )", "", name.strip())
    name = re.sub(r" \((compiler generated|ghidra text)\)$", "", name)
    depth = 0
    for k, c in enumerate(name):
        if c == "<":
            depth += 1
        elif c == ">":
            depth -= 1
        elif c == "(" and depth == 0 and not name[:k].endswith("operator"):
            name = name[:k]
            break
    name = re.sub(r"\b(class|struct|enum|union) ", "", name)
    return name.replace(" ", "")


# --- the xbox side ---------------------------------------------------------------------

class Xbox:
    def __init__(self):
        self.image = codefeat.xbe_image((CACHE / "xbox" / "Default.xbe").read_bytes())
        self.size = {}
        self.name = {}
        with open(ROOT / "progress" / "functions.csv") as f:
            for row in csv.DictReader(f):
                a = int(row["address"], 16)
                self.size[a] = int(row["size"])
                if not row["name"].startswith("FUN_"):
                    self.name[a] = row["name"]
        for path in ("symbols/manual.csv", "symbols/virtuals.csv", "symbols/natives.csv"):
            with open(ROOT / path) as f:
                for row in csv.DictReader(f):
                    a = int(row["address"], 16)
                    if a in self.size:
                        self.name[a] = f"{row['class']}::{row['name']}" if row["class"] else row["name"]
        with open(ROOT / "progress" / "done.txt") as f:
            for line in f:
                if line.startswith("#") or not line.strip():
                    continue
                a, n = line.split(None, 1)
                n = n.strip().removesuffix(" (xbox only)")
                if not n.startswith("FUN_"):
                    self.name[int(a, 16)] = n
        self.platform = progress.load_platform()
        self.lib = {a for a in self.size if progress.is_lib(a, self.name.get(a, ""))}
        self.starts = set(self.size)
        self._sorted = sorted(self.size)
        self.by_key = collections.defaultdict(list)
        for a, n in self.name.items():
            self.by_key[name_key(n)].append(a)
        self.vtables = {}
        with open(ROOT / "symbols" / "class-symbols.csv") as f:
            for row in csv.DictReader(f):
                if row["name"] == "vftable":
                    self.vtables[row["class"]] = int(row["address"], 16)
        text = [(va, va + len(d)) for va, d in self.image.ranges if va <= 0x11000 < va + len(d)]
        self.text = text[0] if text else (0x11000, 0x2C0000)
        self._feat = {}

    def ordinary(self, a):
        return a in self.size and a not in self.lib and a not in self.platform

    def features(self, a):
        if a not in self._feat:
            # Ghidra's size can stop at the end of the function's first chunk, as LoadMap's
            # does 4 KB short, so the body may run on to the next function
            k = bisect.bisect_right(self._sorted, a)
            end = max(a + self.size.get(a, 0x1000), self._sorted[k] if k < len(self._sorted) else 0)
            self._feat[a] = codefeat.features(self.image, a, lambda v: a <= v < end, self.starts)
        return self._feat[a]

    def vtable(self, cls):
        stops = set(self.vtables.values())
        va = self.vtables[cls]
        out = []
        while True:
            at = va + 4 * len(out)
            if out and at in stops:
                break
            t = self.image.u32(at)
            if not t or not self.text[0] <= t < self.text[1]:
                break
            out.append(t)
        return out


# --- the pc side -----------------------------------------------------------------------

def _padding(i):
    """Is instruction i alignment padding: int3, nop, or the do-nothing lea and mov the compiler pads with?"""
    if i.mnemonic in ("int3", "nop"):
        return True
    m = re.fullmatch(r"(\w+), (?:dword ptr )?\[(\w+)(?: \+ 0)?\]", i.op_str) if i.mnemonic == "lea" else None
    return bool(m and m.group(1) == m.group(2)) or i.mnemonic == "mov" and i.op_str == "edi, edi"


class Binary:
    def __init__(self, name, role):
        self.name, self.role = name, role
        self.pe = pe.load((UNPACKED if name in PACKED else SYSTEM) / name)
        self.image = codefeat.pc_image(self.pe)
        base = self.pe.image_base
        text = self.pe.section(".text")
        self.text = (base + text.va, base + text.va + text.vsize)
        self.size, self.ranges, self.gname = {}, {}, {}
        with open(FUNCTIONS / (Path(name).stem + ".csv")) as f:
            for row in csv.DictReader(f):
                a = int(row["address"], 16)
                self.size[a] = int(row["size"])
                self.ranges[a] = [tuple(int(x, 16) for x in r.split("-")) for r in row["ranges"].split()]
                self.gname[a] = row["name"]
        _, exports = self.pe.exports()
        self.exports = {}   # address -> mangled names
        self.by_mangled = {}
        for e in exports:
            if e.name and not e.forwarder:
                self.exports.setdefault(base + e.rva, []).append(e.name)
                self.by_mangled[e.name] = base + e.rva
        self.vtables = {}
        for mangled, a in self.by_mangled.items():
            m = re.fullmatch(r"\?\?_7(\w+)@@6B@", mangled)
            if m:
                self.vtables[m.group(1)] = a
        # where a vtable ends: the next one starts. Only some are exported, and with no RTTI
        # nothing lies between them, but every vtable's address is stored by its class's
        # constructors and destructors, so a pointer from code into data may start one
        stops = set(self.vtables.values())
        for site in self.reloc_sites():
            if self.text[0] <= site < self.text[1]:
                t = self.image.u32(site)
                if not self.text[0] <= t < self.text[1]:
                    stops.add(t)
        self.vtable_stops = stops
        # virtual functions Ghidra did not find (deleting destructors, mostly)
        for cls in self.vtables:
            for t in self.vtable(cls, stops):
                if t not in self.size:
                    self.size[t] = 0
                    self.ranges[t] = []
                    self.gname[t] = f"FUN_{t:08x}"
        self.merged = self._merge_splits()
        self._spans = sorted((lo, hi) for rs in self.ranges.values() for lo, hi in rs)
        # functions only pointers reach, such as the methods of classes whose vtables are not
        # exported (the move modes), or ones code pushes or stores as an address (xinterface's
        # AMenuBase::NextRight): a relocated pointer to code no function Ghidra found covers.
        # The builds start functions on 16 bytes; what is not aligned is an exception
        # handler's unwind code
        self.at_exit = set()
        self.found = {}  # functions Ghidra did not find: address -> what led to it
        sites = self.reloc_sites()
        for site in sites:
            t = self.image.u32(site)
            if not self.text[0] <= t < self.text[1] or t % 16:
                continue
            # from code, only an instruction's operand counts: a switch's jump table also sits in .text
            operand = "data"
            if self.text[0] <= site < self.text[1]:
                operand = self._immediate_operand(site)
                if not operand:
                    continue
                if operand == "push" and self._registers_at_exit(site + 4):
                    self.at_exit.add(t)
            if not self._covered(t):
                self._add(t, "a pointer in data" if operand == "data" else f"{operand} at {site:08x}")
        self._follow(not sites)
        self.starts = set(self.size)
        self._sorted = sorted(self.starts)
        self._feat = {}
        self._guard = {}
        self._extent = {}
        self.demangled = {}

    def _covered(self, a):
        """Whether address a is in a function Ghidra found, or is one added since."""
        if a in self.size:
            return True
        k = bisect.bisect_right(self._spans, (a, 1 << 32)) - 1
        return k >= 0 and self._spans[k][1] >= a

    def _add(self, a, why):
        self.size[a] = 0
        self.ranges[a] = []
        self.gname[a] = f"FUN_{a:08x}"
        self.found[a] = why

    def _follow(self, constants):
        """Adds the functions only a tail jump leads to, which Ghidra takes for no function of
        their own, and those the added ones call or jump to. With constants, for an image
        without relocations, also those whose address code pushes or stores."""
        uses = ("call", "jmp", "push", "mov") if constants else ("call", "jmp")

        def look(instructions):
            for i in instructions:
                m = re.fullmatch(r"(?:.*, )?(0x[0-9a-f]+)", i.op_str)
                t = int(m.group(1), 16) if m and i.mnemonic in uses else 0
                if self._may_start(t) and self._starts_function(t):
                    self._add(t, f"{i.mnemonic} at {i.address:08x}")
                    todo.append(t)

        todo = list(self.found)
        for lo, hi in self._spans:
            code = self.image.read(lo, hi + 1 - lo)
            # the bytes first, since disassembling every function takes minutes
            u32 = lambda k: int.from_bytes(code[k:k + 4], "little")
            if any(code[k] in (0xE8, 0xE9) and self._may_start((lo + k + 5 + u32(k + 1)) & 0xFFFFFFFF)
                   for k in range(len(code) - 4)) or \
                    constants and any(self._may_start(u32(k)) for k in range(len(code) - 3)):
                look(codefeat._md.disasm(code, lo))
        while todo:
            look(self._flow(todo.pop()))

    def _decode(self, a):
        """The instructions from a on, a few at a time: capstone decodes all it is given at once."""
        while True:
            some = list(codefeat._md.disasm(self.image.read(a, 0x40), a))
            if not some:
                return
            yield from some
            a = some[-1].address + some[-1].size

    def _flow(self, a):
        """The instructions of the function at a, found by following its jumps."""
        seen, todo = {}, [a]
        while todo:
            at = todo.pop()
            for i in self._decode(at):
                if i.address in seen or i.address != a and i.address in self.size:
                    break
                seen[i.address] = i
                if i.mnemonic.startswith("j") and i.op_str.startswith("0x"):
                    t = int(i.op_str, 16)
                    if i.mnemonic != "jmp" or 0 <= t - i.address < 0x80:  # a farther one may leave the function
                        todo.append(t)
                if i.mnemonic in ("ret", "jmp", "int3"):
                    break
        return [seen[k] for k in sorted(seen)]

    def _may_start(self, a):
        """Whether a function no listed one covers may start at a: on 16 bytes, after padding or
        a return."""
        if a % 16 or not self.text[0] < a < self.text[1] or self._covered(a):
            return False
        before = self.image.read(a - 3, 3)
        return before[2] in (0xCC, 0x90, 0xC3) or before[0] == 0xC2

    def _starts_function(self, a):
        """Whether the code at a is a function and not a far block of one: a block ends with its
        function's epilogue, uses its frame, or jumps back into it."""
        head = self.image.read(a, 6)
        if head[0] == 0xB8 and head[5] == 0xE9 or head[:2] == b"\xff\x25":
            return False  # an exception handler's stub, an import thunk
        for n, i in enumerate(self._decode(a)):
            if n == 0 and (i.mnemonic in ("pop", "leave", "ret", "int3", "nop", "add") or _padding(i)):
                return False
            if i.op_str == "ebp, esp":
                return True
            if "[ebp" in i.op_str or i.op_str == "esp, ebp":
                return False
            if (i.mnemonic == "call" or i.mnemonic.startswith("j")) and i.op_str.startswith("0x"):
                t = int(i.op_str, 16)
                if i.mnemonic != "call" and self._covered(t) and t not in self.size:
                    return False
            if i.mnemonic in ("ret", "jmp"):
                return True
        return True

    def unlisted(self):
        """The functions no row covers and nothing found leads to: address -> size, up to the next
        one, the next row or the padding before it."""
        table = lambda a: self.text[0] <= self.image.u32(a) < self.text[1]  # a switch's, at no function's start
        starts = [a for a in range((self.text[0] + 15) & ~15, self.text[1], 16)
                  if self._may_start(a) and not table(a) and self._starts_function(a)]
        ends = sorted(starts + [lo for lo, _ in self._spans] + list(self.found) + [self.text[1]])
        code = lambda a: self.image.read(a, ends[bisect.bisect_right(ends, a)] - a)
        return {a: len(code(a).rstrip(b"\xcc\x90")) for a in starts}

    def _immediate_operand(self, site):
        """"push" or "mov" when the four bytes at site are the immediate of a push or a mov
        (to a register or to memory), else None."""
        b = lambda k: self.image.read(site - k, 1)[0]
        if b(1) == 0x68:
            return "push"
        if 0xB8 <= b(1) <= 0xBF or (b(6) == 0xC7 and b(5) == 0x05) or (b(3) == 0xC7 and b(2) & 0xC0 == 0x40) or \
                (b(4) == 0xC7 and b(3) == 0x44 and b(2) == 0x24):
            return "mov"
        # to a field past the first 128 bytes, of a register's object or of the stack
        if b(6) == 0xC7 and 0x80 <= b(5) <= 0x87 and b(5) != 0x84 or b(7) == 0xC7 and b(6) == 0x84 or \
                b(2) == 0xC7 and b(1) <= 0x07 and b(1) not in (4, 5) or b(3) == 0xC7 and b(2) == 0x04:
            return "mov"
        return None

    def _registers_at_exit(self, va):
        """Whether the next call from va is the C runtime's atexit, with nothing else pushed
        first: a global object's destructor, which the compiler registers when it constructs
        the object. A static record's constructor may store a dozen fields in between."""
        for i in codefeat._md.disasm(self.image.read(va, 160), va, 16):
            if i.mnemonic == "push":
                return False
            if i.mnemonic == "call":
                return i.op_str.startswith("0x") and \
                    self.gname.get(int(i.op_str, 16), "") in ("_atexit", "atexit", "__onexit", "_onexit")
        return False

    def vtable(self, cls, stops=None):
        stops = stops if stops is not None else self.vtable_stops
        va = self.vtables[cls]
        out = []
        while True:
            at = va + 4 * len(out)
            if out and at in stops:
                break
            t = self.image.u32(at)
            if not t or not self.text[0] <= t < self.text[1]:
                break
            out.append(t)
        return out

    def _merge_splits(self):
        """Ghidra splits some functions where the code jumps forward over something to its own
        continuation: at a loop head, such as KWorldStep, and after each try block of a guard()ed
        function, whose catch funclets sit between the block and the code after it, such as
        appPlatformInit's. A start that the function before ends by jumping to, with only padding
        and catch or unwind funclets between, and that does not begin as a function does, is
        merged back; a merged piece can be followed by another."""
        merged = 0
        cur = None
        for b in sorted(self.size):
            if re.match(r"(Catch|Unwind)@", self.gname.get(b, "")):
                continue
            if cur is not None and self._continues(cur, b):
                self.ranges[cur] = self.ranges[cur] + self.ranges.pop(b)
                self.size[cur] += self.size.pop(b)
                self.gname.pop(b, None)
                merged += 1
                continue
            cur = b
        return merged

    def _continues(self, prev, b):
        """Does start b carry on function prev (see _merge_splits)?"""
        if not self.ranges.get(prev) or not self.ranges.get(b):
            return False
        end = max(hi for _, hi in self.ranges[prev]) + 1
        if not 0 <= b - end <= 0x400:
            return False
        # the last instruction is a jump to b
        tail = self.image.read(end - 5, 5)
        if not (tail[3] == 0xEB and end + tail[4] - (256 if tail[4] > 127 else 0) == b or
                tail[0] == 0xE9 and end + int.from_bytes(tail[1:5], "little", signed=True) == b):
            return False
        # between them only padding and funclets
        gap = set(range(end, b))
        for s, rs in self.ranges.items():
            if end <= s < b and re.match(r"(Catch|Unwind)@", self.gname.get(s, "")):
                for lo, hi in rs:
                    gap -= set(range(lo, hi + 1))
        x = end
        while x < b:
            if x not in gap:
                x += 1
                continue
            i = next(codefeat._md.disasm(self.image.read(x, 16), x, 1), None)
            if i is None or not _padding(i):
                return False
            x += i.size
        first = next(codefeat._md.disasm(self.image.read(b, 16), b, 1), None)
        return first is not None and first.mnemonic not in ("push", "sub", "enter") and "fs:" not in first.op_str

    def reloc_sites(self):
        """Addresses of every pointer the loader relocates, or none for an image without them."""
        try:
            return [self.pe.image_base + rva for rva in self.pe.base_relocs()]
        except (ValueError, IndexError, struct.error):
            return []

    def holds(self, a, va):
        """Whether address va belongs to the function at a, the last one listed before it: it is
        in the function, or in code that runs on from it, such as what follows a catch block and
        the jump tables. Code that starts anew, on 16 bytes after padding, is another function's."""
        if a not in self._extent:
            ranges = self.ranges.get(a)
            self._extent[a] = max(hi for _, hi in ranges) + 1 if ranges else \
                max((i.address + i.size for i in self._flow(a)), default=a)
        end = self._extent[a]
        if va < end or self.image.u32(va) in range(a, end):  # the second is a jump table's entry
            return True
        return not any(self.image.read(n - 1, 1)[0] in (0xCC, 0x90) or
                       n == end and not self.gname.get(a, "").startswith("Catch")
                       for n in range((end + 15) & ~15, va + 1, 16))

    def bounds(self, a):
        ranges = self.ranges.get(a)
        if ranges:
            return lambda v: any(lo <= v <= hi for lo, hi in ranges)
        k = bisect.bisect_right(self._sorted, a)
        end = self._sorted[k] if k < len(self._sorted) else self.text[1]
        return lambda v: a <= v < end

    def features(self, a):
        if a not in self._feat:
            self._feat[a] = codefeat.features(self.image, a, self.bounds(a), self.starts)
        return self._feat[a]

    def name_of(self, a):
        for m in self.exports.get(a, []):
            if m in self.demangled:
                return self.demangled[m]
        return self.guard_name(a) or self.gname.get(a, "")

    def guard_name(self, a):
        """The name the function's guard() block gives it. The PC build keeps guard/unguard,
        whose catch handler reports the function's name, so unexported functions have one."""
        if a in self._guard:
            return self._guard[a]
        self._guard[a] = None
        # within the function's own bytes: a tiny function would otherwise find the next one's
        code = self.image.read(a, min(24, self.size.get(a) or 24))
        k = code.find(b"\x6a\xff\x68")  # push -1 / push handler
        if k < 0:
            return None
        stub = self.image.u32(a + k + 3)
        if self.image.read(stub, 1) != b"\xb8":
            return None
        info = self.image.u32(stub + 1)
        if self.image.u32(info) not in (0x19930520, 0x19930521, 0x19930522):
            return None
        tries, table = self.image.u32(info + 12), self.image.u32(info + 16)
        # the outermost try block, the function's own guard, is listed last
        for t in reversed(range(min(tries or 0, 16))):
            count, handlers = self.image.u32(table + 20 * t + 12), self.image.u32(table + 20 * t + 16)
            for h in range(min(count or 0, 4)):
                at = self.image.u32(handlers + 16 * h + 12)
                name = self._name_in_handler(at)
                if name:
                    self._guard[a] = name
                    return name
        return None

    def _name_in_handler(self, at):
        code = self.image.read(at, 96)
        for i in codefeat._md.disasm(code, at):
            if i.mnemonic == "mov" and len(i.operands) == 2 and i.operands[1].type == codefeat.x86.X86_OP_MEM:
                ptr = codefeat._operand_addr(self.image, i.operands[1])
                if ptr is not None and ptr not in self.image.imports:
                    s = self.image.string(self.image.u32(ptr) or 0)
                    if s and re.fullmatch(r"[A-Za-z_][\w:~<>,=!+\-*/\[\]& ]*", s):
                        return s
            if i.mnemonic in ("ret", "jmp"):
                break
        return None

    def is_library(self, a):
        if LIBRARY_NAMES.match(self.gname.get(a, "")):
            return True
        if any(lo <= a < hi for lo, hi in LINKED_LIBRARIES.get(self.name, ())):
            return True
        code = self.image.read(a, 16)
        # the exception handler stub: mov eax, funcinfo / jmp __CxxFrameHandler
        if code[:1] == b"\xb8" and code[5:6] == b"\xe9":
            thunk = a + 10 + int.from_bytes(code[6:10], "little", signed=True)
            slot = self.image.u32(thunk + 2) if self.image.read(thunk, 2) == b"\xff\x25" else None
            if self.image.imports.get(slot, ("",))[0].startswith("__CxxFrameHandler"):
                return True
        # import thunks
        return code[:2] == b"\xff\x25"


# --- matching --------------------------------------------------------------------------

class Ledger:
    def __init__(self):
        self.xbox = Xbox()
        self.bins = {}
        for name, role in BINARIES.items():
            if not (FUNCTIONS / (Path(name).stem + ".csv")).exists() or \
                    name in PACKED and not (UNPACKED / name).exists():
                sys.exit(f"error: no function list for {name}; run tools/pc_functions.sh")
            self.bins[name] = Binary(name, role)
        mangled = set()
        for b in self.bins.values():
            for names in b.exports.values():
                mangled.update(names)
        dem = demangle(sorted(mangled))
        for b in self.bins.values():
            b.demangled = dem
        # who exports what, so a call through an import resolves to its function
        self.exporter = {}
        self.exporter_by_name = {}
        for b in self.bins.values():
            for m, a in b.by_mangled.items():
                self.exporter[(b.name.lower(), m)] = (b.name, a)
                self.exporter_by_name[m] = (b.name, a)
        self.match = {}   # (binary, address) -> (xbox address, how)
        self.inlined = {}  # (binary, address) -> the xbox function it is inlined into
        self.xmatched = collections.defaultdict(set)
        self.unpaired = set()  # (binary, address) a person found has no counterpart

    def game_bins(self):
        return [b for b in self.bins.values() if b.role == "game"]

    def candidates(self, b):
        return [a for a in sorted(b.starts) if not b.is_library(a)]

    def pair(self, b, a, x, how):
        key = (b.name, a)
        if key in self.match or key in self.unpaired:
            return False
        if how in ("calls", "string", "alike") and self.names_disagree(b, a, x):
            return False
        self.match[key] = (x, how)
        self.xmatched[x].add(key)
        return True

    def names_disagree(self, b, a, x):
        """Whether the PC function's own name rules out the Xbox one: a constructor or
        destructor of another class (the Xbox inlined this one and calls its parent's), or
        an Xbox function another PC function already has by name."""
        pn = b.name_of(a)
        if not pn or pn.startswith(("FUN_", "thunk_")):
            return False
        k = name_key(pn)
        xn = self.xbox.name.get(x)
        if xn and _structor(k) and _structor(name_key(xn)) and _structor(k) != _structor(name_key(xn)):
            return True
        named = [name_key(self.bins[ob].name_of(oa)) for ob, oa in self.xmatched.get(x, ())
                 if self.match[(ob, oa)][1] == "name"]
        return bool(named) and k not in named

    def by_hand(self):
        """The pairs a person made in pairs.csv, before any pass."""
        if not PAIRS.exists():
            return
        seen = set()
        with PAIRS.open() as f:
            for row in csv.DictReader(f):
                b, a = self.bins[row["binary"]], int(row["address"], 16)
                if (b.name, a) in seen:
                    sys.exit(f"error: {PAIRS.name} pairs {b.name} {a:08x} twice; keep one row")
                seen.add((b.name, a))
                if row["xbox"].strip():
                    self.pair(b, a, int(row["xbox"], 16), "by hand")
                else:
                    self.unpaired.add((b.name, a))

    def resolve(self, b, callee):
        """A PC callee as (binary, address), or None for the C runtime and system DLLs."""
        if isinstance(callee, tuple):
            _, name, dll = callee
            return self.exporter.get((dll, name))
        if b.text[0] <= callee < b.text[1]:
            return (b.name, callee)
        return None

    def mapped_calls(self, b, f):
        """The PC function's callees as Xbox addresses where they are matched; '?' where not;
        calls into the C runtime and system DLLs are left out."""
        out = []
        for c in f.calls:
            r = self.resolve(b, c)
            if r is None:
                continue
            rb = self.bins.get(r[0])
            if rb is not None and rb.is_library(r[1]):
                continue
            m = self.match.get(r)
            out.append(m[0] if m else ("?", r))
        return out

    def xbox_calls(self, f):
        return [c for c in f.calls if c not in self.xbox.lib]

    # pass 1: names
    def by_name(self):
        for b in self.game_bins():
            groups = collections.defaultdict(list)
            for a in self.candidates(b):
                n = b.name_of(a)
                if n and not n.startswith(("FUN_", "thunk_")):
                    groups[name_key(n)].append(a)
            for key, pcs in groups.items():
                # an Xbox function paired by hand is taken
                xs = [x for x in self.xbox.by_key.get(key, []) if self.xbox.ordinary(x) and
                      not any(self.match[k][1] == "by hand" for k in self.xmatched.get(x, ()))]
                if not xs:
                    continue
                if len(pcs) == 1 and len(xs) == 1:
                    self.pair(b, pcs[0], xs[0], "name")
                    continue
                # overloads: pair the most alike first
                scored = sorted(((similarity(b.features(a), self.xbox.features(x)), a, x) for a in pcs for x in xs),
                                reverse=True)
                used_a, used_x = set(), set()
                for s, a, x in scored:
                    if a in used_a or x in used_x or s < 0.5:
                        continue
                    used_a.add(a)
                    used_x.add(x)
                    self.pair(b, a, x, "name")
                # the Xbox linker folded overloads whose code came out identical, such as
                # DispatchCallback's INT and FName versions, which the PC keeps apart
                for a in pcs:
                    if a not in used_a:
                        twin = next((t for t in used_a if b.size[a] and b.size[a] == b.size[t] and
                                     codefeat.same_code(b.image, a, t, b.size[a], lambda v: b.text[0] <= v < b.text[1])),
                                    None)
                        if twin is not None:
                            self.pair(b, a, self.match[(b.name, twin)][0], "name")

    # pass 2: vtables
    def by_vtable(self):
        n = 0
        for b in self.game_bins():
            for cls in b.vtables:
                if cls not in self.xbox.vtables:
                    continue
                ps, xs = b.vtable(cls), self.xbox.vtable(cls)
                for a, x in zip(ps, xs):
                    if a in b.starts and not b.is_library(a) and self.xbox.ordinary(x):
                        n += self.pair(b, a, x, "vtable")
        return n

    # pass 3: callees in the same place
    def by_calls(self):
        added = 0
        for (bn, a), (x, how) in list(self.match.items()):
            b = self.bins[bn]
            pcs = self.mapped_calls(b, b.features(a))
            xs = self.xbox_calls(self.xbox.features(x))
            if not pcs or not xs:
                continue
            for p, q in _gaps(pcs, xs):
                rb, ra = p[1]
                # one xbox function can stand for copies in several PC binaries (templates, inlines)
                if self.xbox.ordinary(q) and not any(k[0] == rb for k in self.xmatched.get(q, ())):
                    if self.bins[rb].role == "game":
                        added += self.pair(self.bins[rb], ra, q, "calls")
        return added

    # pass 5: unmatched functions whose features are identical, and unique on both sides
    def by_fingerprint(self):
        pcs = collections.defaultdict(list)
        for b in self.game_bins():
            for a in self.candidates(b):
                if (b.name, a) not in self.match:
                    fp = fingerprint(b.features(a))
                    if fp:
                        pcs[fp].append((b, a))
        xs = collections.defaultdict(list)
        for x in self.xbox.size:
            if self.xbox.ordinary(x) and not self.xmatched.get(x):
                fp = fingerprint(self.xbox.features(x))
                if fp:
                    xs[fp].append(x)
        added = 0
        for fp, owners in pcs.items():
            if len(owners) == 1 and len(xs.get(fp, ())) == 1:
                b, a = owners[0]
                added += self.pair(b, a, xs[fp][0], "alike")
        return added

    # pass 4: strings only one function on each side uses
    def by_strings(self):
        pcs = collections.defaultdict(set)
        for b in self.game_bins():
            for a in self.candidates(b):
                for s in b.features(a).strings:
                    pcs[s].add((b.name, a))
        xs = collections.defaultdict(set)
        for x in self.xbox.size:
            if self.xbox.ordinary(x):
                for s in self.xbox.features(x).strings:
                    xs[s].add(x)
        added = 0
        for s, owners in pcs.items():
            if len(owners) == 1 and len(xs.get(s, ())) == 1:
                (bn, a), = owners
                x, = xs[s]
                if (bn, a) not in self.match and not self.xmatched.get(x):
                    if similarity(self.bins[bn].features(a), self.xbox.features(x)) >= 0.4:
                        added += self.pair(self.bins[bn], a, x, "string")
        return added

    # pass 6: what is left, by the rarest features two functions share
    def by_similarity(self):
        def rare(f):
            keys = {("s", k) for k in f.strings} | {("f", k) for k in f.floats}
            keys |= {("i", k) for k in f.imms if isinstance(k, int) and 0x100 <= k < 0xFFFF0000}
            keys |= {("o", k) for k in f.fields if k >= 0x40} | {("v", k) for k in f.vcalls if k >= 0x40}
            return keys
        index = collections.defaultdict(set)
        xfree = [x for x in self.xbox.size if self.xbox.ordinary(x) and not self.xmatched.get(x)]
        for x in xfree:
            for k in rare(self.xbox.features(x)):
                index[k].add(x)
        added = 0
        for b in self.game_bins():
            for a in self.candidates(b):
                if (b.name, a) in self.match:
                    continue
                f = b.features(a)
                if f.size < 32:
                    continue
                votes = collections.Counter()
                for k in rare(f):
                    owners = index.get(k, ())
                    if 0 < len(owners) <= 20:
                        for x in owners:
                            votes[x] += 1
                # ties by address: the votes come from sets, whose order changes from run to run
                top = sorted(votes, key=lambda x: (-votes[x], x))[:10]
                best = sorted(((similarity(f, self.xbox.features(x)), x) for x in top if votes[x] >= 2), reverse=True)
                if best and best[0][0] >= 0.75 and (len(best) == 1 or best[0][0] - best[1][0] >= 0.1):
                    x = best[0][1]
                    if not any(k[0] == b.name for k in self.xmatched.get(x, ())):
                        added += self.pair(b, a, x, "alike")
        return added

    def find_inlined(self):
        """Unmatched PC functions whose matched callers match their Xbox counterparts once
        the function is inlined into them: the Xbox build inlined it."""
        callers = collections.defaultdict(set)
        for b in self.game_bins():
            for a in self.candidates(b):
                if (b.name, a) not in self.match:
                    continue
                for c in b.features(a).calls:
                    r = self.resolve(b, c)
                    if r and r[0] in self.bins and self.bins[r[0]].role == "game" and r not in self.match \
                            and not self.bins[r[0]].is_library(r[1]):
                        callers[r].add((b.name, a))
        for _ in range(2):
            for r, cs in sorted(callers.items()):
                if r in self.inlined:
                    continue
                for bn, a in sorted(cs)[:4]:
                    x = self.match[(bn, a)][0]
                    if self.compare(self.bins[bn], a, x, set(self.inlined) | {r})[0] == "same":
                        self.inlined[r] = x
                        break

    def run(self):
        self.by_hand()
        self.by_name()
        self.by_vtable()
        while self.by_calls() + self.by_strings() + self.by_fingerprint():
            pass
        while self.by_similarity():
            while self.by_calls() + self.by_strings() + self.by_fingerprint():
                pass
        self.find_inlined()

    # --- what the PC uses ----------------------------------------------------------------

    def reach(self):
        """Which PC functions the game can reach. A function is reached from a root (an
        entry point, a pointer in data such as a vtable, a native table or a static
        initializer list, an exported native, or an import by another binary) through
        calls and through pointers in code. Sets self.reached, the game's functions reached
        without the editor's classes, and self.editor and self.replaced_only, those reached
        only from the editor's classes or only from the binaries the port replaces."""
        edges = collections.defaultdict(set)
        roots, editor_roots, replaced_roots = set(), set(), set()
        for b in self.bins.values():
            base, starts = b.pe.image_base, b._sorted

            def owner(va):
                k = bisect.bisect_right(starts, va) - 1
                return starts[k] if k >= 0 and b.holds(starts[k], va) else None

            editor_sites = set()
            for cls in b.vtables:
                if EDITOR_CLASS.search(cls):
                    editor_sites.update(b.vtables[cls] + 4 * k for k in range(len(b.vtable(cls))))
            sites = b.reloc_sites()
            for site in sites:
                t = b.image.u32(site)
                if t not in b.starts:
                    continue
                if b.text[0] <= site < b.text[1]:
                    # a pointer in code no function has, which nothing reaches, leads nowhere
                    o = owner(site)
                    if o is not None and o != t:
                        edges[(b.name, o)].add((b.name, t))
                    continue
                editor = site in editor_sites or EDITOR_VIRTUAL.search(b.name_of(t) or "")
                (editor_roots if editor else replaced_roots if b.role == "replaced" else roots).add((b.name, t))
            if b.pe.entry_rva:
                roots.add((b.name, base + b.pe.entry_rva))
            for a, names in b.exports.items():
                if any("exec" in n for n in names) and a in b.starts:
                    roots.add((b.name, a))
            if b.role == "replaced":
                # the binaries the port replaces are not walked: what they import counts as theirs
                for imp in b.pe.imports():
                    r = imp.name and self.exporter.get((imp.dll.lower(), imp.name))
                    if r:
                        replaced_roots.add(r)
                continue
            for a in starts:
                f = b.features(a)
                for c in list(f.calls) + [("imp", n, None) for n in f.regcalls]:
                    if isinstance(c, tuple) and c[2] is None:
                        r = self.exporter_by_name.get(c[1])
                    else:
                        r = self.resolve(b, c)
                    if r and r[1] in self.bins[r[0]].starts and r != (b.name, a):
                        edges[(b.name, a)].add(r)
                if not sites:
                    # no relocations (the unpacked exe): pointers in code show as constants
                    for lo, hi in b.ranges[a] or [(a, a + f.size - 1)]:
                        code = b.image.read(lo, hi + 1 - lo)
                        for k in range(len(code) - 3):
                            v = int.from_bytes(code[k:k + 4], "little")
                            if v in b.starts and v != a:
                                edges[(b.name, a)].add((b.name, v))
            if not sites:
                for sec in b.pe.sections:
                    if b.text[0] <= base + sec.va < b.text[1]:
                        continue
                    data = b.pe.read(sec.va, sec.raw_size)
                    for k in range(0, len(data) - 3, 4):
                        t = int.from_bytes(data[k:k + 4], "little")
                        if t in b.starts:
                            roots.add((b.name, t))

        def closure(start):
            seen, todo = set(start), list(start)
            while todo:
                for c in edges.get(todo.pop(), ()):
                    if c not in seen:
                        seen.add(c)
                        todo.append(c)
            return seen
        self.edges = edges
        self.reached = closure(roots)
        self.editor = closure(roots | editor_roots) - self.reached
        self.replaced_only = closure(roots | replaced_roots) - self.reached - self.editor

    def callers(self, b, a):
        """The functions whose code calls or points at (b, a)."""
        if not hasattr(self, "_callers"):
            self._callers = collections.defaultdict(set)
            for k, vs in self.edges.items():
                for v in vs:
                    self._callers[v].add(k)
        return self._callers.get((b.name, a), set())

    def callee_names(self, b, a):
        out = []
        for c in b.features(a).calls:
            r = self.exporter_by_name.get(c[1]) if isinstance(c, tuple) and c[2] is None else self.resolve(b, c)
            if r:
                out.append(self.bins[r[0]].name_of(r[1]) or "")
            elif isinstance(c, tuple):
                out.append(str(c[1]))
        return out

    def compiled(self, b, a):
        """("inline", why) for code the compiler writes, known by its shape, ("library", why) for a
        global object's destructor the start-up code registers with atexit, or None."""
        if a in b.at_exit:
            return "library", "compiler-generated: destroys a global object at exit (atexit registers it)"
        callees = self.callee_names(b, a)
        size = b.size[a] or b.features(a).size
        ins = [f"{i.mnemonic} {i.op_str}".strip() for i in codefeat._md.disasm(b.image.read(a, 32), a, 3)]
        head = " ; ".join(ins)
        # the start-up code IMPLEMENT_CLASS makes: one store of the class into its exported autoclass
        # pointer, and for a class with natives, a store of its native table and a jump to RegisterNatives
        stores = re.fullmatch(r"mov dword ptr \[(0x[0-9a-f]+)\], 0x[0-9a-f]+", ins[0]) if ins else None
        if stores and len(ins) > 1 and ins[1] == "ret" and \
                any(n.startswith("autoclass") for n in b.exports.get(int(stores.group(1), 16), ())):
            return "inline", "IMPLEMENT_CLASS makes it: the class's autoclass pointer"
        if stores and len(ins) > 2 and re.fullmatch(r"mov ecx, 0x[0-9a-f]+", ins[1]):
            jump = re.fullmatch(r"jmp (?:dword ptr \[)?(0x[0-9a-f]+)\]?", ins[2])
            if jump:
                target = int(jump.group(1), 16)
                name = b.image.imports.get(target, ("",))[0] if "[" in ins[2] else b.name_of(target) or ""
                if "RegisterNatives" in name:
                    return "inline", "registers the class's natives at start; ours registers them from its native tables"
        if any("eh_vector_destructor_iterator" in c for c in callees):
            return "inline", "a vector deleting destructor, made by the compiler"
        if size <= 64 and any("operator delete" in c or c == "??3@YAXPAX@Z" for c in callees) and \
                re.search(r"test byte ptr \[esp \+ 8\], 1", " ; ".join(
                    f"{i.mnemonic} {i.op_str}" for i in codefeat._md.disasm(b.image.read(a, size), a))):
            return "inline", "a scalar deleting destructor, made by the compiler"
        if size <= 12 and re.match(r"(ret( \w+)?|xor eax, eax ; ret( \w+)?|mov eax, \w+ ; ret( \w+)?|mov al, \w+ ; ret( \w+)?)( ;|$)", head):
            return "inline", "trivial (empty, or returns a constant): a body from a class declaration"
        if size <= 8 and ins and re.fullmatch(r"jmp 0x[0-9a-f]+", ins[0]):
            target = int(ins[0].split()[1], 16)
            return "inline", f"a jump to {b.name_of(target) or f'{target:08x}'}: a thunk the linker or compiler makes"
        if re.match(r"mov ecx, dword ptr \[ecx( \+ 0x[0-9a-f]+)?\] ; mov eax, dword ptr \[ecx\] ; jmp dword ptr \[eax", head):
            return "inline", "passes the call on to a member's virtual: a body from a class declaration"
        callers = self.callers(b, a)
        if callers and all(re.match(r"Unwind@", self.bins[bn].gname.get(c, "")) for bn, c in callers):
            return "inline", "only exception unwinding calls it: a destructor of a local, which the compiler writes or our headers have"
        return None

    def registers_class(self, b, a):
        """Whether the function is the static constructor IMPLEMENT_CLASS makes: it constructs
        the class's UClass."""
        for c in b.features(a).calls:
            r = self.resolve(b, c)
            if r and UCLASS_CONSTRUCTOR in self.bins[r[0]].exports.get(r[1], ()):
                return True
        return False

    def use(self, b, a):
        """None if the game reaches the function, else ("unused", why)."""
        key = (b.name, a)
        if not hasattr(self, "reached") or key in self.reached:
            return None
        if key in self.editor:
            return "unused", "only the editor reaches it (its classes, or virtuals such as PostEditChange)"
        if key in self.replaced_only:
            return "unused", "only the binaries the port replaces reach it"
        return "unused", "nothing reaches it"

    # --- judging a match ----------------------------------------------------------------

    def expand_pc(self, b, a, depth=2, keep=()):
        """The PC function's features with its small callees folded in, and its other
        callees as Xbox addresses ('?' where unmatched). The two builds inline different
        things, and the PC DLLs cannot inline what they import from each other. A callee
        whose Xbox counterpart is in keep (the Xbox function calls it too) stays a call."""
        f = b.features(a)
        acc = {k: collections.Counter(getattr(f, k)) for k in COMPARED}
        # a float constant another DLL exports, such as core.dll's NEAR_CLIPPING_PLANE, which
        # the Xbox build has in its own code
        for (name, disp), n in f.imports.items():
            r = self.exporter_by_name.get(name)
            if r and r[1] not in self.bins[r[0]].starts:
                fv = codefeat._as_float(self.bins[r[0]].image.u32(r[1] + disp) or 0)
                if fv is not None:
                    acc["floats"][fv] += n
        calls = []
        for c in f.calls:
            r = self.resolve(b, c)
            if r is None or r[0] not in self.bins:
                continue
            rb = self.bins[r[0]]
            if rb.is_library(r[1]):
                continue
            m = self.match.get(r)
            if depth and r != (b.name, a) and rb.features(r[1]).size <= SMALL and not (m and m[0] in keep):
                sub, sub_calls = self.expand_pc(rb, r[1], depth - 1, keep)
                for k in COMPARED:
                    acc[k].update(sub[k])
                calls += sub_calls
                continue
            m = self.match.get(r)
            calls.append(m[0] if m else ("?", r))
        return acc, calls

    def pc_of(self, x):
        """A PC function matched to the xbox function x: one the name or vtable pass found
        before one the other passes guessed, and the exe's copy only if no DLL has one."""
        return min(self.xmatched.get(x, ()), key=lambda k: (self.match[k][1] not in ("name", "vtable"),
                                                             k[0].endswith(".exe"), k), default=(None, None))

    def expand_xbox(self, x, depth=2, keep=()):
        f = self.xbox.features(x)
        acc = {k: collections.Counter(getattr(f, k)) for k in COMPARED}
        calls = []
        for c in f.calls:
            if c in self.xbox.lib or c not in self.xbox.size:
                continue
            if depth and c != x and self.xbox.features(c).size <= SMALL and c not in keep:
                sub, sub_calls = self.expand_xbox(c, depth - 1, keep)
                for k in COMPARED:
                    acc[k].update(sub[k])
                calls += sub_calls
                continue
            calls.append(c)
        return acc, calls

    def expand(self, b, a, x, keep=True):
        """Both functions' features and calls with small callees folded in, except, with
        keep, a callee both builds call: folding makes up for inlining only."""
        both = set(self.mapped_calls(b, b.features(a))) & set(self.xbox_calls(self.xbox.features(x))) if keep \
            else set()
        p, pcalls = self.expand_pc(b, a, keep=both)
        q, xcalls = self.expand_xbox(x, keep=both)
        return p, pcalls, q, xcalls

    def compare(self, b, a, x, force=None):
        """'same' or 'review', and a short account of what differs. Unpaired callees in
        force are compared inlined whatever their size. Small callees both builds call are
        first kept as calls, then folded in as well: each fits build differences the other
        misses, so either one finding no difference is enough, and the account comes from
        the first, which leaves out the callees' own constants."""
        status, diff = self._compare(b, a, x, force, True)
        if status == "review" and self._compare(b, a, x, force, False)[0] == "same":
            return "same", ""
        return status, diff

    def _compare(self, b, a, x, force, keep):
        force = self.inlined if force is None else force
        p, pcalls, q, xcalls = self.expand(b, a, x, keep)
        if REGISTER_CLASS <= {c[1] for c in b.features(a).calls if isinstance(c, tuple)}:
            # IMPLEMENT_CLASS: the PC builds the class's empty FGuid on the stack and copies it
            # into the arguments, where the xbox passes a static one
            for k in (0, 4, 8, 12):
                p["fields"].pop(k, None)
            p["imms"].pop(0, None)
        # calls in the same place on both sides are the same call; what is left over on one
        # side may be a function the other build inlined, so it is compared inlined
        paired = set()
        for i, j in _aligned(pcalls, xcalls):
            paired.add(("p", i))
            paired.add(("x", j))
        pleft = [c for i, c in enumerate(pcalls) if ("p", i) not in paired]
        xleft = [c for j, c in enumerate(xcalls) if ("x", j) not in paired]
        for c in list(pleft):
            if isinstance(c, tuple):
                rb, ra = c[1]
            elif c in xleft:
                continue
            else:
                rb, ra = self.pc_of(c)
            if rb and (self.bins[rb].features(ra).size <= INLINE or (rb, ra) in force):
                sub, sub_calls = self.expand_pc(self.bins[rb], ra, 1)
                for k in COMPARED:
                    p[k].update(sub[k])
                pleft.remove(c)
                pleft += sub_calls
        for c in list(xleft):
            if self.xbox.features(c).size <= INLINE and c not in pleft:
                sub, sub_calls = self.expand_xbox(c, 1)
                for k in COMPARED:
                    q[k].update(sub[k])
                xleft.remove(c)
                xleft += sub_calls
        diffs = []
        ps, qs = strings(p["strings"]), strings(q["strings"])
        if ps != qs:
            # counted, not quoted: the ledger is committed, and the strings are the game's
            diffs.append(f"strings +{sum((ps - qs).values())} -{sum((qs - ps).values())}")
        pf, qf = float_values(p["floats"] + p["loaded"]), float_values(q["floats"] + q["loaded"])
        if pf != qf:
            diffs.append(f"floats {_delta(pf, qf, str)}")
        known = collections.Counter(c for c in pleft if not isinstance(c, tuple))
        unknown = sum(1 for c in pleft if isinstance(c, tuple))
        xc = collections.Counter(xleft)
        if sum((xc - known).values()) != unknown or sum((known - xc).values()):
            diffs.append(f"calls {len(pcalls)}/{len(xcalls)}")
        if b.features(a).rets != self.xbox.features(x).rets:
            diffs.append("arguments")
        # the PC's UClass has 0x20 more bytes before ClassConstructor, which StaticConstructObject
        # calls like a virtual function
        shifted = min(p["vcalls"][CLASS_CONSTRUCTOR[0]] - q["vcalls"][CLASS_CONSTRUCTOR[0]],
                      q["vcalls"][CLASS_CONSTRUCTOR[1]] - p["vcalls"][CLASS_CONSTRUCTOR[1]])
        if shifted > 0:
            p["vcalls"][CLASS_CONSTRUCTOR[0]] -= shifted
            q["vcalls"][CLASS_CONSTRUCTOR[1]] -= shifted
            p["vcalls"], q["vcalls"] = +p["vcalls"], +q["vcalls"]
        # which slots are called, not how often: one build calls a virtual from two branches
        # where the other merged the calls into one
        if set(p["vcalls"]) != set(q["vcalls"]):
            diffs.append(f"vcalls {_delta(p['vcalls'], q['vcalls'], hex)}")
        weak = weak_score(p, q)
        if weak < WEAK:
            diffs.append(f"code {weak:.2f}")
        if diffs and ps == qs and len(ps) == 1 and event_wrapper(b.features(a)):
            # an event wrapper only packs its parameters and calls the script event its name
            # names; the builds pack them differently
            return "same", "event wrapper: " + "; ".join(diffs)
        return ("same" if not diffs else "review"), "; ".join(diffs)


def _structor(key):
    """The class a constructor or destructor name key belongs to, or None."""
    m = re.fullmatch(r"(?:.*::)?(\w+)::~?(\w+)", key)
    return m.group(1) if m and m.group(1) == m.group(2) else None


def event_wrapper(f):
    """Whether a PC function only builds FNames and FStrings and calls ProcessEvent."""
    imps = {c[1] for c in f.calls if isinstance(c, tuple)}
    return all(isinstance(c, tuple) for c in f.calls) and any(i.startswith("?ProcessEvent@UObject@@") for i in imps) and \
        all(i.startswith(("?ProcessEvent@UObject@@", "??0FName@@", "??0FString@@", "??1FString@@", "??4FString@@"))
            for i in imps) and not f.vcalls


# classes only the editor and its commandlets use
EDITOR_CLASS = re.compile(r"^UEditor|Commandlet$|Factory$|Exporter$|BrushBuilder$")
# virtual functions only the editor calls
EDITOR_VIRTUAL = re.compile(r"::(PreEditChange|PostEditChange|PostEditMove|PreEditUndo|PostEditUndo|CheckForErrors|"
                            r"RenderEditorInfo|RenderEditorSelected)(\(|$)")

UCLASS_CONSTRUCTOR = "??0UClass@@QAE@W4ENativeConstructor@@KKPAV0@1VFGuid@@PBD33KP6IXPAX@ZP8UObject@@AEXXZ@Z"
REGISTER_CLASS = {UCLASS_CONSTRUCTOR, "??0FGuid@@QAE@KKKK@Z"}
CLASS_CONSTRUCTOR = (0x100, 0xE0)  # offset of UClass::ClassConstructor on the PC and the Xbox
SMALL = 64  # bytes: callees this small are compared as if inlined,
INLINE = 256  # and callees this small too, when the other build has no copy of them
COMPARED = ("strings", "floats", "loaded", "vcalls", "fields", "imms")


def _aligned(pcs, xs):
    """Index pairs of calls that line up: the same matched callee, or an unmatched PC callee
    between the same matched calls as an Xbox one."""
    marks = [p if not isinstance(p, tuple) else object() for p in pcs]
    out = []
    i = j = 0
    for bi, bj, n in difflib.SequenceMatcher(None, marks, xs, autojunk=False).get_matching_blocks():
        if bi - i == bj - j:
            out += [(i + k, j + k) for k in range(bi - i) if isinstance(pcs[i + k], tuple)]
        out += [(bi + k, bj + k) for k in range(n)]
        i, j = bi + n, bj + n
    return out


def _gaps(pcs, xs):
    """Pairs of (unmatched PC callee, Xbox callee) that sit between the same matched calls."""
    marks = [p if not isinstance(p, tuple) else object() for p in pcs]
    out = []
    i = j = 0
    blocks = difflib.SequenceMatcher(None, marks, xs, autojunk=False).get_matching_blocks()
    for bi, bj, n in blocks:
        gp, gx = pcs[i:bi], xs[j:bj]
        if len(gp) == len(gx):
            out += [(p, q) for p, q in zip(gp, gx) if isinstance(p, tuple)]
        i, j = bi + n, bj + n
    return out


def fingerprint(f):
    """Everything compared, as one value; None for functions too small to tell apart."""
    parts = (tuple(sorted(f.strings.items())), tuple(sorted(f.floats.items())), tuple(sorted(f.imms.items(), key=repr)),
             tuple(sorted(f.fields.items())), tuple(sorted(f.vcalls.items())), len(f.calls))
    if sum(len(p) for p in parts[:5]) + parts[5] < 6:
        return None
    return parts


def float_values(counter):
    """The float constants a function uses, without how often it loads each one: one build
    keeps a constant in a register where the other loads it again. 0.0 and -0.0 are left
    out, since the builds make them without a constant (xorps, fldz, fchs) as often as with."""
    return collections.Counter({v: 1 for v in counter if v != 0.0})


def strings(counter):
    """The strings a function uses, without how often it loads each one, as with floats."""
    # assertion text and source file names only exist in the PC build
    return collections.Counter({s: 1 for s in counter if not re.search(r"\.(cpp|h)$", s, re.I)})


def _delta(a, b, fmt):
    plus = a - b
    minus = b - a
    parts = [f"+{fmt(k)}" for k in list(plus)[:3]] + [f"-{fmt(k)}" for k in list(minus)[:3]]
    more = len(plus) + len(minus) - len(parts)
    return " ".join(parts) + (f" +{more} more" if more > 0 else "")


# 0x1FFFFFFF and 0xE0000000 mask an array's packed count word, which the builds also do with shifts
TRIVIAL = {0, 1, 2, 3, 4, 8, 0xFFFFFFFF, 0x1FFFFFFF, 0xE0000000}
WEAK = 0.6  # below this, field offsets and constants differ too much to call two functions the same


def weak_score(p, q):
    """How alike the field offsets and constants are: the build differences show up here,
    but so do changes the other features miss (a different offset, a changed number). As with
    floats and strings, which ones appear counts, not how often: one build keeps a field's value
    or a constant in a register where the other reads it again.

    Offsets under 16 count only when both sides use them. Most are a small struct copied
    field by field, which the other build copies with movs, or an array's data and count
    reached through a pointer, which the other build keeps in a register. So do "offsets"
    of 64 KB and more: those are a global's address, which is never the same in both builds."""
    def keep(c):
        return collections.Counter({k: 1 for k in c if k not in TRIVIAL})

    def fields(c, other):
        return collections.Counter({k: 1 for k in c if k < 0 or 16 <= k < 0x10000 or k in other})
    return _jaccard(fields(p["fields"], q["fields"]) + keep(p["imms"]),
                    fields(q["fields"], p["fields"]) + keep(q["imms"]))


def _jaccard(a, b):
    total = sum((a | b).values())
    return sum((a & b).values()) / total if total else 1.0


def similarity(p, q):
    """0..1: how alike two functions' features are, for choosing between candidates."""
    parts = [(4, p.strings, q.strings), (2, p.floats, q.floats), (2, p.vcalls, q.vcalls),
             (1, p.fields, q.fields), (1, p.imms, q.imms),
             (2, collections.Counter(len(p.calls) * [0]), collections.Counter(len(q.calls) * [0]))]
    num = den = 0.0
    for w, a, b in parts:
        if a or b:
            num += w * _jaccard(a, b)
            den += w
    size = min(p.insns, q.insns) / max(p.insns, q.insns, 1)
    return (num / den if den else 1.0) * 0.8 + 0.2 * size


# --- output ----------------------------------------------------------------------------

def load_reviewed():
    out = {}
    if REVIEWED.exists():
        with REVIEWED.open() as f:
            for row in csv.DictReader(f):
                key = (row["binary"], int(row["address"], 16))
                if key in out:
                    # two people's verdicts on one function: the later would win without a word
                    sys.exit(f"error: {REVIEWED.name} has {key[0]} {key[1]:08x} twice; keep one row")
                if row["status"] not in STATUSES:
                    sys.exit(f"error: {REVIEWED.name}: {key[0]} {key[1]:08x} has no status {row['status']!r}")
                out[key] = (row["status"], row["note"])
    return out


def write(ledger):
    OUT.mkdir(parents=True, exist_ok=True)
    reviewed = load_reviewed()
    source = srcindex.index()
    totals = {}
    for b in ledger.bins.values():
        counts = collections.Counter()
        sizes = collections.Counter()
        rows = []
        for a in sorted(b.starts):
            name = b.name_of(a)
            x, how = "", ""
            if b.is_library(a):
                status = "library"
            elif b.role == "replaced":
                status = "replaced"
            elif (b.name, a) in ledger.match:
                xa, how = ledger.match[(b.name, a)]
                x = f"{xa:08x}"
                status, diff = ledger.compare(b, a, xa)
                # an unexported PC function has no name of its own, so a pair the name or vtable
                # passes found goes by the Xbox function's name
                trusted = how in ("name", "vtable")
                if status == "review" and (boilerplate(name) or trusted and boilerplate(ledger.xbox.name.get(xa, ""))) \
                        and not any(d.startswith(("strings", "floats")) for d in diff.split("; ")):
                    # destructors and the constructors DECLARE_CLASS makes are mostly code the
                    # compiler writes (member cleanup, vtable setup), which the builds lay out
                    # differently; they are judged on their strings and constants alone
                    status, diff = "same", "constructor or destructor: " + diff
                if diff:
                    how += ": " + diff
                if not name or name.startswith(("FUN_", "thunk_FUN_")):
                    name = ledger.xbox.name.get(xa, name)
            elif (b.name, a) in ledger.inlined:
                xa = ledger.inlined[(b.name, a)]
                status, how = "inline", f"inlined into {ledger.xbox.name.get(xa, f'{xa:08x}')} on the Xbox"
            elif ledger.registers_class(b, a):
                status, how = "inline", "made by IMPLEMENT_CLASS"
            else:
                status, how = unmatched(name, source)
                if status == "new" and (not name or name.startswith(("FUN_", "thunk_FUN_"))):
                    status, how = ledger.compiled(b, a) or (status, how)
                if status in ("new", "review"):
                    # what nothing reaches is unused, ours or not
                    unused = ledger.use(b, a)
                    if unused:
                        status, how = unused[0], (f"{how}; {unused[1]}" if how else unused[1])
            if (b.name, a) in reviewed:
                if reviewed[(b.name, a)][0] == status and status in ("inline", "library") and how and \
                        ledger.compiled(b, a) == (status, how):
                    REDUNDANT.append((b.name, a))
                status, note = reviewed[(b.name, a)]
                how = f"{how}; reviewed: {note}" if how else f"reviewed: {note}"
            size = b.size[a] or b.features(a).size
            counts[status] += 1
            sizes[status] += size
            rows.append((f"{a:08x}", size, status, x, how, name))
        with (OUT / (Path(b.name).stem + ".csv")).open("w", newline="") as f:
            w = csv.writer(f, lineterminator="\n")
            w.writerow(["address", "size", "status", "xbox", "how", "name"])
            w.writerows(rows)
        totals[b.name] = (counts, sizes)
    return totals


REDUNDANT = []  # hand rows the tool's code-shape rules settle the same way
STATUSES = ["same", "review", "changed", "new", "unused", "inline", "replaced", "library"]


def boilerplate(name):
    name = re.sub(r"^(virtual |static )", "", name)
    if "destructor" in name or "::~" in name or "::InternalConstructor" in name:
        return True
    m = re.fullmatch(r"(?:.*::)?(\w+)::(\w+)\((?:void)?\)", name)
    return bool(m and m.group(1) == m.group(2))


def unmatched(name, source):
    """The status of a function no Xbox function matched."""
    key = srcindex.strip_templates(name_key(name)) if name else ""
    free = re.fullmatch(r"(?:virtual |static )?([\w~]+)\((.*)\)", name or "")
    if free and "::" not in key and key in source:
        # a free function: our source's overload with the same parameter types, if any
        key = f"{key}#{srcindex.signature(free.group(2))}"
    m = re.fullmatch(r"(?:.*::)?(\w+)::(~?\w+|operator=)\((.*)\)(?: const)?", re.sub(r"^(virtual |static )", "", name))
    if source.get(key) == "h":
        return "inline", "in our headers"
    cls_key, _, fn_key = key.rpartition("::")
    if cls_key in TEMPLATES:
        # an instance of a template our headers define, under the PC's name without arguments
        return "inline", f"an instance of our {cls_key} template"
    if fn_key in ("StaticClass", "StaticPackageName", "operatornew") and source.get(f"{cls_key}::{fn_key}") != "cpp":
        return "inline", "made by DECLARE_CLASS"
    if fn_key and source.get(f"{cls_key}::event{fn_key}") == "h":
        # the PC keeps the event wrapper out of line under the event's name
        return "inline", "event wrapper, in our headers"
    if m:
        # our source's names carry no parameters, so a class that defines one constructor
        # must not make the compiler's others look like ours: a default constructor, copy
        # constructor or assignment is the compiler's unless our source defines that one
        cls, fn, args = m.groups()
        bare = srcindex.strip_templates(cls)
        copy = re.fullmatch(rf"(class |struct )?{re.escape(cls)} const ?&", args) and fn in (cls, "operator=")
        default = fn == cls and args in ("void", "")
        own = source.get(key + ("(copy)" if copy else "()" if default else ""))
        if (copy or default) and own == "h":
            return "inline", "in our headers"
        if (copy or default) and own != "cpp" or \
                source.get(key) != "cpp" and (fn == "~" + cls or bare in GENERATED_NAMES):
            return "inline", "compiler-generated"
    if "deleting destructor" in name:
        return "inline", "compiler-generated"
    if source.get(key) == "cpp":
        return "review", "in our source, but no Xbox function matched"
    return "new", ""


GENERATED_NAMES = set()
# templates our headers define, whose PC instances carry no template arguments in their names
TEMPLATES = {"TArray", "TArrayNoInit", "TTransArray", "TLazyArray", "TMap", "TMultiMap", "TMapBase", "TList",
             "TDoubleLinkedList"}


def summary(ledger, totals):
    lines = ["| Binary | " + " | ".join(s.capitalize() for s in STATUSES) + " |",
             "|---|" + "---:|" * len(STATUSES)]
    grand, grand_bytes = collections.Counter(), collections.Counter()
    for name, (counts, sizes) in totals.items():
        lines.append(f"| `{name}` | " + " | ".join(f"{counts[s]:,}" for s in STATUSES) + " |")
        grand.update(counts)
        if ledger.bins[name].role == "game":
            grand_bytes.update(sizes)
    lines.append("| **Total** | " + " | ".join(f"**{grand[s]:,}**" for s in STATUSES) + " |")
    game = sum(grand_bytes[s] for s in ("same", "review", "changed", "new", "unused", "inline"))
    share = ", ".join(f"{s} {100 * grand_bytes[s] / game:.1f}%"
                      for s in ("same", "inline", "review", "changed", "new", "unused"))
    xs = [x for x in ledger.xbox.size if ledger.xbox.ordinary(x)]
    found = [x for x in xs if ledger.xmatched.get(x) or x in ledger.inlined.values()]
    xbytes = sum(ledger.xbox.size[x] for x in xs)
    fbytes = sum(ledger.xbox.size[x] for x in found)
    lines += ["", f"By size, the game binaries' code is {share}. "
                  f"{len(found):,} of the Xbox executable's {len(xs):,} game functions "
                  f"({100 * fbytes / xbytes:.1f}% of its bytes) have a PC counterpart."]
    return "\n".join(lines)


def write_names(ledger):
    """Xbox functions whose PC counterpart has a different, real name: the Xbox names were
    worked out by hand, the PC ones come from export tables and guard() blocks."""
    rows = []
    for x, keys in sorted(ledger.xmatched.items()):
        xn = ledger.xbox.name.get(x, "")
        names = set()
        for bn, a in keys:
            if ledger.match[(bn, a)][1] == "name":
                names = set()
                break
            n = ledger.bins[bn].name_of(a)
            if n and not n.startswith(("FUN_", "thunk_", "Catch@", "Unwind@")):
                names.add(re.sub(r"^(virtual |static )", "", n))
        # several different names: the xbox linker folded identical functions into one
        if len({name_key(n) for n in names}) != 1:
            continue
        pn = sorted(names)[0]
        if not xn or name_key(xn) != name_key(pn):
            rows.append((f"{x:08x}", xn, pn))
    with (OUT / "xbox-names.csv").open("w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["xbox", "xbox_name", "pc_name"])
        w.writerows(rows)


def our_bases():
    """{class: its base} as our source declares it: DECLARE_CLASS's super class, else the first
    base in the class's definition."""
    bases = {}
    for path in sorted((ROOT / "src").rglob("*")):
        if path.suffix not in (".h", ".cpp", ".inl") or any(s in path.parts for s in srcindex.SKIP):
            continue
        text = srcindex._strip_comments(path.read_text(errors="replace"))
        for m in re.finditer(r"DECLARE_(?:BASE_)?CLASS\(\s*(\w+)\s*,\s*(\w+)", text):
            if m.group(1) != m.group(2):
                bases[m.group(1)] = m.group(2)
        for m in re.finditer(r"\b(?:class|struct)\s+(?:[A-Z_]+_API\s+)?(\w+)\s*(?:final\s*)?:\s*(?:public|protected|private)?"
                             r"\s*(?:virtual\s+)?(\w+)[^;{]*\{", text):
            if m.group(1) != m.group(2):
                bases.setdefault(m.group(1), m.group(2))
    return bases


def _method(name):
    """The bare method name in a demangled or guard name: Tick in 'virtual AActor::Tick(float)'."""
    m = re.search(r"::(~?\w+|operator\W+)\s*\(", name) or re.search(r"::(~?\w+)$", name)
    return m.group(1) if m else None


def _deleting_destructor(b, a):
    """Whether the function is a deleting destructor the compiler makes: it tests the flags
    argument for an array (2) or for freeing (1) before anything else."""
    code = b.image.read(a, 16)
    return code.startswith(b"\x53\x8a\x5c\x24\x08\xf6\xc3\x02") or b"\xf6\x44\x24\x08\x01" in code


def lost_overrides(ledger):
    """(binary, class, slot, PC function, method, ancestor) for each slot a PC class overrides
    and our class does not, unless overrides.csv settles it; the classes with a PC vtable our
    source does not declare; and the overrides.csv rows that no longer match one."""
    settled, used = set(), set()
    if SETTLED.exists():
        with open(SETTLED) as f:
            settled = {(r["binary"], int(r["address"], 16)) for r in csv.DictReader(f)}
    aliases = {}
    if CLASSES.exists():
        with open(CLASSES) as f:
            aliases = {r["pc"]: r["ours"] for r in csv.DictReader(f)}
    bases = our_bases()
    idx = srcindex.index()
    paired, noted = _paired(), _noted()
    vt_of = {}
    for b in ledger.bins.values():
        for cls in b.vtables:
            vt_of.setdefault(cls, b)

    def resolve(b, a):
        # a slot holding an inherited virtual from another binary holds a thunk to its import
        if b.image.read(a, 2) == b"\xff\x25":
            imp = b.image.imports.get(b.image.u32(a + 2))
            if imp and (imp[1], imp[0]) in ledger.exporter:
                return ledger.exporter[(imp[1], imp[0])]
        return b.name, a

    out, unknown = [], set()
    for b in ledger.bins.values():
        for cls in sorted(b.vtables):
            if cls not in bases:
                unknown.add((b.name, cls))
                continue
            between, anc = [cls], bases[cls]
            while anc not in vt_of and anc in bases and anc not in between:
                between.append(anc)
                anc = bases[anc]
            if anc not in vt_of:
                continue
            ab = vt_of[anc]
            mine, theirs = b.vtable(cls), ab.vtable(anc)
            for slot in range(min(len(mine), len(theirs))):
                pc, base = resolve(b, mine[slot]), resolve(ab, theirs[slot])
                if pc == base:
                    continue
                pb, pa = ledger.bins[pc[0]], pc[1]
                bb, ba = ledger.bins[base[0]], base[1]
                if _deleting_destructor(pb, pa):
                    continue
                # the same code compiled again for the class (return 1, return SuperField), or
                # one that only calls the base's inside the PC's guard block: no loss
                if pb.size.get(pa) and pb.size.get(pa) == bb.size.get(ba) and \
                        pb.image.read(pa, pb.size[pa]) == bb.image.read(ba, bb.size[ba]):
                    continue
                f = pb.features(pa)
                # both pair with one Xbox function and read alike: the Xbox has the same code in both
                # slots, the PC compiled it twice (UTexModifier::MaterialUSize and UModifier's)
                g = bb.features(ba)
                if paired.get(pc) and paired.get(pc) == paired.get(base) and \
                        all(getattr(f, k) == getattr(g, k) for k in COMPARED + ("calls", "globals")):
                    continue
                calls = [resolve(pb, c) if isinstance(c, int) else
                         ledger.exporter.get((c[2], c[1]), c) if len(c) == 3 else c for c in f.calls]
                if calls == [base] and not (f.vcalls or f.strings or f.globals or f.fields or f.imms):
                    continue
                names = [ledger.bins[base[0]].name_of(base[1]), pb.name_of(pa)]
                method = next((m for m in map(_method, names) if m), None)
                if any("destructor" in n or "::~" in n for n in names) or (method or "").startswith("~"):
                    continue
                if method and any(f"{k}::{method}" in idx for k in between):
                    continue
                # ours names it differently: the Xbox function the PC's pairs with is written on
                # a definition of our class (the markers' Update is our IsLastStage)
                if any(k in noted.get(paired.get(pc), ()) for k in between):
                    continue
                if pc in settled:
                    used.add(pc)
                    continue
                out.append((b.name, cls, slot, pc, method or "?", anc))
    # the PC classes ours has under another name: each virtual the PC class itself defines
    for pcname, ours in aliases.items():
        b = vt_of.get(pcname)
        if not b:
            continue
        unknown.discard((b.name, pcname))
        for slot, a in enumerate(b.vtable(pcname)):
            pc = resolve(b, a)
            pb, pa = ledger.bins[pc[0]], pc[1]
            name = pb.name_of(pa)
            if f"{pcname}::" not in name or _deleting_destructor(pb, pa):
                continue
            method = _method(name)
            if not method or method.startswith("~") or f"{ours}::{method}" in idx or \
                    ours in noted.get(paired.get(pc), ()):
                continue
            if pc in settled:
                used.add(pc)
                continue
            out.append((b.name, pcname, slot, pc, method, f"our {ours}"))
    return out, unknown, sorted(settled - used)


def _paired():
    """{(binary, PC address): Xbox address} from the ledger's last run."""
    out = {}
    for name in BINARIES:
        path = ROOT / "progress" / "pc" / (Path(name).stem + ".csv")
        if path.exists():
            with open(path) as f:
                for row in csv.DictReader(f):
                    if row["xbox"]:
                        out[(name, int(row["address"], 16))] = int(row["xbox"], 16)
    return out


def _noted():
    """{Xbox address: classes} for each address our source writes on a class's member: in the
    class's CppText header, on a Class:: definition just below it, or inside the class's body."""
    out = collections.defaultdict(set)
    for path in sorted((ROOT / "src").rglob("*")):
        if path.suffix not in (".h", ".cpp", ".inl") or any(s in path.parts for s in srcindex.SKIP):
            continue
        lines = path.read_text(errors="replace").splitlines()
        owner = None
        for k, line in enumerate(lines):
            m = re.match(r"\s*(?:class|struct)\s+(?:[A-Z_]+_API\s+)?(\w+)\s*(?::[^;]*)?$", line)
            if m and k + 1 < len(lines) and "{" in lines[k + 1] or m and line.rstrip().endswith("{"):
                owner = m.group(1)
            elif line.startswith("};"):
                owner = None
            for a in re.findall(r"//.*?\b0x(00[0-9a-f]{6})\b", line):
                cls = path.stem if path.parent.name == "CppText" else owner
                if not cls:
                    for nxt in lines[k + 1:k + 4]:
                        q = re.search(r"\b(\w+)::~?\w+\s*\(", nxt)
                        if q:
                            cls = q.group(1)
                            break
                if cls:
                    out[int(a, 16)].add(cls)
    return out


def main():
    args = sys.argv[1:]
    if "--unlisted" in args:
        for name, role in BINARIES.items():
            b = Binary(name, role)
            sizes = b.unlisted().values()
            print(f"{name}: {len(b.found)} found besides Ghidra's; {len(sizes):,} unlisted, {sum(sizes):,} bytes")
        return
    ledger = Ledger()
    if "--overrides" in args:
        misses, unknown, stale = lost_overrides(ledger)
        per_bin = collections.Counter(m[0] for m in misses)
        for bn in sorted(per_bin):
            print(f"{bn}: {per_bin[bn]}")
            by_cls = collections.defaultdict(list)
            for m in misses:
                if m[0] == bn:
                    by_cls[m[1]].append(m)
            for cls in sorted(by_cls):
                print(f"  {cls} ({len(by_cls[cls])}, over {by_cls[cls][0][5]}):")
                for _, _, slot, (pbn, pa), method, _ in by_cls[cls]:
                    where = "" if pbn == bn else f" in {pbn}"
                    print(f"    slot 0x{4 * slot:x} {method} {pa:08x}{where} {ledger.bins[pbn].name_of(pa)}")
        if unknown:
            print(f"classes with a PC vtable our source does not declare: {len(unknown)}")
            for bn, cls in sorted(unknown):
                print(f"  {bn} {cls}")
        for bn, a in stale:
            print(f"overrides.csv settles {bn},{a:08x}, which is no longer a lost override")
        return
    ledger.run()
    ledger.reach()
    if "--show" in args:
        specs = [s for s in args[args.index("--show") + 1:] if not s.startswith("--")]
        if not specs:
            sys.exit("error: --show needs MODULE:ADDRESS")
        for i, spec in enumerate(specs):
            bn, addr = spec.split(":")
            if i:
                print()
            show(ledger, next(b for b in ledger.bins.values() if bn in (b.name, Path(b.name).stem)), int(addr, 16))
        return
    totals = write(ledger)
    write_names(ledger)
    if "--redundant" in args:
        for bn, a in REDUNDANT:
            print(f"redundant {bn},{a:08x}")
    misses, _, stale = lost_overrides(ledger)
    text = summary(ledger, totals) + (
        f" {len(misses)} virtuals a PC class overrides are missing from ours (`--overrides`); "
        f"{sum(1 for _ in open(SETTLED)) - 1 if SETTLED.exists() else 0} more are settled in overrides.csv.")
    print(text)
    if "--readme" in args:
        body = README.read_text()
        new = re.sub(r"(<!-- pc-ledger -->).*?(<!-- /pc-ledger -->)", lambda m: f"{m.group(1)}\n{text}\n{m.group(2)}",
                     body, flags=re.S)
        if new == body and text not in body:
            sys.exit("error: pc-ledger markers not found in README.md")
        README.write_text(new)
    if misses or stale:
        for bn, cls, slot, (pbn, pa), method, _ in misses:
            print(f"lost override: {bn} {cls} slot 0x{4 * slot:x} {method} {pbn},{pa:08x}", file=sys.stderr)
        for bn, a in stale:
            print(f"overrides.csv settles {bn},{a:08x}, which is no longer a lost override", file=sys.stderr)
        sys.exit("error: lost overrides: write them, or settle them in progress/pc/overrides.csv")


def show(ledger, b, a):
    m = ledger.match.get((b.name, a))
    print(f"{b.name} {a:08x} {b.name_of(a)}")
    if not m:
        print("no xbox match")
        return
    x, how = m
    print(f"xbox {x:08x} {ledger.xbox.name.get(x, '')} ({how})")
    print("status:", *ledger.compare(b, a, x))
    p, pcalls, q, xcalls = ledger.expand(b, a, x)
    for field in COMPARED:
        print(f"{field}: pc-only {dict(p[field] - q[field])} xbox-only {dict(q[field] - p[field])}")
    print("calls pc:  ", [c if not isinstance(c, int) else hex(c) for c in pcalls])
    print("calls xbox:", [hex(c) for c in xcalls])


if __name__ == "__main__":
    main()
