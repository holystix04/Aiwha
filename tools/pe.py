"""A small reader for 32-bit PE images, from the tools of the Star Trek: Deep Space Nine -
The Fallen decompilation (github.com/holystix04/Star-Trek-DS9-The-Fallen-Decomp).

Everything is parsed from the file on disk; nothing here writes images.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path

# Data directory indices.
DIR_EXPORT, DIR_IMPORT, DIR_RESOURCE, DIR_EXCEPTION, DIR_SECURITY, DIR_BASERELOC = range(6)
DIR_DEBUG, DIR_IAT = 6, 12

IMAGE_REL_BASED_ABSOLUTE = 0
IMAGE_REL_BASED_HIGHLOW = 3


@dataclass
class Section:
    name: str
    va: int  # RVA
    vsize: int
    raw_ptr: int
    raw_size: int
    characteristics: int


@dataclass
class Export:
    ordinal: int
    rva: int
    name: str | None  # None for exports by ordinal only
    forwarder: str | None = None


@dataclass
class Import:
    dll: str
    iat_rva: int  # RVA of this entry's IAT slot
    name: str | None  # None for imports by ordinal
    hint: int = 0
    ordinal: int | None = None


@dataclass
class RichEntry:
    prodid: int
    build: int
    count: int


@dataclass
class Image:
    path: Path
    data: bytes
    pe_offset: int
    timestamp: int
    image_base: int
    entry_rva: int
    checksum_offset: int  # file offset of OptionalHeader.CheckSum
    sections: list[Section] = field(default_factory=list)
    directories: list[tuple[int, int]] = field(default_factory=list)

    # --- addressing ---------------------------------------------------

    def section_of(self, rva: int) -> Section | None:
        for s in self.sections:
            if s.va <= rva < s.va + max(s.vsize, s.raw_size):
                return s
        return None

    def section(self, name: str) -> Section:
        for s in self.sections:
            if s.name == name:
                return s
        raise KeyError(name)

    def read(self, rva: int, size: int) -> bytes:
        """Bytes at an RVA; zero-fill past the raw data (uninitialised tail)."""
        s = self.section_of(rva)
        if s is None:
            if rva + size <= len(self.data) and rva < self.sections[0].va:
                return self.data[rva:rva + size]  # headers map 1:1
            raise ValueError(f"RVA {rva:#x} is not in any section")
        off = rva - s.va
        avail = max(0, min(size, s.raw_size - off))
        return self.data[s.raw_ptr + off:s.raw_ptr + off + avail] + b"\0" * (size - avail)

    def u32(self, rva: int) -> int:
        return struct.unpack("<I", self.read(rva, 4))[0]

    def u16(self, rva: int) -> int:
        return struct.unpack("<H", self.read(rva, 2))[0]

    def cstr(self, rva: int) -> str:
        out = bytearray()
        while (b := self.read(rva + len(out), 1)) != b"\0":
            out += b
        return out.decode("latin-1")

    # --- tables -------------------------------------------------------

    def exports(self) -> tuple[str, list[Export]]:
        """The DLL name recorded in the export directory, and its exports."""
        rva, size = self.directories[DIR_EXPORT]
        if not rva:
            return "", []
        (_, _, _, _, name_rva, base, n_funcs, n_names, funcs, names, ords) = struct.unpack(
            "<IIHHIIIIIII", self.read(rva, 40))
        by_ord: dict[int, str] = {}
        for i in range(n_names):
            by_ord[self.u16(ords + 2 * i)] = self.cstr(self.u32(names + 4 * i))
        out = []
        for i in range(n_funcs):
            f = self.u32(funcs + 4 * i)
            if not f:
                continue
            fwd = self.cstr(f) if rva <= f < rva + size else None
            out.append(Export(base + i, f, by_ord.get(i), fwd))
        return self.cstr(name_rva), out

    def imports(self) -> list[Import]:
        rva, _ = self.directories[DIR_IMPORT]
        out = []
        while rva:
            ilt, _, _, name_rva, iat = struct.unpack("<IIIII", self.read(rva, 20))
            if not (ilt or name_rva or iat):
                break
            dll = self.cstr(name_rva)
            lookup = ilt or iat
            i = 0
            while (entry := self.u32(lookup + 4 * i)):
                if entry & 0x80000000:
                    out.append(Import(dll, iat + 4 * i, None, ordinal=entry & 0xFFFF))
                else:
                    out.append(Import(dll, iat + 4 * i, self.cstr(entry + 2), hint=self.u16(entry)))
                i += 1
            rva += 20
        return out

    def base_relocs(self) -> list[int]:
        """RVAs of every HIGHLOW base relocation."""
        rva, size = self.directories[DIR_BASERELOC]
        out = []
        end = rva + size
        while rva < end:
            page, block = struct.unpack("<II", self.read(rva, 8))
            if block < 8:
                break
            for i in range((block - 8) // 2):
                e = self.u16(rva + 8 + 2 * i)
                kind, off = e >> 12, e & 0xFFF
                if kind == IMAGE_REL_BASED_HIGHLOW:
                    out.append(page + off)
                elif kind != IMAGE_REL_BASED_ABSOLUTE:
                    raise ValueError(f"unsupported base relocation type {kind} at {page + off:#x}")
            rva += block
        return out

    def jump_table(self) -> dict[int, int]:
        """The incremental linker's jump table at the start of .text (five
        int3, then one jmp per function): stub address -> target address.
        Empty for an image linked normally."""
        text = self.section(".text")
        out: dict[int, int] = {}
        if self.read(text.va, 5) != b"\xcc" * 5:
            return out
        at = text.va + 5
        while self.read(at, 1) == b"\xe9":
            out[self.image_base + at] = self.image_base + at + 5 + struct.unpack("<i", self.read(at + 1, 4))[0]
            at += 5
        return out

    def rich(self) -> list[RichEntry]:
        """The Rich header entries, in file order (empty if there is none)."""
        end = self.data.find(b"Rich", 0x80, self.pe_offset)
        if end < 0:
            return []
        key = struct.unpack_from("<I", self.data, end + 4)[0]
        start = None
        for off in range(end - 4, 0x7C, -4):
            if struct.unpack_from("<I", self.data, off)[0] ^ key == 0x536E6144:  # "DanS"
                start = off
                break
        if start is None:
            return []
        out = []
        for off in range(start + 16, end, 8):
            comp, count = struct.unpack_from("<II", self.data, off)
            comp ^= key
            out.append(RichEntry(comp >> 16, comp & 0xFFFF, count ^ key))
        return out


def load(path: Path) -> Image:
    data = Path(path).read_bytes()
    if data[:2] != b"MZ":
        raise ValueError(f"{path}: not an MZ image")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError(f"{path}: no PE signature")
    machine, n_sections, timestamp, _, _, opt_size, _ = struct.unpack_from("<HHIIIHH", data, pe + 4)
    if machine != 0x14C:
        raise ValueError(f"{path}: not an i386 image")
    opt = pe + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x10B:
        raise ValueError(f"{path}: not a PE32 image")
    entry = struct.unpack_from("<I", data, opt + 16)[0]
    image_base = struct.unpack_from("<I", data, opt + 28)[0]
    n_dirs = struct.unpack_from("<I", data, opt + 92)[0]
    dirs = [struct.unpack_from("<II", data, opt + 96 + 8 * i) for i in range(n_dirs)]
    img = Image(Path(path), data, pe, timestamp, image_base, entry, opt + 64, directories=dirs)
    sec = opt + opt_size
    for i in range(n_sections):
        name, vsize, va, raw_size, raw_ptr = struct.unpack_from("<8sIIII", data, sec + 40 * i)
        chars = struct.unpack_from("<I", data, sec + 40 * i + 36)[0]
        img.sections.append(Section(name.rstrip(b"\0").decode("latin-1"), va, vsize, raw_ptr, raw_size, chars))
    return img
