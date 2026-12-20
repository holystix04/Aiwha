#!/usr/bin/env python3
"""Writes game/System/<Port>Port.ini: the game's System.ini with the values in src/Port/<Port>/<Port>Port.ini replaced.

usage: make_port_ini.py [--port Mac|Vita] [System folder]. the port is Mac when not given.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
args = sys.argv[1:]
PORT = "Mac"
if args[:1] == ["--port"]:
    PORT = args[1]
    args = args[2:]
SYSTEM = pathlib.Path(args[0]) if args else ROOT / "game" / "System"
INI = PORT + "Port.ini"


def section_of(line):
    line = line.strip()
    return line[1:-1].lower() if line.startswith("[") and line.endswith("]") else None


overrides = {}
# Key+=Value lines go in ahead of the game's own lines for that key, so the port's search paths come first
inserts = {}
section = None
for line in (ROOT / "src" / "Port" / PORT / INI).read_text().splitlines():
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

data = (SYSTEM / "System.ini").read_bytes().decode("latin-1")
output = []
section = None
done = set()
for line in data.splitlines(keepends=True):
    body = line.rstrip("\r\n")
    ending = line[len(body):]
    # the client, render device and audio read their config under their own class names
    if section_of(body) == "xboxdrv.xboxclient":
        body = "[PortDrv.PortClient]"
    if section_of(body) == "d3ddrv.d3drenderdevice":
        body = "[PortDrv.PortRenderDevice]"
    if section_of(body) == "xboxaudio.xboxaudiosubsystem":
        body = "[PortDrv.PortAudioSubsystem]"
    if section_of(body) is not None:
        section = section_of(body)
    elif "=" in body and not body.startswith(";"):
        key = body.split("=", 1)[0]
        name = (section, key.lower())
        base = (section, key.rstrip("+").lower())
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
(SYSTEM / INI).write_bytes("".join(output).encode("latin-1"))
print(f"wrote {SYSTEM / INI}")
