"""Presses real keys and moves the real mouse of a Windows desktop, for docs/windows-testing.md.

    tools/wine_test.sh run python/python.exe tools/wine_input.py "key enter; sleep 500; text Tester; key alt+enter"

Run it with a Windows Python, such as the one in the Windows release's python folder. AIWHA_KEY_SEQ and the other
scripted input go straight to the game; what this sends goes through Windows and the game's window, as a person's does.

    key <name>[+<name>]   press and let go, such as key f5 or key alt+enter
    hold <name> <ms>      hold a key
    scan <hex>[+<hex>]    press keys by their place, as set 1 scan codes, such as scan 10 for a US keyboard's Q
    text <text>           type text
    move <x> <y>          put the pointer at a fraction of the screen, such as move 0.5 0.5
    rel <dx> <dy>         move the mouse by counts, as the game reads it in play and in full screen
    click | rclick        press a mouse button
    sleep <ms>

pad0 to pad9 are the numpad's keys, which Windows reads by Num Lock; iso is the key beside the left shift in Europe.
"""

import ctypes
import sys
import time

KEYS = {"enter": 0x0D, "esc": 0x1B, "space": 0x20, "tab": 0x09, "back": 0x08, "shift": 0x10, "ctrl": 0x11, "alt": 0x12,
        "left": 0x25, "up": 0x26, "right": 0x27, "down": 0x28, "win": 0x5B, "menu": 0x5D, "numlock": 0x90, "print": 0x2C,
        **{f"f{n}": 0x6F + n for n in range(1, 13)}}
EXTENDED = {0x25, 0x26, 0x27, 0x28, 0x2C, 0x5B, 0x5D, 0x90}
PLACES = {"iso": 0x56, **dict(zip((f"pad{n}" for n in range(10)), (0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49)))}
KEYUP, EXTENDEDKEY, UNICODE, SCANCODE = 2, 1, 4, 8
MOVE, LEFTDOWN, LEFTUP, RIGHTDOWN, RIGHTUP, ABSOLUTE = 1, 2, 4, 8, 16, 0x8000


class Mouse(ctypes.Structure):
    _fields_ = [("dx", ctypes.c_long), ("dy", ctypes.c_long), ("data", ctypes.c_ulong), ("flags", ctypes.c_ulong),
                ("time", ctypes.c_ulong), ("extra", ctypes.c_void_p)]


class Key(ctypes.Structure):
    _fields_ = [("vk", ctypes.c_ushort), ("scan", ctypes.c_ushort), ("flags", ctypes.c_ulong), ("time", ctypes.c_ulong),
                ("extra", ctypes.c_void_p)]


class Either(ctypes.Union):
    _fields_ = [("mouse", Mouse), ("key", Key)]


class Input(ctypes.Structure):
    _fields_ = [("type", ctypes.c_ulong), ("u", Either)]


def send(event):
    if ctypes.windll.user32.SendInput(1, ctypes.byref(event), ctypes.sizeof(Input)) != 1:
        sys.exit("SendInput failed")


def mouse(flags, dx=0, dy=0):
    send(Input(0, Either(mouse=Mouse(int(dx), int(dy), 0, flags, 0, None))))


def place(scan, up):
    send(Input(1, Either(key=Key(0, scan, SCANCODE | (KEYUP if up else 0), 0, None))))


def key(vk, up):
    if vk in PLACES:
        return place(PLACES[vk], up)
    # for these two the system names another code than keyboards send
    scan = {KEYS["menu"]: 0x5D, KEYS["print"]: 0x37}.get(vk) or ctypes.windll.user32.MapVirtualKeyW(vk, 0)
    send(Input(1, Either(key=Key(vk, scan, (KEYUP if up else 0) | (EXTENDEDKEY if vk in EXTENDED else 0), 0, None))))


def code(name):
    name = name.lower()
    return name if name in PLACES else KEYS.get(name) or ord(name.upper())


def button(down, up):
    mouse(down)
    time.sleep(0.08)
    mouse(up)


def run(line):
    verb, _, rest = line.strip().partition(" ")
    if verb == "key":
        codes = [code(name) for name in rest.split("+")]
        for vk in codes:
            key(vk, False)
            time.sleep(0.06)
        for vk in reversed(codes):
            key(vk, True)
    elif verb == "scan":
        codes = [int(name, 16) for name in rest.split("+")]
        for up in (False, True):
            for scan in codes:
                place(scan, up)
            time.sleep(0.06)
    elif verb == "hold":
        name, ms = rest.split()
        key(code(name), False)
        time.sleep(float(ms) / 1000)
        key(code(name), True)
    elif verb == "text":
        for character in rest:
            for flags in (UNICODE, UNICODE | KEYUP):
                send(Input(1, Either(key=Key(0, ord(character), flags, 0, None))))
            time.sleep(0.04)
    elif verb == "move":
        x, y = map(float, rest.split())
        mouse(MOVE | ABSOLUTE, x * 65535, y * 65535)
    elif verb == "rel":
        mouse(MOVE, *map(int, rest.split()))
    elif verb == "click":
        button(LEFTDOWN, LEFTUP)
    elif verb == "rclick":
        button(RIGHTDOWN, RIGHTUP)
    elif verb == "sleep":
        time.sleep(float(rest) / 1000)
    else:
        sys.exit(f"unknown: {line}")
    time.sleep(0.05)


if len(sys.argv) != 2:
    sys.exit(__doc__)
for step in filter(str.strip, sys.argv[1].split(";")):
    run(step)
