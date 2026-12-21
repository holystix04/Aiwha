#!/usr/bin/env python3
"""Checks progress/functions.csv's starts and sizes against the Xbox executable's code.

usage: tools/functions_check.py [--list KIND] [--strict]

Each entry is decoded from its start for its size. Flagged:
  gap        bytes between one entry's end and the next entry's start that are not padding (int3, nop, zero):
             an entry ends too soon, or the next one starts too late
  straddle   an instruction runs over the entry's end: the size, or the next entry's start, is wrong
  overlap    the entry runs past the next entry's start
  inside     a direct call or jump from another entry lands inside this one on an instruction boundary but
             not at its start: one function cut in two by the table, or two the table merged
  midway     such a call or jump lands between this entry's instructions: the entry starts in the middle
             of another function's instruction, so its decode is off

A switch's jump table sits in the code after its function; the decode skips a table it has seen
(`jmp [reg*4 + table]`), and jumps to the table's targets are not counted. Pointers in the data are not
read: too many dwords there happen to look like code addresses. Each entry is listed once per kind,
with its first case.

Prints counts of entries by kind, then the entries of the kind given to --list (every kind with --list all).
--strict exits 1 while anything is flagged.
"""
import argparse
import bisect
import collections
import csv
import os
import struct
import sys
from pathlib import Path

from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from capstone.x86 import X86_OP_IMM, X86_OP_MEM

REPO = Path(__file__).resolve().parent.parent
CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
PADDING = {0xCC, 0x90, 0x00}
KINDS = ("gap", "straddle", "overlap", "inside", "midway")


class Xbe:
    def __init__(self, data):
        self.data = data
        base, = struct.unpack_from("<I", data, 0x104)
        count, headers = struct.unpack_from("<II", data, 0x11C)
        self.sections = []
        for i in range(count):
            _, vaddr, vsize, raw, raw_size = struct.unpack_from("<IIIII", data, headers - base + 56 * i)
            self.sections.append((vaddr, vsize, raw, raw_size))

    def read(self, address, size):
        for vaddr, _, raw, raw_size in self.sections:
            if vaddr <= address and address + size <= vaddr + raw_size:
                return self.data[raw + address - vaddr:raw + address - vaddr + size]
        return None


def load_table():
    with open(REPO / "progress" / "functions.csv") as rows:
        table = [(int(r["address"], 16), int(r["size"]), r["name"]) for r in csv.DictReader(rows)]
    return sorted(table)


def decode(cs, xbe, start, size):
    """the entry's instructions as (address, length, insn), its jump tables' ranges and its outgoing targets"""
    code = xbe.read(start, size)
    insns, tables, targets = [], [], []
    if code is None:
        return insns, tables, targets
    offset = 0
    table_starts = set()
    while offset < size:
        address = start + offset
        if address in table_starts:
            # a jump table: dwords pointing back into the code, as long as they do
            end = offset
            while end + 4 <= size and start <= struct.unpack_from("<I", code, end)[0] < start + size:
                end += 4
            tables.append((address, start + end))
            offset = max(end, offset + 4)
            continue
        insn = next(cs.disasm(code[offset:offset + 16], address, 1), None)
        if insn is None:
            insns.append((address, 1, None))
            offset += 1
            continue
        insns.append((address, insn.size, insn))
        if insn.group(1) or insn.group(2):  # jump or call
            op = insn.operands[0] if insn.operands else None
            if op is not None and op.type == X86_OP_IMM:
                targets.append(op.imm)
            elif op is not None and op.type == X86_OP_MEM and op.mem.base == 0 and op.mem.index != 0 and op.mem.scale == 4:
                table_starts.add(op.mem.disp)
        offset += insn.size
    return insns, tables, targets


def check():
    xbe = Xbe((CACHE / "xbox" / "Default.xbe").read_bytes())
    cs = Cs(CS_ARCH_X86, CS_MODE_32)
    cs.detail = True
    table = load_table()
    starts = [a for a, _, _ in table]
    flags = collections.defaultdict(dict)  # kind -> entry start -> (name, first case)
    boundaries = {}  # entry start -> set of instruction addresses
    table_cells = set()  # addresses inside jump tables
    references = collections.defaultdict(set)  # target -> referring entries

    for i, (start, size, name) in enumerate(table):
        insns, tables, targets = decode(cs, xbe, start, size)
        boundaries[start] = {a for a, _, _ in insns}
        for lo, hi in tables:
            table_cells.update(range(lo, hi, 4))
        for target in targets:
            references[target].add(start)
        if insns:
            last, length, _ = insns[-1]
            if last + length > start + size and not any(lo <= last < hi for lo, hi in tables):
                flags["straddle"][start] = (name, f"{last:#x} runs {last + length - start - size} byte(s) past the end")
        if i + 1 < len(table):
            following = table[i + 1][0]
            if start + size > following:
                flags["overlap"][start] = (name, f"runs {start + size - following} byte(s) into {following:#x}")
            else:
                gap = xbe.read(start + size, following - start - size) or b""
                if any(b not in PADDING for b in gap):
                    flags["gap"][start] = (name, f"{len(gap)} byte(s) of code before {following:#x}")

    for target, sources in sorted(references.items()):
        i = bisect.bisect_right(starts, target) - 1
        if i < 0 or target == starts[i]:
            continue
        start, size, name = table[i]
        if target >= start + size or target in table_cells:
            continue
        others = sorted(sources - {start})
        if not others:
            continue  # a jump within the entry itself
        kind = "inside" if target in boundaries[start] else "midway"
        flags[kind].setdefault(start, (name, f"{target:#x} reached from {', '.join(f'{s:#x}' for s in others[:3])}"))
    return flags


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--list", metavar="KIND")
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()
    flags = check()
    entries = set().union(*(flags[kind] for kind in KINDS))
    for kind in KINDS:
        print(f"{kind:10} {len(flags[kind])}")
    print(f"{'entries':10} {len(entries)} of {len(load_table())}")
    if args.list:
        for kind in KINDS:
            if args.list in (kind, "all"):
                for start, (name, why) in sorted(flags[kind].items()):
                    print(f"{kind:10} {start:08x}  {name:40} {why}")
    if args.strict and any(flags.values()):
        sys.exit(1)


if __name__ == "__main__":
    main()
