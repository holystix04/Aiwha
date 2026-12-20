#!/usr/bin/env python3
"""Writes Aiwha.ini into a System folder: the game's System.ini with the values in src/Port/Aiwha.ini replaced.

usage: make_port_ini.py [System folder]
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SYSTEM = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "game" / "System"
INI = "Aiwha.ini"
# which release the files are, by their own viewport manager; the port reads it from [Aiwha] Release
RELEASES = {
    "windrv.windowsclient": "PC",
    "xboxdrv.xboxclient": "Xbox",
}
# the port's audio device for each release's: the pc's openal one, the xbox's xact banks
AUDIO_DEVICES = {
    "alaudio.alaudiosubsystem": "PortDrv.ALAudioSubsystem",
    "xboxaudio.xboxaudiosubsystem": "PortDrv.PortAudioSubsystem",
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
release = None
for line in data.splitlines(keepends=True):
    body = line.rstrip("\r\n")
    ending = line[len(body):]
    # the client, render device and audio read their config under their own class names
    if section_of(body) == "xboxdrv.xboxclient":
        body = "[PortDrv.PortClient]"
    # the pc's windows client, whose settings the port's client takes
    if section_of(body) == "windrv.windowsclient":
        body = "[PortDrv.PortClient]"
    if section_of(body) == "d3ddrv.d3drenderdevice":
        body = "[PortDrv.PortRenderDevice]"
    if section_of(body) == "xboxaudio.xboxaudiosubsystem":
        body = "[PortDrv.PortAudioSubsystem]"
    if section_of(body) == "alaudio.alaudiosubsystem":
        body = "[PortDrv.ALAudioSubsystem]"
    if section_of(body) is not None:
        section = section_of(body)
    elif "=" in body and not body.startswith(";"):
        key = body.split("=", 1)[0]
        name = (section, key.lower())
        base = (section, key.rstrip("+").lower())
        if name == ("engine.engine", "viewportmanager"):
            release = RELEASES.get(body.split("=", 1)[1].strip().lower(), release)
        if base in inserts and base not in done:
            output += [extra + ending for extra in inserts[base]]
            done.add(base)
        if name in overrides and name not in done:
            body = key + "=" + overrides[name]
            done.add(name)
        # the release's audio device, as the port's class for it
        elif name == ("engine.engine", "audiodevice"):
            value = body.split("=", 1)[1].strip()
            body = key + "=" + AUDIO_DEVICES.get(value.lower(), value)
    output.append(body + ending)

missing = (set(overrides) | set(inserts)) - done
if missing:
    sys.exit(f"keys not found in System.ini: {sorted(missing)}")
if release is None:
    sys.exit("System.ini names neither the pc's nor the xbox's viewport manager")
ending = "\r\n" if "\r\n" in data else "\n"
if output and not output[-1].endswith(("\n", "\r")):
    output.append(ending)
output.append(f"{ending}[Aiwha]{ending}Release={release}{ending}")
(SYSTEM / INI).write_bytes("".join(output).encode("latin-1"))
print(f"wrote {SYSTEM / INI}")
