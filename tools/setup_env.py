#!/usr/bin/env python3
"""Set up a machine to work on the port, or check one that is set up.

    tools/setup_env.py --steam DIR --xbox-iso FILE   copy the game data in, then check
    tools/setup_env.py                               check only
    tools/setup_env.py --write-manifest              rewrite config/data.sha256 from the cache

Everything lands in ~/.cache/aiwha (AIWHA_CACHE for another place):

    steam/   the Steam release's files, read-only
    xbox/    the Xbox disc's files, read-only
    iso/     the Xbox disc image itself (a link when it is already on this machine's disks)
    venv/    the python packages the tools need

DIR and FILE are only ever read. Saves are not copied, and files that differ from config/data.sha256 are an error,
so every machine works from the same bytes. None of this is ever committed.
"""

import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import venv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
MANIFEST = REPO / "config" / "data.sha256"
REQUIREMENTS = REPO / "config" / "requirements.txt"
ISO_NAME = "republic-commando-usa.iso"

SECTOR = 2048
# where the game partition starts: a bare xiso, then the offsets full disc images use
PARTITIONS = (0, 0x18300000, 0x0FD90000, 0x02080000)
MAGIC = b"MICROSOFT*XBOX*MEDIA"

TOOLS = ("git", "gcc", "g++", "clang", "clang-cl", "cmake", "ninja", "wine", "ffmpeg")


def ghidra_dir():
    for place in (os.environ.get("GHIDRA_INSTALL_DIR"), "/opt/ghidra", Path.home() / ".local/opt/ghidra"):
        if place and (Path(place) / "support" / "analyzeHeadless").exists():
            return Path(place)
    return None


def java_home():
    """JAVA_HOME for Ghidra, or None when java is on the path or missing."""
    for place in (os.environ.get("JAVA_HOME"), Path.home() / ".local/opt/java"):
        if place and (Path(place) / "bin" / "java").exists():
            return Path(place)
    return None


class XboxDisc:
    """The files of an xdvdfs disc image."""

    def __init__(self, path):
        self.file = open(path, "rb")
        for self.base in PARTITIONS:
            self.file.seek(self.base + 32 * SECTOR)
            header = self.file.read(28)
            if header[:20] == MAGIC:
                break
        else:
            sys.exit(f"{path}: no Xbox file system found")
        sector, size = struct.unpack_from("<II", header, 20)
        self.files = sorted(self._walk(sector, size, ""))

    def _walk(self, sector, size, prefix):
        self.file.seek(self.base + sector * SECTOR)
        table = self.file.read(size)
        pending, seen = [0], set()
        while pending:
            at = pending.pop()
            if at in seen or at + 14 > len(table):
                continue
            seen.add(at)
            left, right, start, length, flags, name_length = struct.unpack_from("<HHIIBB", table, at)
            if left == 0xFFFF:
                continue
            name = table[at + 14:at + 14 + name_length].decode("latin1")
            if not name or name in (".", "..") or "/" in name or "\\" in name:
                sys.exit(f"bad file name on the disc: {name!r}")
            pending += [side * 4 for side in (left, right) if side]
            if flags & 0x10:
                if length:
                    yield from self._walk(start, length, f"{prefix}{name}/")
            else:
                yield f"{prefix}{name}", start, length

    def extract(self, start, length, target):
        self.file.seek(self.base + start * SECTOR)
        with open(target, "wb") as out:
            while length:
                block = self.file.read(min(length, 1 << 22))
                if not block:
                    sys.exit("the disc image is cut short")
                out.write(block)
                length -= len(block)


def put(target, write):
    """Writes target through a temporary file and leaves it read-only. Files already there are kept."""
    if target.exists():
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_name(target.name + ".partial")
    write(partial)
    partial.chmod(0o444)
    partial.replace(target)


def copy_steam(source):
    if not (source / "GameData" / "System" / "engine.dll").exists():
        sys.exit(f"{source}: not the Steam release (no GameData/System/engine.dll)")
    for path in sorted(source.rglob("*")):
        relative = path.relative_to(source)
        # saves are the player's own
        if path.is_file() and relative.parts[:2] != ("GameData", "Save"):
            put(CACHE / "steam" / relative, lambda out, path=path: shutil.copyfile(path, out))


def copy_xbox(iso):
    for name, start, length in (disc := XboxDisc(iso)).files:
        put(CACHE / "xbox" / name, lambda out, start=start, length=length: disc.extract(start, length, out))
    link = CACHE / "iso" / ISO_NAME
    if not link.exists():
        link.parent.mkdir(parents=True, exist_ok=True)
        link.unlink(missing_ok=True)
        link.symlink_to(iso.resolve())


def sha256(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def hash_cache():
    paths = [p for side in ("steam", "xbox") for p in sorted((CACHE / side).rglob("*")) if p.is_file()]
    with ThreadPoolExecutor() as pool:
        return dict(zip((p.relative_to(CACHE).as_posix() for p in paths), pool.map(sha256, paths)))


def make_venv():
    home = CACHE / "venv"
    if not (home / "bin" / "python").exists():
        venv.create(home, with_pip=True)
    subprocess.run([home / "bin" / "python", "-m", "pip", "install", "-q", "--disable-pip-version-check",
                    "-r", REQUIREMENTS], check=True)


def check():
    problems = []
    for tool in TOOLS:
        if not shutil.which(tool):
            problems.append(f"{tool} is not installed")
    if not ghidra_dir():
        problems.append("Ghidra was not found (set GHIDRA_INSTALL_DIR)")
    elif not shutil.which("java") and not java_home():
        problems.append("Ghidra needs java, which was not found")
    python = CACHE / "venv" / "bin" / "python"
    if not python.exists() or subprocess.run([python, "-c", "import capstone, unicorn"], capture_output=True).returncode:
        problems.append("the python packages are missing")
    if not (CACHE / "iso" / ISO_NAME).exists():
        problems.append("the Xbox disc image is missing")

    wanted = dict(reversed(line.split("  ", 1)) for line in MANIFEST.read_text().splitlines())
    found = hash_cache()
    for name, digest in wanted.items():
        if found.get(name) != digest:
            problems.append(f"{name} {'differs from the manifest' if name in found else 'is missing'}")
    problems += [f"{name} is not in the manifest" for name in found if name not in wanted]

    for problem in problems[:40]:
        print(problem, file=sys.stderr)
    if problems:
        sys.exit(f"{len(problems)} problem(s)")
    print(f"ready: {len(found)} game files match, all tools found")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--steam", type=Path, help="the installed Steam release")
    parser.add_argument("--xbox-iso", type=Path, help="the USA Xbox disc image")
    parser.add_argument("--write-manifest", action="store_true")
    options = parser.parse_args()
    if options.steam:
        copy_steam(options.steam)
    if options.xbox_iso:
        copy_xbox(options.xbox_iso)
    if options.write_manifest:
        MANIFEST.write_text("".join(f"{digest}  {name}\n" for name, digest in sorted(hash_cache().items())), newline="\n")
    if options.steam or options.xbox_iso:
        make_venv()
    check()


if __name__ == "__main__":
    main()
