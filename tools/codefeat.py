"""What a function does, with the compiler's and platform's noise taken out, so the
Xbox executable's functions can be compared with the PC DLLs'.

A function is read from its entry by following its control flow, so exception
handlers (the PC build's guard/unguard catch blocks) are left out. What is kept:

- calls: direct callees, in order, as addresses (or import names on PC);
- vcalls: the vtable offsets of virtual calls;
- fields: displacements from a register that is not the stack or frame pointer;
- imms: immediate values that are not addresses or stack adjustments;
- strings and floats: the text and values of constants the code loads;
- loaded: float constants loaded by SSE instructions or fld1, kept apart from floats so
  they inform the judging of a pair but not the passes that find pairs;
- globals: other data addresses the code reads or writes.

Register allocation, instruction order, stack layout and the PC's structured
exception frames do not show up in any of these.
"""

import collections
import struct

from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from capstone import x86

_md = Cs(CS_ARCH_X86, CS_MODE_32)
_md.detail = True

STACK = {x86.X86_REG_ESP, x86.X86_REG_EBP}
BRANCH = {"jmp", "je", "jne", "jg", "jge", "jl", "jle", "ja", "jae", "jb", "jbe", "js", "jns", "jp", "jnp",
          "jo", "jno", "jecxz", "loop", "loope", "loopne"}


class Image:
    """A loaded binary: bytes by virtual address, plus what is known about its addresses."""

    def __init__(self, ranges, lo, hi, imports=None):
        self.ranges = ranges          # [(va, bytes)] of each section
        self.lo, self.hi = lo, hi     # the image's address range
        self.imports = imports or {}  # PC: IAT slot address -> imported name

    def read(self, va, n):
        for start, data in self.ranges:
            if start <= va < start + len(data):
                return data[va - start:va - start + n]
        return b""

    def u32(self, va):
        b = self.read(va, 4)
        return struct.unpack("<I", b)[0] if len(b) == 4 else None

    def string(self, va):
        """The ascii string at va, if one starts there."""
        b = self.read(va, 256)
        end = b.find(b"\0")
        if end < 2:
            return None
        s = b[:end]
        if all(32 <= c < 127 or c in (9, 10, 13) for c in s):
            return s.decode("ascii")
        return None


def pc_image(img):
    """codefeat.Image of a tools/pe.py image."""
    ranges = [(img.image_base + s.va, img.read(s.va, max(s.vsize, s.raw_size))) for s in img.sections]
    hi = img.image_base + max(s.va + max(s.vsize, s.raw_size) for s in img.sections)
    imports = {img.image_base + i.iat_rva: (i.name or f"#{i.ordinal}", i.dll.lower()) for i in img.imports()}
    return Image(ranges, img.image_base, hi, imports)


def xbe_image(data):
    base, = struct.unpack_from("<I", data, 0x104)
    count, headers = struct.unpack_from("<II", data, 0x11C)
    ranges = []
    for i in range(count):
        va, vsize, raw, raw_size = struct.unpack_from("<IIII", data, headers - base + 56 * i + 4)
        ranges.append((va, data[raw:raw + raw_size] + b"\0" * max(0, vsize - raw_size)))
    return Image(ranges, base, max(va + len(d) for va, d in ranges))


class Features:
    __slots__ = ("calls", "vcalls", "fields", "imms", "strings", "floats", "loaded", "globals", "imports", "insns",
                 "blocks", "size", "tail", "rets", "regcalls")

    def __init__(self):
        self.calls = []                          # callee addresses or ("imp", name) in order of address
        self.vcalls = collections.Counter()
        self.fields = collections.Counter()
        self.imms = collections.Counter()
        self.strings = collections.Counter()
        self.floats = collections.Counter()
        self.loaded = collections.Counter()
        self.globals = collections.Counter()
        self.imports = collections.Counter()     # imported data the code reads (PC)
        self.insns = 0
        self.blocks = 0
        self.size = 0
        self.tail = []                           # tail-call targets
        self.rets = set()                        # bytes of arguments popped by ret n
        self.regcalls = []                       # imported functions called through a register (PC)


def _operand_addr(img, op):
    """The absolute address of a memory operand with no registers, or None."""
    m = op.mem
    if m.base == 0 and m.index == 0 and m.segment == 0:
        return m.disp & 0xFFFFFFFF
    return None


def features(img, entry, bounds, starts, limit=0x20000):
    """Features of the function at entry. bounds(va) says whether va is in its body;
    starts is the set of every function's entry, for telling a jump from a tail call."""
    f = Features()
    insns = {}
    todo = [entry]
    while todo:
        va = todo.pop()
        if va in insns:
            continue
        f.blocks += 1
        while bounds(va) and va not in insns and len(insns) < limit:
            i = next(_md.disasm(img.read(va, 16), va, 1), None)
            if i is None:
                break
            insns[va] = i
            m = i.mnemonic
            if m in ("ret", "retf", "int3", "hlt", "ud2"):
                break
            op = i.operands[0] if i.operands else None
            if m in BRANCH and op is not None:
                if op.type == x86.X86_OP_IMM:
                    t = op.imm & 0xFFFFFFFF
                    if not (m == "jmp" and (t in starts and t != entry or not bounds(t))):
                        todo.append(t)
                elif m == "jmp" and op.type == x86.X86_OP_MEM and op.mem.index and op.mem.scale == 4 \
                        and op.mem.base == 0:
                    # a switch's jump table
                    table = op.mem.disp & 0xFFFFFFFF
                    for k in range(1024):
                        t = img.u32(table + 4 * k)
                        if t is None or not bounds(t):
                            break
                        todo.append(t)
                if m == "jmp":
                    break
            va += i.size
    ordered = [insns[a] for a in sorted(insns)]
    f.insns = len(ordered)
    f.size = sum(i.size for i in ordered)
    _collect(img, f, ordered, entry, bounds, starts)
    return f


def _collect(img, f, ordered, entry, bounds, starts):
    seh = any("fs:" in i.op_str for i in ordered[:12])
    imp_regs = {}  # register -> imported data name it holds (PC: mov reg, [__imp_X])
    offsets = {}   # register -> field offset it points at (lea reg, [obj + offset])
    consts = {}    # register -> constant it holds
    for n, i in enumerate(ordered):
        m = i.mnemonic
        ops = i.operands
        if "fs:" in i.op_str:
            continue
        # the PC exception frame: push -1 / push handler, and the try-level stores to [ebp-4]
        if seh and m == "push" and ops and ops[0].type == x86.X86_OP_IMM and n + 1 < len(ordered) and \
                "fs:" in " ".join(x.op_str for x in ordered[n + 1:n + 3]) + ordered[n + 1].op_str:
            continue
        if seh and m == "push" and n > 0 and ordered[n - 1].mnemonic == "push" and \
                ordered[n - 1].op_str in ("0xffffffff", "-1"):
            continue
        if seh and m == "mov" and ops[0].type == x86.X86_OP_MEM and ops[0].mem.base == x86.X86_REG_EBP and \
                ops[0].mem.disp == -4:
            continue
        if m == "call":
            # a call leaves nothing known in the registers it may change
            for r in (x86.X86_REG_EAX, x86.X86_REG_ECX, x86.X86_REG_EDX):
                offsets.pop(r, None)
                consts.pop(r, None)
            op = ops[0]
            if op.type == x86.X86_OP_IMM:
                f.calls.append(op.imm & 0xFFFFFFFF)
            elif op.type == x86.X86_OP_MEM:
                a = _operand_addr(img, op)
                if a is not None and a in img.imports:
                    f.calls.append(("imp",) + img.imports[a])
                elif a is not None:
                    f.globals[a] += 1
                elif op.mem.base and op.mem.base not in STACK and not op.mem.index:
                    if op.mem.base in imp_regs:
                        f.imports[(imp_regs[op.mem.base], op.mem.disp)] += 1
                    else:
                        f.vcalls[op.mem.disp] += 1
            elif op.type == x86.X86_OP_REG and _full(op.reg) in imp_regs:
                # mov reg, [__imp_X] / call reg: kept apart from calls, which the builds
                # compare, since the Xbox has no imports
                f.regcalls.append(imp_regs[_full(op.reg)])
            for r in (x86.X86_REG_EAX, x86.X86_REG_ECX, x86.X86_REG_EDX):
                imp_regs.pop(r, None)
            continue
        if m == "jmp" and ops and ops[0].type == x86.X86_OP_IMM:
            t = ops[0].imm & 0xFFFFFFFF
            if t in starts and t != entry or not bounds(t):
                f.calls.append(t)
                f.tail.append(t)
            continue
        if m == "jmp" and ops and ops[0].type == x86.X86_OP_MEM:
            op = ops[0]
            a = _operand_addr(img, op)
            if a is not None and a in img.imports:
                f.calls.append(("imp",) + img.imports[a])
            elif a is None and op.mem.base and op.mem.base not in STACK and not op.mem.index:
                # a virtual call made as a tail call: jmp [vtable + slot]
                if op.mem.base in imp_regs:
                    f.imports[(imp_regs[op.mem.base], op.mem.disp)] += 1
                else:
                    f.vcalls[op.mem.disp] += 1
            continue
        if m in BRANCH:
            continue
        if m == "fld1":
            # one build loads 1.0 with fld1 where the other pushes it as an immediate
            f.loaded[1.0] += 1
            continue
        if m in ("add", "sub") and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and \
                _full(ops[0].reg) not in STACK and offsets.get(_full(ops[0].reg)) != "stack":
            # pointer arithmetic: [r + 8] after add r, 0x138 is the field at 0x140
            dst = _full(ops[0].reg)
            k = None
            if ops[1].type == x86.X86_OP_IMM and not img.lo <= ops[1].imm & 0xFFFFFFFF < img.hi:
                k = ops[1].imm
            elif ops[1].type == x86.X86_OP_REG and isinstance(consts.get(_full(ops[1].reg)), int):
                k = consts[_full(ops[1].reg)]
            if k is not None and abs(k) < 0x10000:
                base = offsets.get(dst, 0)
                if isinstance(base, int):
                    offsets[dst] = base + (k if m == "add" else -k)
                    continue
        if m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_IMM:
            consts[_full(ops[0].reg)] = ops[1].imm
        elif ops and ops[0].type == x86.X86_OP_REG and m not in ("push", "cmp", "test"):
            consts.pop(_full(ops[0].reg), None)
        written = _full(ops[0].reg) if ops and ops[0].type == x86.X86_OP_REG and \
            m not in ("push", "cmp", "test") else None
        held = None
        offset = None  # what the written register points at, relative to an object pointer
        narrow = None
        for k, op in enumerate(ops):
            if op.type == x86.X86_OP_MEM:
                a = _operand_addr(img, op)
                if a is not None:
                    if a in img.imports:
                        held = img.imports[a][0]
                        continue
                    _data_ref(img, f, a, m, op.size, k == 0 and len(ops) == 2, starts)
                    continue
                base = _full(op.mem.base)
                if base in STACK or base == 0 and op.mem.index in STACK or offsets.get(base) == "stack":
                    if m == "lea" and not op.mem.index:
                        offset = "stack"
                    continue
                if base == 0 and img.lo <= op.mem.disp & 0xFFFFFFFF < img.hi:
                    # an indexed global array
                    f.globals[op.mem.disp & 0xFFFFFFFF] += 1
                    continue
                if base in imp_regs and not op.mem.index:
                    f.imports[(imp_regs[base], op.mem.disp)] += 1
                    continue
                disp = op.mem.disp + offsets.get(base, 0)
                if m == "lea":
                    if op.mem.index and not base:
                        # lea r, [x*8] is a shift
                        f.imms[op.mem.scale.bit_length() - 1] += 1
                    elif not op.mem.index:
                        offset = disp
                    elif disp:
                        f.fields[disp] += 1
                    continue
                if m in ("test", "cmp", "and", "or") and op.size in (1, 2) and len(ops) == 2 and \
                        ops[1].type == x86.X86_OP_IMM:
                    # a byte test of a dword flag field: compare it as the dword test
                    narrow = disp & 3
                    disp -= narrow
                f.fields[disp] += 1
            elif op.type == x86.X86_OP_IMM:
                v = op.imm & 0xFFFFFFFF
                if img.lo <= v < img.hi:
                    _data_ref(img, f, v, m, 0, starts=starts)
                    continue
                if m in ("add", "sub", "and") and ops[0].type == x86.X86_OP_REG and ops[0].reg in STACK:
                    continue
                if m == "ret":
                    f.rets.add(v)
                    continue
                if narrow is not None:
                    v = (v & (0xFF if ops[0].size == 1 else 0xFFFF)) << (8 * narrow)
                # a bitwise operand is a mask, such as TArray's 0xC0000000, which reads as -2.0
                fv = None if m in ("and", "or", "xor", "test") else _as_float(v)
                if fv is not None:
                    # a float passed or stored as an immediate, where the other build may load it
                    f.floats[fv] += 1
                    continue
                f.imms[v] += 1
        if m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_REG:
            src = _full(ops[1].reg)
            if src in STACK:
                offset = "stack"
            elif src in offsets:
                offset = offsets[src]
        if m.startswith(("movs", "stos", "lods", "cmps", "scas")):
            # string instructions step esi and edi; with a rep prefix, by an unknown count
            step = ops[0].size if ops else 4
            for r in (x86.X86_REG_ESI, x86.X86_REG_EDI):
                if r in offsets and offsets[r] != "stack":
                    if i.prefix[0] in (0xF2, 0xF3):
                        del offsets[r]
                    else:
                        offsets[r] += step
        if written is not None:
            imp_regs.pop(written, None)
            offsets.pop(written, None)
            if held is not None and m == "mov":
                imp_regs[written] = held
            if offset is not None:
                offsets[written] = offset


_FULL = {}
for _name in ("eax", "ebx", "ecx", "edx", "esi", "edi"):
    _r = getattr(x86, "X86_REG_" + _name.upper())
    _FULL[_r] = _r
for _small, _big in (("ax", "eax"), ("al", "eax"), ("ah", "eax"), ("bx", "ebx"), ("bl", "ebx"), ("bh", "ebx"),
                     ("cx", "ecx"), ("cl", "ecx"), ("ch", "ecx"), ("dx", "edx"), ("dl", "edx"), ("dh", "edx"),
                     ("si", "esi"), ("di", "edi")):
    _FULL[getattr(x86, "X86_REG_" + _small.upper())] = getattr(x86, "X86_REG_" + _big.upper())


def _full(reg):
    return _FULL.get(reg, reg)


def _as_float(v):
    """v's value as a float, if its bits look like a float constant rather than an integer."""
    if v & 0x7FFFFFFF == 0 or not 100 <= (v >> 23) & 0xFF <= 160:
        return None
    x = struct.unpack("<f", struct.pack("<I", v))[0]
    r = float(f"{x:.6g}")
    return r if struct.pack("<f", r) == struct.pack("<I", v) else None


# SSE instructions that read a float from memory; the builds load the same constant with
# x87 or SSE in different places
SSE_FLOAT = {"movss", "movsd", "addss", "subss", "mulss", "divss", "minss", "maxss", "sqrtss", "comiss", "ucomiss",
             "cvtss2sd", "addsd", "subsd", "mulsd", "divsd", "comisd", "ucomisd", "cvtsd2ss"}


def _data_ref(img, f, a, mnemonic, size, dest=False, starts=()):
    sse = mnemonic in SSE_FLOAT and not dest
    fpu = mnemonic.startswith("f") and mnemonic not in ("fstp", "fst", "fistp", "fist", "fnstcw", "fldcw", "fnstsw")
    # a float load reads a float, even one whose bytes spell a short string: 0.95f is "33s?"
    s = None if fpu or sse else img.string(a)
    if s is not None and len(s) <= 3 and img.u32(a) in starts and img.u32(a + 4) in starts:
        # a table of function pointers: an Xbox address such as 0x00244142 reads as "BA$"
        s = None
    if s is not None:
        f.strings[s] += 1
        return
    if fpu or sse:
        b = img.read(a, 8)
        if size in (4, 8) and len(b) == 8:
            v = struct.unpack("<d" if size == 8 else "<f", b[:size])[0]
            # a float constant, rounded so 4- and 8-byte versions of one value agree
            (f.loaded if sse else f.floats)[float(f"{v:.6g}")] += 1
            return
    f.globals[a] += 1


def same_code(img, a, b, n, code):
    """Whether the n bytes at a and at b are the same code: the same instructions, with
    branches that reach the same place. code(va) says whether va is in executable code;
    pushed code addresses (the PC's exception handlers, one per function) may differ."""
    xs = list(_md.disasm(img.read(a, n), a))
    ys = list(_md.disasm(img.read(b, n), b))
    if len(xs) != len(ys) or sum(i.size for i in xs) != n:
        return False
    for x, y in zip(xs, ys):
        if x.mnemonic != y.mnemonic or x.size != y.size:
            return False
        if (x.mnemonic == "call" or x.mnemonic in BRANCH) and x.operands and x.operands[0].type == x86.X86_OP_IMM:
            tx, ty = x.operands[0].imm & 0xFFFFFFFF, y.operands[0].imm & 0xFFFFFFFF
            if tx - a == ty - b if a <= tx < a + n else tx == ty:
                continue
            return False
        if x.bytes == y.bytes:
            continue
        if x.mnemonic == "push" and x.operands[0].type == x86.X86_OP_IMM and \
                code(x.operands[0].imm & 0xFFFFFFFF) and code(y.operands[0].imm & 0xFFFFFFFF):
            continue
        return False
    return True
