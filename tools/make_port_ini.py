#!/usr/bin/env python3
"""Writes Aiwha.ini into a System folder: the game's System.ini with the values in src/Port/Aiwha.ini replaced.

usage: make_port_ini.py [System folder]
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SYSTEM = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "game" / "System"
INI = "Aiwha.ini"
# the pc classes the port replaces: they read their config under their own class names
SECTIONS = {
    "windrv.windowsclient": "PortDrv.PortClient",
    "d3ddrv.d3drenderdevice": "PortDrv.PortRenderDevice",
    "alaudio.alaudiosubsystem": "PortDrv.ALAudioSubsystem",
}


def section_of(line):
    line = line.strip()
    return line[1:-1].lower() if line.startswith("[") and line.endswith("]") else None


overrides = {}
# Key+=Value lines go in ahead of the game's own lines for that key, so the port's search paths come first
inserts = {}
section = None
for line in (ROOT / "src" / "Port" / INI).read_text().splitlines():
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

# the steam release names it system.ini
source = next((path for path in SYSTEM.iterdir() if path.name.lower() == "system.ini"), None)
if source is None:
    sys.exit(f"no System.ini in {SYSTEM}")
data = source.read_bytes().decode("latin-1")
output = []
section = None
done = set()
client = None
for line in data.splitlines(keepends=True):
    body = line.rstrip("\r\n")
    ending = line[len(body):]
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
    output.append(body + ending)

missing = (set(overrides) | set(inserts)) - done
if missing:
    sys.exit(f"keys not found in System.ini: {sorted(missing)}")
if client == "xboxdrv.xboxclient":
    sys.exit(f"{source} is the Xbox version's. Only the PC version's files can be played.")
if client != "windrv.windowsclient":
    sys.exit(f"{source} does not name the PC version's viewport manager")
(SYSTEM / INI).write_bytes("".join(output).encode("latin-1"))
print(f"wrote {SYSTEM / INI}")
