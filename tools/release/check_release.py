#!/usr/bin/env python3
"""Checks a release archive of Aiwha before it is handed out.

    check_release.py <archive> [--version 0.9.0] [--glibc 2.35]

- It is named aiwha-<version>-<linux|windows>-x86_64 and holds one folder of that name.
- It holds the installer, the program and the licences, and no file of the game: none has a game file's hash from
  config/data.sha256 or the extension of one of the game's packages.
- The program starts and says its version (aiwha --version). On Windows that is run only on Windows.
- On Linux: the program and its libraries in aiwha-lib need from the system only libc, libm, libstdc++, libgcc_s and
  what glibc itself is made of, no newer glibc or libstdc++ than --glibc and --glibcxx, and nothing ldd cannot find.
"""

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# extensions of the game's own files, which no release may hold
GAME_EXTENSIONS = {".u", ".utx", ".usx", ".ukx", ".uax", ".ctm", ".cts", ".int", ".ka", ".ogg", ".avi", ".mpg", ".bik",
                   ".xbe", ".xwb", ".xsb", ".xmv"}
# what the system gives every program; everything else must be in aiwha-lib
SYSTEM_LIBRARIES = re.compile(r"^(libc|libm|libdl|libpthread|librt|libstdc\+\+|libgcc_s|ld-linux-x86-64)\.so\.[0-9]+$")
BUNDLED = ["libSDL3.so.0", "libopenal.so.1", "libavcodec.so.62", "libavformat.so.62", "libavutil.so.60",
           "libswresample.so.6", "libswscale.so.9"]


def fail(message):
    print(f"FAIL: {message}")
    return 1


def game_hashes():
    hashes = set()
    for line in (ROOT / "config" / "data.sha256").read_text(encoding="utf-8").splitlines():
        digest, _, _ = line.partition("  ")
        if digest:
            hashes.add(digest)
    return hashes


def unpack(archive, into):
    if archive.name.endswith(".zip"):
        with zipfile.ZipFile(archive) as file:
            file.extractall(into)
    else:
        with tarfile.open(archive) as file:
            file.extractall(into, filter="tar") if hasattr(tarfile, "data_filter") else file.extractall(into)


def run(command, **options):
    return subprocess.run(command, capture_output=True, text=True, timeout=60, **options)


def newest_version(text, name):
    return max((tuple(int(part) for part in found.split(".")) for found in re.findall(rf"\b{name}_([0-9.]+[0-9])", text)),
               default=(0,))


def check_elf(path, glibc, glibcxx, errors):
    """The libraries an ELF file needs from the system and the newest glibc symbol it uses."""
    dynamic = run(["readelf", "-d", str(path)]).stdout
    for needed in re.findall(r"\(NEEDED\)\s+Shared library: \[(.+?)\]", dynamic):
        if needed not in BUNDLED and not SYSTEM_LIBRARIES.match(needed):
            errors.append(f"{path.name} needs {needed}, which is neither in the release nor everywhere")
    versions = run(["readelf", "-V", "-W", str(path)]).stdout
    newest = newest_version(versions, "GLIBC")
    if newest > tuple(int(part) for part in glibc.split(".")):
        errors.append(f"{path.name} needs glibc {'.'.join(map(str, newest))}, newer than {glibc}")
    newest_cxx = newest_version(versions, "GLIBCXX")
    if newest_cxx > tuple(int(part) for part in glibcxx.split(".")):
        errors.append(f"{path.name} needs libstdc++ {'.'.join(map(str, newest_cxx))}, newer than {glibcxx}")
    return dynamic, newest


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--version", help="the version the archive must be; by default the one in its name")
    parser.add_argument("--glibc", default="2.35", help="the newest glibc a Linux release may need (Ubuntu 22.04's)")
    parser.add_argument("--glibcxx", default="3.4.30", help="the newest libstdc++ symbol version it may need (GCC 12's, "
                                                            "which Ubuntu 22.04 and Debian 12 have)")
    args = parser.parse_args(argv)

    name = re.fullmatch(r"aiwha-([0-9]+\.[0-9]+\.[0-9]+)-(linux|windows)-x86_64\.(tar\.gz|zip)", args.archive.name)
    if not name:
        return fail(f"{args.archive.name} is not named aiwha-<version>-<linux|windows>-x86_64.<tar.gz|zip>")
    version, system = name.group(1), name.group(2)
    if args.version and args.version.lstrip("v") != version:
        return fail(f"{args.archive.name} is version {version}, not {args.version}")
    errors = []
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        unpack(args.archive, temp)
        top = [entry.name for entry in temp.iterdir()]
        folder = temp / args.archive.name.split(".tar.gz")[0].removesuffix(".zip")
        if top != [folder.name]:
            return fail(f"the archive should hold only the folder {folder.name}, and holds {top}")
        files = sorted(path for path in folder.rglob("*") if path.is_file())
        names = {path.relative_to(folder).as_posix() for path in files}
        program = "game/aiwha.exe" if system == "windows" else "game/aiwha"
        wanted = ["install.py", "make_port_ini.py", "Aiwha.ini", "data.sha256", "LICENSE", "VERSION", "README.txt",
                  "licenses/README.txt", "licenses/SDL3.txt", "licenses/OpenAL-Soft.txt", "licenses/Ogg.txt",
                  "licenses/Vorbis.txt", "licenses/FFmpeg.txt", program]
        if system == "windows":
            wanted += ["install.cmd", "uninstall.cmd", "python/python.exe", "python/LICENSE.txt", "game/OpenAL32.dll",
                       "game/avcodec-62.dll", "game/avformat-62.dll", "game/avutil-60.dll", "game/swresample-6.dll",
                       "game/swscale-9.dll"]
        else:
            wanted += ["game/aiwha.sh"] + [f"game/aiwha-lib/{library}" for library in BUNDLED]
        for path in wanted:
            if path not in names:
                errors.append(f"{path} is missing")
        own = (folder / "VERSION").read_text(encoding="utf-8").strip() if "VERSION" in names else ""
        if not own.startswith(version):
            errors.append(f"VERSION says {own!r}, not {version}")

        # nothing of the game's
        hashes = game_hashes()
        for path in files:
            relative = path.relative_to(folder).as_posix()
            if path.suffix.lower() in GAME_EXTENSIONS and not relative.startswith("python/"):
                errors.append(f"{relative} has the extension of a game file")
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            if digest in hashes:
                errors.append(f"{relative} is a file of the game")

        if system == "linux" and sys.platform.startswith("linux"):
            dynamic, newest = check_elf(folder / program, args.glibc, args.glibcxx, errors)
            if "(RPATH)" not in dynamic or "$ORIGIN/aiwha-lib" not in dynamic:
                errors.append("aiwha has no RPATH to $ORIGIN/aiwha-lib")
            for library in sorted((folder / "game" / "aiwha-lib").glob("*")):
                newest = max(newest, check_elf(library, args.glibc, args.glibcxx, errors)[1])
                if library.name not in BUNDLED:
                    errors.append(f"game/aiwha-lib/{library.name} is not one of the libraries a release brings")
            print(f"Newest glibc symbol used: {'.'.join(map(str, newest))}")
            # with no library path, as a desktop starts it
            env = {key: value for key, value in os.environ.items() if key != "LD_LIBRARY_PATH"}
            ldd = run(["ldd", str(folder / program)], env=env).stdout
            print(ldd, end="")
            if "not found" in ldd:
                errors.append("ldd cannot find every library aiwha needs")
            for library in BUNDLED:
                if not re.search(rf"{re.escape(library)} => {re.escape(str(folder))}/game/aiwha-lib/", ldd):
                    errors.append(f"{library} is not loaded from aiwha-lib")
        if (system == "linux" and sys.platform.startswith("linux")) or (system == "windows" and sys.platform == "win32"):
            started = run([str(folder / program), "--version"], env={**os.environ, "SDL_VIDEO_DRIVER": "dummy"})
            print(f"aiwha --version: {started.stdout.strip()}")
            if started.returncode != 0 or not started.stdout.startswith(f"Aiwha {version}"):
                errors.append(f"aiwha --version said {started.stdout.strip()!r} {started.stderr.strip()!r}, "
                              f"exit code {started.returncode}")
            installer = run([sys.executable, str(folder / "install.py"), "--help"],
                            env={**os.environ, "PYTHONDONTWRITEBYTECODE": "1"})
            if installer.returncode != 0:
                errors.append(f"install.py --help failed: {installer.stderr.strip()}")

    for error in errors:
        print(f"FAIL: {error}")
    if not errors:
        print(f"{args.archive.name}: {len(files)} files, all checks passed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
