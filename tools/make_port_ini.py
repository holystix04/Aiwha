#!/usr/bin/env python3
"""Writes Aiwha.ini into a System folder: the game's System.ini with the values in src/Port/Aiwha.ini replaced.

usage: make_port_ini.py [--user-dir DIR] [System folder]

--user-dir names the folder the game keeps its saves, profiles and changed settings in, as [Aiwha] UserDir. A path
that is not absolute starts at the System folder, so ".." keeps them in the copy's own GameData/Save. Without it they
go to the user's own data folder. tools/install.py writes the ini of an installation.
"""
import argparse
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
INI = "Aiwha.ini"
# the values the port replaces: beside this script in a release, in the source tree otherwise
OVERRIDES = next((path for path in (HERE / INI, HERE.parent / "src" / "Port" / INI) if path.is_file()), HERE / INI)
# the pc classes the port replaces: they read their config under their own class names
SECTIONS = {
    "windrv.windowsclient": "PortDrv.PortClient",
    "d3ddrv.d3drenderdevice": "PortDrv.PortRenderDevice",
    "alaudio.alaudiosubsystem": "PortDrv.ALAudioSubsystem",
}


class IniError(Exception):
    pass


def section_of(line):
    line = line.strip()
    return line[1:-1].lower() if line.startswith("[") and line.endswith("]") else None


def find_system_ini(system):
    """The game's own ini in a System folder. The Steam release names it system.ini."""
    return next((path for path in sorted(system.iterdir()) if path.name.lower() == "system.ini"), None)


def port_ini(data, overrides_text, user_dir=None, source="System.ini"):
    """The port's ini, as bytes, from the bytes of the game's System.ini."""
    overrides = {}
    # Key+=Value lines go in ahead of the game's own lines for that key, so the port's search paths come first
    inserts = {}
    section = None
    for line in overrides_text.splitlines():
        if line.startswith(";") or not line.strip():
            continue
        if section_of(line) is not None:
            section = section_of(line)
            continue
        key, value = line.split("=", 1)
        if key.endswith("+"):
            inserts.setdefault((section, key[:-1].lower()), []).append(key + "=" + value)
            continue
        overrides[(section, key.lower())] = value

    output = []
    section = None
    done = set()
    client = None
    ending = "\r\n"
    for line in data.decode("latin-1").splitlines(keepends=True):
        body = line.rstrip("\r\n")
        tail = line[len(body):]
        ending = tail or ending
        if section_of(body) in SECTIONS:
            body = f"[{SECTIONS[section_of(body)]}]"
        if section_of(body) is not None:
            section = section_of(body)
        elif "=" in body and not body.startswith(";"):
            key = body.split("=", 1)[0]
            name = (section, key.lower())
            base = (section, key.rstrip("+").lower())
            if name == ("engine.engine", "viewportmanager"):
                client = body.split("=", 1)[1].strip().lower()
            if base in inserts and base not in done:
                output += [extra + ending for extra in inserts[base]]
                done.add(base)
            if name in overrides and name not in done:
                body = key + "=" + overrides[name]
                done.add(name)
        output.append(body + tail)

    missing = (set(overrides) | set(inserts)) - done
    if missing:
        raise IniError(f"keys not found in {source}: {sorted(missing)}")
    if client == "xboxdrv.xboxclient":
        raise IniError(f"{source} is the Xbox version's. Only the PC version's files can be played.")
    if client != "windrv.windowsclient":
        raise IniError(f"{source} does not name the PC version's viewport manager")
    if user_dir:
        # the port's own section, read by the launcher before the game's config
        if output and not output[-1].endswith(("\r", "\n")):
            output.append(ending)
        output += [ending, "[Aiwha]" + ending, f"UserDir={user_dir}" + ending]
    return "".join(output).encode("latin-1")


def main():
    parser = argparse.ArgumentParser(description="Write Aiwha.ini into a copy of the game's System folder.")
    parser.add_argument("--user-dir", help="folder for saves and settings; '..' keeps them in the copy")
    parser.add_argument("system", nargs="?", type=pathlib.Path, default=HERE.parent / "game" / "System")
    args = parser.parse_args()
    if not args.system.is_dir():
        sys.exit(f"{args.system} is not a folder")
    source = find_system_ini(args.system)
    if source is None:
        sys.exit(f"no System.ini in {args.system}")
    try:
        data = port_ini(source.read_bytes(), OVERRIDES.read_text(), args.user_dir, str(source))
    except IniError as error:
        sys.exit(str(error))
    (args.system / INI).write_bytes(data)
    print(f"wrote {args.system / INI}")


if __name__ == "__main__":
    main()
