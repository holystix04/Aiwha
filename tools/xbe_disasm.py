#!/usr/bin/env python3
"""Disassembles a function of the Xbox executable by address, with no Ghidra project needed.

usage: tools/xbe_disasm.py ADDRESS [SIZE]     hex address; the size comes from progress/functions.csv when not given
"""
import csv
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))


def sections(data):
    base, = struct.unpack_from("<I", data, 0x104)
    count, headers = struct.unpack_from("<II", data, 0x11C)
    for i in range(count):
        yield struct.unpack_from("<IIIII", data, headers - base + 56 * i)[1:]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    address = int(sys.argv[1], 16)
    if len(sys.argv) > 2:
        size = int(sys.argv[2], 0)
    else:
        with open(REPO / "progress" / "functions.csv") as rows:
            size = next((int(r["size"]) for r in csv.DictReader(rows) if int(r["address"], 16) == address), None)
        if size is None:
            sys.exit(f"{address:#x} is not the start of a known function; give a size")
    data = (CACHE / "xbox" / "Default.xbe").read_bytes()
    for start, _, raw, raw_size in sections(data):
        if start <= address < start + raw_size:
            code = data[raw + address - start:raw + address - start + size]
            break
    else:
        sys.exit(f"{address:#x} is not in the executable")
    with tempfile.NamedTemporaryFile(suffix=".bin") as out:
        out.write(code)
        out.flush()
        text = subprocess.run(["objdump", "-D", "-b", "binary", "-m", "i386", "-M", "intel", "--no-show-raw-insn",
                               f"--adjust-vma={address:#x}", out.name], check=True, capture_output=True, text=True).stdout
    print(text.split("<.data>:\n", 1)[1], end="")


if __name__ == "__main__":
    main()
