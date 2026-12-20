#!/usr/bin/env python3
"""Unpack the PC release's SWRepublicCommando.exe, so Ghidra and tools/pc_ledger.py can read it.

    ~/.cache/aiwha/venv/bin/python tools/unpack_pc_exe.py

Reads the copy tools/setup_env.py made and writes ~/.cache/aiwha/pc/unpacked/SWRepublicCommando.exe.
It needs neither Wine nor Steam. The result is the game's code: never commit it.

The exe is packed with PECompact 2 (its section header is stamped PEC2), which compresses each
section and leaves a small loader that unpacks them in memory. This runs that loader in the
unicorn emulator, answering the few Win32 calls it makes. The loader:

  1. decompresses itself, then the original sections into their original places;
  2. undoes its filter on the addresses of calls;
  3. looks up every import and writes its address into the import tables;
  4. asks Steam whether the player owns the game (steam.dll, SteamIsAppSubscribed);
  5. jumps to the original entry point.

Everything is unpacked before step 4, which adds nothing to the image, so the emulator stops
there. No code of the game itself is run.

The loader's parameter block holds the original entry point, import directory and sections, so
those are put back exactly. The import tables get their names back in place of the addresses of
step 3. Section names are not recorded, so the usual names stand in for them. The loader's own
code is left out.
"""

import hashlib
import os
import struct
import sys
from pathlib import Path

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32, Uc, UcError
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EIP, UC_X86_REG_ESP

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pe  # noqa: E402

CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
NAME = "SWRepublicCommando.exe"
PACKED = CACHE / "steam" / "GameData" / "System" / NAME
UNPACKED = CACHE / "pc" / "unpacked" / NAME
# every machine must read the same bytes; the addresses in the ledger depend on it
SHA256 = "0ff2cf197f896bd42967d35aad92838520555ee1b3bd0bd9cd07a2498642b8ac"

PAGE = 0x1000
STACK, STACK_SIZE = 0x00100000, 0x40000
HEAP = 0x20000000
CALLS = 0x70000000   # each Win32 function the loader looks up gets an address from here on
MODULES = 0x71000000  # and each DLL a handle from here on

# arguments of the calls the loader makes before it is done unpacking
ARGUMENTS = {"LoadLibraryA": 1, "GetModuleHandleA": 1, "GetProcAddress": 2, "VirtualAlloc": 4, "VirtualFree": 3,
             "VirtualProtect": 4}

# the loader's parameter block: where things are in it
BLOCK_BASE, BLOCK_ENTRY, BLOCK_IMPORTS, BLOCK_COUNT, BLOCK_PIECES = 0x08, 0x0C, 0x34, 0x3C, 0x50
PIECE_SIZE = 0x1C  # target rva, source rva, size, unpacked size, flags and filter, 0, 0
DECOMPRESS, MOVE = 0x10, 0x02  # flags: the compressed whole, which starts at .text; a section moved out of it

CODE, DATA = 0x60000020, 0xC0000040
CONSTANT = 0x40000040
# what is at each original section's address, found by reading the unpacked image
SECTIONS = {
    0x01000: (".text", CODE),
    0x43000: (".rdata", CONSTANT),
    0x51000: (".data", DATA),
    0x55000: (".data1", DATA),     # SSE and 3DNow! constants of the linked-in D3DX
    0x56000: (".rsrc1", CONSTANT),  # two dialogs, which .rsrc points to
}


def align(n, to=PAGE):
    return (n + to - 1) & ~(to - 1)


class Loader:
    """The packed exe's loader, emulated until it has unpacked everything."""

    def __init__(self, image):
        self.image = image
        self.base = image.image_base
        self.uc = uc = Uc(UC_ARCH_X86, UC_MODE_32)
        self.size = max(align(s.va + s.vsize) for s in image.sections)
        uc.mem_map(self.base, self.size)
        uc.mem_write(self.base, image.data[:min(s.raw_ptr for s in image.sections)])
        for s in image.sections:
            uc.mem_write(self.base + s.va, image.data[s.raw_ptr:s.raw_ptr + s.raw_size])
        uc.mem_map(STACK, STACK_SIZE)
        uc.reg_write(UC_X86_REG_ESP, STACK + STACK_SIZE - PAGE)
        uc.mem_map(CALLS, 0x10000)
        uc.hook_add(UC_HOOK_CODE, self._on_call, begin=CALLS, end=CALLS + 0xFFFF)
        self.heap = HEAP
        self.modules = {}   # handle -> dll
        self.calls = {}     # address -> (dll, function)
        self.thunks = {}    # address -> the import table entry it was looked up for
        self.called = None
        for i in image.imports():
            self.write(self.base + i.iat_rva, self._address((i.dll.lower(), i.name)))

    def _on_call(self, uc, address, size, _):
        self.called = address
        uc.emu_stop()

    def _address(self, function):
        address = CALLS + 16 * len(self.calls)
        self.calls[address] = function
        return address

    def read(self, address):
        return struct.unpack("<I", self.uc.mem_read(address, 4))[0]

    def write(self, address, value):
        self.uc.mem_write(address, struct.pack("<I", value))

    def string(self, address):
        out = bytearray()
        while c := self.uc.mem_read(address + len(out), 1)[0]:
            out.append(c)
        return out.decode("latin-1")

    def run(self):
        """Runs the loader up to its Steam check."""
        at = self.base + self.image.entry_rva
        while True:
            self.called = None
            try:
                self.uc.emu_start(at, 0, count=200_000_000)
            except UcError as e:
                sys.exit(f"error: the loader failed at {self.uc.reg_read(UC_X86_REG_EIP):#x}: {e}")
            if self.called is None:
                sys.exit(f"error: the loader did not finish ({self.uc.reg_read(UC_X86_REG_EIP):#x})")
            stack = self.uc.reg_read(UC_X86_REG_ESP)
            name = self.calls[self.called][1]
            if name not in ARGUMENTS:
                sys.exit(f"error: the loader called {name}, which is not handled")
            count = ARGUMENTS[name]
            at, *arguments = struct.unpack(f"<{count + 1}I", self.uc.mem_read(stack, 4 * count + 4))
            if name == "LoadLibraryA" and self.string(arguments[0]).lower() == "steam.dll":
                return
            self.uc.reg_write(UC_X86_REG_EAX, self._answer(name, arguments))
            self.uc.reg_write(UC_X86_REG_ESP, stack + 4 + 4 * count)

    def _answer(self, name, arguments):
        if name in ("LoadLibraryA", "GetModuleHandleA"):
            if not arguments[0]:
                return self.base
            dll = self.string(arguments[0]).lower().removesuffix(".dll")
            for handle, known in self.modules.items():
                if known == dll:
                    return handle
            handle = MODULES + 0x10000 * len(self.modules)
            self.modules[handle] = dll
            return handle
        if name == "GetProcAddress":
            module, function = arguments
            ordinal = function < 0x10000
            address = self._address((self.modules[module], function if ordinal else self.string(function)))
            # an import by name is looked up through its hint and name record
            self.thunks[address] = 0x80000000 | function if ordinal else function - 2 - self.base
            return address
        if name == "VirtualAlloc":
            size = align(arguments[1])
            address, self.heap = self.heap, self.heap + size + PAGE
            self.uc.mem_map(address, size)
            return address
        return 1  # VirtualFree and VirtualProtect: nothing to do

    def block(self):
        """The address of the loader's parameter block."""
        # the loader's code after the calls above keeps its load offset in ebp, and the word before
        # its entry holds the distance back to the block
        entry = self.uc.reg_read(UC_X86_REG_EBP) + 0x10003C3A
        entry &= 0xFFFFFFFF
        at = entry - 4 - self.read(entry - 4)
        if self.read(at + BLOCK_BASE) != self.base:
            sys.exit("error: the loader's parameter block was not found")
        return at


def unpack(image):
    if image.data[image.pe_offset + 24 + 0xE0 + 24:][:4] != b"PEC2":
        sys.exit("error: not packed with PECompact 2")
    loader = Loader(image)
    loader.run()
    block = loader.block()
    memory = bytearray(loader.uc.mem_read(loader.base, loader.size))

    def u32(rva):
        return struct.unpack_from("<I", memory, rva)[0]

    # put the import tables' names back in place of the addresses
    imports = at = loader.read(block + BLOCK_IMPORTS)
    first, last = loader.size, 0
    while u32(at + 12):
        for table in (u32(at), u32(at + 16)):
            while value := u32(table):
                struct.pack_into("<I", memory, table, loader.thunks[value])
                table += 4
        first, last = min(first, u32(at + 16)), max(last, table + 4)
        at += 20
    directories = list(image.directories)
    directories[pe.DIR_IMPORT] = (imports, at + 20 - imports)
    directories[pe.DIR_IAT] = (first, last - first)

    # the original sections, from the loader's list of what it unpacked
    starts = []
    for k in range(loader.read(block + BLOCK_COUNT)):
        piece = block + BLOCK_PIECES + PIECE_SIZE * k
        if loader.read(piece + 16) & (DECOMPRESS | MOVE):
            starts.append(loader.read(piece))
    resources, size = directories[pe.DIR_RESOURCE]
    starts = sorted(starts)
    if starts != list(SECTIONS):
        sys.exit("error: these are not the sections the PC release has")
    ends = starts[1:] + [image.section(".rsrc").va]
    layout = [(*SECTIONS[a][:1], a, b - a, b - a, SECTIONS[a][1]) for a, b in zip(starts, ends)]
    # the packer's .rsrc starts with the resource directory and the icons; its loader follows
    layout.append((".rsrc", resources, size, align(size, 0x200), CONSTANT))
    memory[resources + size:] = bytes(len(memory) - resources - size)

    header = bytearray(image.data[:0x400])
    opt = image.pe_offset + 24
    struct.pack_into("<H", header, image.pe_offset + 6, len(layout))
    struct.pack_into("<I", header, opt + 16, loader.read(block + BLOCK_ENTRY))
    struct.pack_into("<I", header, opt + 56, align(resources + size))  # SizeOfImage
    struct.pack_into("<I", header, image.checksum_offset, 0)
    for k, directory in enumerate(directories):
        struct.pack_into("<II", header, opt + 96 + 8 * k, *directory)
    table = opt + 0xE0
    header[table:] = bytes(len(header) - table)
    body = bytearray()
    for k, (name, rva, vsize, raw, flags) in enumerate(layout):
        struct.pack_into("<8sIIIIIIHHI", header, table + 40 * k, name.encode(), vsize, rva, raw,
                         len(header) + len(body), 0, 0, 0, 0, flags)
        body += memory[rva:rva + raw]
    return bytes(header + body)


def main():
    if not PACKED.exists():
        sys.exit(f"error: {PACKED} is missing; run tools/setup_env.py")
    data = unpack(pe.load(PACKED))
    digest = hashlib.sha256(data).hexdigest()
    if digest != SHA256:
        sys.exit(f"error: the unpacked image is not the one the ledger was made from (sha256 {digest})")
    UNPACKED.parent.mkdir(parents=True, exist_ok=True)
    partial = UNPACKED.with_name(UNPACKED.name + ".partial")
    partial.write_bytes(data)
    partial.chmod(0o444)
    partial.replace(UNPACKED)
    print(f"{UNPACKED}: {len(data):,} bytes")


if __name__ == "__main__":
    main()
