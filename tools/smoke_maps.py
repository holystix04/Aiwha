#!/usr/bin/env python3
"""Start each map in the port with no window, let it run, and report what happened.

    tools/smoke_maps.py                      every campaign map
    tools/smoke_maps.py geo_01a ras_02b      only these
    tools/smoke_maps.py --seconds 120 -j 2   two minutes of game time each, two at a time

Each map starts from a run copy of the game's System folder (~/.cache/aiwha/run-smoke/slot<N>, made here) with a
user folder of its own for saves and settings (user<N> beside it, emptied before each run), so runs share nothing
and the user's own saves are never touched. It draws on SDL's offscreen video driver and plays its sound into no
device, so nothing appears on the desktop and no display is needed. The port's
smoke mode (AIWHA_AUTOTEST_MODE=smoke, src/Port/Common/PortAutoTest.cpp) presses Enter on the briefing shown when
loading ends and on any other menu that pauses the game, asks for a few frames, and exits after --seconds of game
time. Nothing is cheated and nothing else is pressed.

For each map the report gives: whether it loaded, how the run ended (ran its time, left for another map, crashed
with its backtrace, stopped on a fatal error or failed assertion, or hung), the script warnings and other warnings
and errors of its log grouped and counted, the files the port refused to write into the game's own folders, and the
frames. Everything is written under --out (build/smoke):

    report.md, report.json     the results
    index.html                 the same with every map's frames, to look through
    <map>/log.txt              the run's whole log
    <map>/*.png                its frames, and sheet.png with all of them side by side

With --drive the port's autopilot (AIWHA_AUTOPILOT, src/Port/Common/PortAutopilot.cpp) plays each map to its end
in place of a person: god mode, then it walks the level's path network with the movement keys towards what the
level's scripts wait for, uses what has to be used and shoots the enemies, so the map ends by its own trigger. It
falls back to putting the player beside its goal, killing the enemies a script waits for, causing the awaited event,
and last, when --seconds of game time have gone, to the level-skip cheat. A map that met a goal (reached or touched
one, or ordered a marker for the first time) within the last --grace seconds (120) is not skipped then but played on
while it goes on meeting them, up to --max-seconds (twice --seconds), so a slow map is not taken for a stuck one. The report says which were needed, which
markers the squad was ordered onto and which squad members were revived. With
--campaign the maps are played in one run from the first one named (default pro), each from the travel the one
before ended with, until the menus' map is reached (or the map --until names). --save-check <s> quick-saves each map s seconds in and loads that
save 20 s later, and the report compares the player's state before and after.

A run that stops is ended and reported as hung, not waited on. The port logs something at least every ten seconds while
it runs, so a log silent for --stall seconds (60) means the game thread does not come round; a game clock that stands
still for four times as long, with the log going on, means something keeps the map paused. Either way gdb takes every
thread's stack twice, three seconds apart, into <map>/hang.txt, and the report says whether the game thread was in the
same place both times and how much processor time it used: one stack alone cannot tell a stuck call from a frame like
any other. A core would hold the game's memory, so none is made.

The frames are pictures of the game: look at them, never commit them.
"""

import argparse
import ctypes
import html
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import zlib
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from queue import Queue

REPO = Path(__file__).resolve().parent.parent
CACHE = Path(os.environ.get("AIWHA_CACHE", Path.home() / ".cache" / "aiwha"))
# the single-player maps: the prologue, the three campaigns with their briefings, the epilogue and the menus' map
CAMPAIGN = re.compile(r"^(pro|epilogue|entry|(geo|ras|yyy)_?\w+)$")
ORDER = ("pro", "geo", "ras", "yyy", "epilogue", "entry")
# prctl's PR_SET_PTRACER with any process, so gdb may look into a run where yama lets only a parent do so
LIBC = ctypes.CDLL(None, use_errno=True) if sys.platform == "linux" else None
PR_SET_PTRACER = 0x59616D61
# a script warning that repeats this often in one run is reported as a storm
STORM = 50


def campaign_maps(maps_dir):
    names = sorted(path.stem.lower() for path in maps_dir.iterdir() if path.suffix.lower() == ".ctm")
    names = [name for name in names if CAMPAIGN.match(name)]
    return sorted(names, key=lambda name: (next(i for i, start in enumerate(ORDER) if name.startswith(start)), name))


def make_slot(slot, data):
    """A run copy: System copied, so the port's ini can be put beside the game's, every other folder a link."""
    game = slot / "GameData"
    system = game / "System"
    if not system.is_dir():
        game.mkdir(parents=True, exist_ok=True)
        for folder in data.iterdir():
            if folder.name.lower() == "system":
                shutil.copytree(folder, system, dirs_exist_ok=True)
            elif folder.name.lower() not in ("save", "out") and not (game / folder.name).exists():
                (game / folder.name).symlink_to(folder.resolve())
        for path in [system, *system.rglob("*")]:
            path.chmod(path.stat().st_mode | 0o200)
    # written every time, so a copy made for an older port gets this one's ini
    subprocess.run([sys.executable, str(REPO / "tools" / "make_port_ini.py"), str(system)], check=True, stdout=subprocess.DEVNULL)
    return system


def write_png(path, width, height, rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    raw = b"".join(b"\0" + row for row in rows)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def read_ppm(path):
    data = path.read_bytes()
    # "P6\n<width> <height>\n255\n", then the pixels, which may begin with bytes that look like white space
    header = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    if not header:
        return None
    width, height = int(header.group(1)), int(header.group(2))
    pixels = data[header.end():]
    if len(pixels) < width * height * 3:
        return None
    return width, height, [pixels[y * width * 3:(y + 1) * width * 3] for y in range(height)]


def convert_frames(folder):
    """Turns the run's ppm dumps into png files and one sheet of them all; returns the png names in order."""
    names = []
    images = []
    for ppm in sorted(folder.glob("frame*.ppm")):
        image = read_ppm(ppm)
        if image:
            write_png(ppm.with_suffix(".png"), *image)
            names.append(ppm.with_suffix(".png").name)
            images.append(image)
        ppm.unlink()
    same = [image for image in images if image[:2] == images[0][:2]]
    if same:
        width, height = same[0][:2]
        gap = b"\0" * 12
        rows = [gap.join(image[2][y] for image in same) for y in range(height)]
        write_png(folder / "sheet.png", width * len(same) + 4 * (len(same) - 1), height, rows)
    return names


def symbolize(exe, lines):
    """The crash handler prints module(+offset) [address]; addr2line names the port's own frames."""
    out = []
    for line in lines:
        match = re.match(r"(\S+)\(\+0x([0-9a-f]+)\)", line)
        if not match:
            continue
        if Path(match.group(1)).resolve() != exe.resolve():
            out.append(f"{Path(match.group(1)).name}+0x{match.group(2)}")
            continue
        # a frame's address is where its call returns to, so the byte before it is still in the calling line
        address = hex(max(int(match.group(2), 16) - 1, 0))
        try:
            result = subprocess.run(["addr2line", "-f", "-C", "-i", "-e", str(exe), address],
                                    capture_output=True, text=True, timeout=120).stdout.split("\n")
        except (OSError, subprocess.TimeoutExpired):
            result = []
        pairs = [(result[i], result[i + 1]) for i in range(0, len(result) - 1, 2)]
        if not pairs:
            out.append(f"aiwha+0x{match.group(2)}")
        for function, place in pairs:
            place = place.split(" (discriminator")[0]
            try:
                place = str(Path(place.rsplit(":", 1)[0]).resolve().relative_to(REPO)) + ":" + place.rsplit(":", 1)[1]
            except (ValueError, IndexError):
                pass
            out.append(f"{function} at {place}")
    return out


# the object a script warning names is left out, so the same fault in many actors counts as one
SCRIPT_WARNING = re.compile(r"^ScriptWarning: (\S+) \S+ \((Function \S+)\) (.*)$")


def fields_of(body):
    return dict(re.findall(r"(\w+)=(\S+)", body))


def parse_log(text, exe, timed_out):
    result = {"loaded": False, "end": None, "hang": "", "left_for": None, "how": None, "fatal": [], "backtrace": [], "menus": [], "status": [],
              "script_warnings": {}, "warnings": {}, "errors": {}, "refused_writes": {}, "storms": [], "presses": 0,
              "fallbacks": [], "saves": [], "states": {}, "goals": 0, "steps": None, "orders": {}, "revives": [], "played_on": None}
    script, warnings, errors, refused = Counter(), Counter(), Counter(), Counter()
    lines = text.split("\n")
    crash_at = None
    for index, line in enumerate(lines):
        if line.startswith("Critical: "):
            result["fatal"].append(line[len("Critical: "):])
        elif line == "crash backtrace:" and crash_at is None:
            crash_at = index
        elif line.startswith("ScriptWarning: "):
            match = SCRIPT_WARNING.match(line)
            script[f"{match.group(1)} ({match.group(2)}) {match.group(3)}" if match else line[len("ScriptWarning: "):]] += 1
        elif line.startswith("Warning: ") and not line.startswith("Warning: Dynamic load "):
            warnings[line[len("Warning: "):]] += 1
        elif line.startswith("Error: "):
            errors[line[len("Error: "):]] += 1
        elif line.startswith("Log: Not writing "):
            # the file manager kept the port from writing into the game's own folders
            refused[line[len("Log: Not writing "):].split(": the game's own folders")[0]] += 1
        elif " AT: smoke " in line:
            body = line.split(" AT: smoke ", 1)[1]
            fields = dict(re.findall(r"(\w+)=(\S+)", body))
            if body.startswith("start "):
                result["loaded"] = True
            elif body.startswith("done "):
                result["end"] = "done"
            elif body.startswith("left "):
                result["end"] = "left"
                result["left_for"] = fields.get("for")
                result["how"] = fields.get("how")
            elif body.startswith("gave up "):
                result["end"] = "gave up"
            elif body.startswith("menu ") and body.split()[1] != "none":
                result["menus"].append(body.split()[1])
            elif body.startswith("enter "):
                result["presses"] += 1
            elif body.startswith("status "):
                result["status"].append(fields)
            elif body.startswith("extended "):
                result["played_on"] = fields.get("t")
            elif body.startswith("quicksave refused"):
                result["states"]["refused"] = {}
            elif body.startswith("saved "):
                result["saves"].append(body.split()[1] + " at " + fields.get("t", "?") + " s")
        elif " AT: drive " in line:
            body = line.split(" AT: drive ", 1)[1]
            if body.startswith("fallback "):
                result["fallbacks"].append(re.sub(r" map=\S+", "", body[len("fallback "):]))
            elif body.startswith(("order ", "used ")):
                # each marker the squad was ordered onto: how often, and the state it was last seen in
                name = body.split()[1]
                if body.startswith("order "):
                    result["orders"].setdefault(name, [0, "?"])[0] += 1
                elif name in result["orders"]:
                    result["orders"][name][1] = fields_of(body).get("state", "?")
            elif body.startswith("revived "):
                result["revives"].append(body[len("revived "):].split(" targettype")[0])
            elif body.startswith("goal ") and not body.startswith("goal none"):
                result["goals"] += 1
            elif body.startswith("summary "):
                result["steps"] = int(re.search(r"steps=(\d+)", body).group(1))
        elif line.startswith("Log: SaveState: smoke-"):
            label, rest = line[len("Log: SaveState: smoke-"):].split(" ", 1)
            state = dict(re.findall(r"(\w+)=(\S+)", rest.split(" items=")[0]))
            items = re.search(r"items=\[([^]]*)\]", rest)
            squad = re.search(r"squad=\[([^]]*)\]", rest)
            state["items"] = items.group(1) if items else ""
            state["squad"] = squad.group(1) if squad else ""
            # the last state of a map is what it hands on
            result["states"]["last" if label == "play" else label] = state
    # the backtrace a killed run prints is only the display or the kill, not a fault
    if crash_at is not None and not timed_out:
        frames = []
        for line in lines[crash_at + 1:]:
            if line == "crash backtrace:":
                continue
            if not re.match(r"\S+\(\+0x[0-9a-f]+\)|\S+\(\S*\) \[0x", line):
                break
            frames.append(line)
        result["backtrace"] = symbolize(exe, frames)
    result["script_warnings"] = dict(script.most_common())
    result["warnings"] = dict(warnings.most_common())
    result["errors"] = dict(errors.most_common())
    result["refused_writes"] = dict(refused.most_common())
    result["storms"] = [key for key, count in script.most_common() if count >= STORM]
    return result


def split_segments(text):
    """A campaign run's log, cut where each map starts: [(map, text)], the first part also holding what came before."""
    parts = re.split(r"(?m)^(?=.* AT: smoke start map=)", text)
    out = []
    for part in parts:
        match = re.search(r" AT: smoke start map=(\S+)", part)
        if match:
            out.append([match.group(1).lower(), part])
        elif out:
            out[-1][1] += part
        else:
            out.append([None, part])
    if len(out) > 1 and out[0][0] is None:
        out[1][1] = out[0][1] + out[1][1]
        out.pop(0)
    return [tuple(item) for item in out]


def judge(result, code, timed_out, last):
    """The verdict for one map of a run; a crash, a hang or the exit code belong to the run's last map only."""
    if last and timed_out:
        return "hung" if result["loaded"] or result["hang"] else "never loaded"
    if result["fatal"]:
        return "fatal error"
    if result["backtrace"] or (last and code < 0):
        return "crash"
    if not result["loaded"]:
        return "never started" if result["end"] == "gave up" else "never loaded"
    if result["end"] == "left":
        if result["how"] == "skip":
            return "skipped to " + (result["left_for"] or "?")
        return "left for " + (result["left_for"] or "?")
    if result["end"] == "done" and (code == 0 or not last):
        return "ran"
    return f"stopped (exit {code})"


def save_check(result):
    """Compares the player's state when the quick save was made with its state after the quick load."""
    saved, loaded = result["states"].get("saved"), result["states"].get("loaded")
    if "refused" in result["states"]:
        return "quick save refused by the game"
    if not saved:
        return None
    if not loaded:
        return "saved, not loaded back"
    try:
        a = [float(v) for v in saved["pos"].split(",")]
        b = [float(v) for v in loaded["pos"].split(",")]
        moved = sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5
    except (KeyError, ValueError):
        return "loaded, state unreadable"
    same = moved < 64 and saved.get("health") == loaded.get("health") and saved.get("map") == loaded.get("map")
    return ("loads back" if same else "loads back different") + f" (moved {moved:.0f}, health {saved.get('health')} -> {loaded.get('health')})"


def describe_state(state):
    squad = [member.split("@")[0] for member in state.get("squad", "").split() if member]
    items = [item for item in state.get("items", "").split() if item]
    return f"health {state.get('health', '?')}, shields {state.get('shields', '?')}, {len(items)} items, squad {', '.join(squad) or 'none'}"


def carry(before, after):
    """What the player arrived with, beside what the map before handed on."""
    arrived = after["states"].get("arrived")
    if not arrived:
        return None
    text = "arrived with " + describe_state(arrived)
    handed = before["states"].get("last") if before else None
    if handed:
        lost = [item.split(":")[0] for item in handed.get("items", "").split() if item.split(":")[0] not in arrived.get("items", "")]
        squad_before = len([m for m in handed.get("squad", "").split() if m])
        squad_after = len([m for m in arrived.get("squad", "").split() if m])
        if lost:
            text += "; lost " + ", ".join(lost)
        if squad_before != squad_after:
            text += f"; squad {squad_before} -> {squad_after}"
    return text


def child_setup():
    os.nice(5)
    if LIBC:
        LIBC.prctl(PR_SET_PTRACER, ctypes.c_ulong(-1), 0, 0, 0)


def game_pid(pid, exe):
    """The game's own process: pid, or the one under it when a wrapper such as xvfb-run was started."""
    queue = [pid]
    while queue:
        at = queue.pop(0)
        try:
            if Path(os.readlink(f"/proc/{at}/exe")) == exe:
                return at
            for task in Path(f"/proc/{at}/task").iterdir():
                queue += [int(child) for child in (task / "children").read_text().split()]
        except OSError:
            pass
    return pid


def thread_seconds(pid):
    """Processor time each thread has used, by thread id."""
    out = {}
    try:
        for task in Path(f"/proc/{pid}/task").iterdir():
            fields = (task / "stat").read_text().rsplit(")", 1)[1].split()
            out[int(task.name)] = (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")
    except OSError:
        pass
    return out


def stacks(pid):
    try:
        done = subprocess.run(["gdb", "-p", str(pid), "-batch", "-iex", "set debuginfod enabled off", "-ex", "set pagination off",
                               "-ex", "thread apply all bt 40"], capture_output=True, text=True, errors="replace",
                              stdin=subprocess.DEVNULL, timeout=120)
        return done.stdout + done.stderr
    except (OSError, subprocess.TimeoutExpired) as error:
        return f"no stacks: {error}\n"


def game_thread(text):
    """The game thread's id and its frames as "function at place" from gdb's list of every thread's stack."""
    for part in re.split(r"(?m)^(?=Thread \d+ )", text):
        if not re.search(r"\bGameMain ?\(", part):
            continue
        thread = re.search(r"LWP (\d+)", part)
        frames = []
        for line in re.findall(r"(?m)^#\d+ +(.*)$", part):
            # a frame without a name keeps its address, or two places in the driver would look like one
            line = re.sub(r"^0x[0-9a-f]+ in (?!\?\?)", "", line)
            name = re.match(r"(.*?) \(", line)
            place = re.search(r"(?: at | from )(\S+)$", line)
            where = place.group(1).replace(str(REPO) + "/", "") if place else ""
            frames.append((name.group(1) if name else line) + (" at " + where if where else ""))
        return int(thread.group(1)) if thread else 0, frames
    return 0, []


def look_at_hang(pid, exe, folder, why):
    """Two samples of every thread, three seconds apart, into hang.txt; returns what they show and the game thread's stack."""
    pid = game_pid(pid, exe)
    first, started, before = stacks(pid), time.time(), thread_seconds(pid)
    time.sleep(3)
    after, apart = thread_seconds(pid), time.time() - started
    second = stacks(pid)
    (folder / "hang.txt").write_text(f"{why}\n\n==== first sample\n{first}\n==== second sample, {apart:.0f} s later\n{second}")
    thread, frames = game_thread(first)
    _, later = game_thread(second)
    if not frames or not later:
        return why + "; gdb gave no stack of the game thread (see hang.txt)", frames or later
    used = after.get(thread, 0) - before.get(thread, 0)
    shared = 0
    while shared < min(len(frames), len(later)) and frames[-1 - shared] == later[-1 - shared]:
        shared += 1
    if frames == later:
        where = "in the same place in both samples"
    else:
        where = "moving: the samples share the stack up to " + (frames[-shared] if shared else "nothing")
    return f"{why}; the game thread was {where}, and used {used:.1f} s of processor time in {apart:.0f} s", frames


def wait_for(process, folder, args, timeout):
    """Waits for the run to end. Returns its exit code, and why it was ended and the game thread's stack if it had to be."""
    now = started = heard = moved = time.time()
    clock, text = None, b""
    with open(folder / "log.txt", "rb") as log:
        while True:
            try:
                return process.wait(timeout=1), "", []
            except subprocess.TimeoutExpired:
                pass
            now = time.time()
            new = log.read()
            if new:
                heard = now
                # the last whole status line tells the game's clock and the menu
                text = (text + new)[-65536:]
                found = re.findall(rb" AT: smoke status t=(\S+) .*? menu=(\S+)", text)
                if found and found[-1][0] != clock:
                    clock, moved = found[-1][0], now
                elif not found:
                    moved = now
            if now - heard > args.stall:
                why = f"nothing logged for {now - heard:.0f} s"
            elif now - moved > args.stall * 4:
                why = f"the game's clock stood at {clock.decode()} s for {now - moved:.0f} s, menu {found[-1][1].decode()}" if clock else ""
            elif now - started > timeout:
                why = f"still running after {timeout:.0f} s"
            else:
                continue
            why, frames = look_at_hang(process.pid, args.exe, folder, why)
            os.killpg(process.pid, signal.SIGKILL)
            return process.wait(), why, frames


def run_game(label, map_arg, args, slots, env_extra, timeout):
    """One run of the port in a run copy of its own; returns the folder with its log, the log, the exit code, and if it
    hung what was seen of it and the game thread's stack."""
    slot = slots.get()
    try:
        system = make_slot(args.run_root / f"slot{slot}", args.data)
        # the run's own folder for saves and settings, outside the copy and empty, so nothing of an earlier run or
        # of the user's reaches this one
        user = args.run_root / f"user{slot}"
        shutil.rmtree(user, ignore_errors=True)
        user.mkdir(parents=True)
        folder = args.out / label
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        env = dict(os.environ)
        env.update({
            "AIWHA_AUTOTEST": str(args.seconds), "AIWHA_AUTOTEST_GRACE": str(args.grace), "AIWHA_AUTOTEST_MAX": str(args.max_seconds),
            "AIWHA_AUTOTEST_MODE": "smoke", "AIWHA_AUTOTEST_SHOTS": args.shots,
            "AIWHA_DUMP_DIR": str(folder), "AIWHA_DUMP_EVERY": "1000000000",
            # the sound runs as it would, into no device
            "ALSOFT_DRIVERS": "null",
        })
        if args.drive:
            env["AIWHA_AUTOPILOT"] = "1"
        if args.drive or args.save_check:
            # a profile of the run's own, so its checkpoints and saves are written as a player's are
            env["AIWHA_SMOKE_PROFILE"] = "smoke"
        if args.save_check:
            env["AIWHA_SMOKE_SAVECHECK"] = str(args.save_check)
        env.update(env_extra)
        command = [str(args.exe), f"BASEDIR={system}/", f"USERDIR={user}/"] + ([] if map_arg == "entry" else [map_arg + ".ctm"])
        if args.video == "xvfb":
            env["SDL_VIDEO_DRIVER"] = "x11"
            command = ["xvfb-run", "-a", "-s", "-screen 0 1280x960x24"] + command
        else:
            env["SDL_VIDEO_DRIVER"] = "offscreen"
            for key in ("DISPLAY", "WAYLAND_DISPLAY"):
                env.pop(key, None)
        with open(folder / "log.txt", "wb") as log:
            process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env, cwd=folder,
                                       start_new_session=True, preexec_fn=child_setup)
            code, why, frames = wait_for(process, folder, args, timeout)
        return folder, (folder / "log.txt").read_text(errors="replace"), code, (why, frames)
    finally:
        slots.put(slot)


def frames_by_segment(folder, segments):
    """Converts the run's frames and gives each map its own: the dumps come in the order the log asked for them."""
    names = convert_frames(folder)
    out, at = [], 0
    for _, text in segments:
        count = len(re.findall(r" AT: smoke shot ", text))
        out.append(names[at:at + count])
        at += count
    if out and at < len(names):
        out[-1] += names[at:]
    return out


def finish(result, name, code, hang, wall, frames, last):
    why, stack = hang
    timed_out = bool(why)
    if timed_out and last:
        result.update({"hang": why, "backtrace": stack})
    result.update({"map": name, "exit": code, "timed_out": timed_out and last, "wall": wall, "frames": frames})
    result["verdict"] = judge(result, code, timed_out, last)
    result["ok"] = result["verdict"] == "ran" or result["verdict"].startswith(("left for", "skipped to"))
    result["save_check"] = save_check(result)
    return result


def print_result(result, lock):
    with lock:
        last = result["status"][-1] if result["status"] else {}
        extra = ""
        if result["hang"]:
            extra += "  " + result["hang"]
        if result["fallbacks"]:
            extra += "  fallbacks " + ", ".join(f"{count}x {kind}" for kind, count in Counter(f.split()[0] for f in result["fallbacks"]).items())
        if result["played_on"]:
            extra += f"  played on (at {result['played_on']} s)"
        if result["saves"]:
            extra += f"  saves {len(result['saves'])}"
        if result["save_check"]:
            extra += "  " + result["save_check"]
        print(f"{result['map']:16} {result['verdict']:22} {result['wall']:6.0f}s  script warnings {sum(result['script_warnings'].values()):5}"
              f"  state {last.get('state', '-')}{extra}", flush=True)


def run_map(name, args, slots, lock):
    started = time.time()
    folder, text, code, hang = run_game(name, name, args, slots, {}, args.timeout)
    result = parse_log(text, args.exe, bool(hang[0]))
    result = finish(result, name, code, hang, round(time.time() - started, 1), convert_frames(folder), True)
    print_result(result, lock)
    return result


def run_campaign(start, args, slots, lock):
    """The maps in one run from the start map on, each from the one before's travel, until the menus' map."""
    started = time.time()
    follow = {"AIWHA_SMOKE_FOLLOW": "1"}
    if args.until:
        follow["AIWHA_SMOKE_UNTIL"] = args.until.lower()
    folder, text, code, hang = run_game("campaign", start, args, slots, follow, args.timeout)
    segments = split_segments(text)
    frames = frames_by_segment(folder, segments)
    results = []
    for index, ((name, part), shots) in enumerate(zip(segments, frames)):
        last = index == len(segments) - 1
        result = parse_log(part, args.exe, bool(hang[0]) and last)
        wall = re.search(r" AT: smoke (?:left|done) .*real=([\d.]+)", part)
        result = finish(result, name or start, code, hang, float(wall.group(1)) if wall else 0.0, [f"../campaign/{n}" for n in shots], last)
        result["carry"] = carry(results[-1] if results else None, result)
        print_result(result, lock)
        results.append(result)
    print(f"campaign run: {round(time.time() - started)} s, exit {code}{' (hung)' if hang[0] else ''}, log {folder / 'log.txt'}", flush=True)
    return results


def top(counts, limit):
    items = list(counts.items())
    lines = [f"  - {count}x {text}" for text, count in items[:limit]]
    if len(items) > limit:
        lines.append(f"  - and {len(items) - limit} more kinds, {sum(count for _, count in items[limit:])} lines")
    return lines


def write_reports(results, args):
    (args.out / "report.json").write_text(json.dumps(results, indent=1))
    good = sum(result["ok"] for result in results)
    how = ("driven by the autopilot" if args.drive else "standing where the map starts") + (", as one campaign run" if args.campaign else "")
    lines = [f"# Smoke run: {good} of {len(results)} maps ran", "",
             f"{args.seconds:g} s of game time each, {how}, video `{args.video}`.", "",
             "| Map | Result | Game s | Wall s | Fps | Script warnings | Storms | Refused writes | Last state | Menus |"
             + (" Fallbacks | Saves written | Save check |" if args.drive or args.save_check else ""),
             "|---|---|---:|---:|---:|---:|---:|---:|---|---|" + ("---|---:|---|" if args.drive or args.save_check else "")]
    for result in results:
        last = result["status"][-1] if result["status"] else {}
        fps = [float(status["fps"]) for status in result["status"] if "fps" in status]
        row = (f"| `{result['map']}` | {result['verdict']} | {last.get('t', '-')} | {result['wall']:.0f} | {min(fps) if fps else 0:.0f} |"
               f" {sum(result['script_warnings'].values())} | {len(result['storms'])} | {sum(result['refused_writes'].values())} |"
               f" {last.get('state', '-')} |"
               f" {', '.join(dict.fromkeys(result['menus'])) or '-'} |")
        if args.drive or args.save_check:
            kinds = Counter(f.split()[0] for f in result["fallbacks"])
            if result.get("carry"):
                result.setdefault("notes", []).append(result["carry"])
            row += (f" {', '.join(f'{count}x {kind}' for kind, count in kinds.items()) or 'none'} | {len(result['saves'])} |"
                    f" {result['save_check'] or '-'} |")
        lines.append(row)
    for result in results:
        if not (result["fatal"] or result["backtrace"] or result["script_warnings"] or result["warnings"] or result["errors"]
                or result["refused_writes"] or not result["ok"] or result["fallbacks"] or result["saves"] or result["orders"] or result["revives"] or result.get("carry") or result["played_on"]):
            continue
        lines += ["", f"## {result['map']}: {result['verdict']}", ""]
        if result["status"]:
            lines.append("- last status: " + " ".join(f"{key}={value}" for key, value in result["status"][-1].items()))
        if result["played_on"]:
            lines.append(f"- played on past its {args.seconds:g} s while it met goals (still at {result['played_on']} s)")
        for text in result.get("notes", []):
            lines.append(f"- {text}")
        for text in result["fallbacks"]:
            lines.append(f"- fallback: {text}")
        if result["orders"]:
            lines.append("- squad orders: " + ", ".join(f"{name} {count}x ({state})" for name, (count, state) in result["orders"].items()))
        for text in result["revives"]:
            lines.append(f"- revived: {text}")
        for text in result["saves"]:
            lines.append(f"- saved: {text}")
        if result["hang"]:
            lines.append(f"- hung: {result['hang']}. Every thread's stacks are in `{result['map'] if not args.campaign else 'campaign'}/hang.txt`")
        for text in result["fatal"]:
            lines.append(f"- fatal: {text}")
        if result["backtrace"]:
            lines += ["- backtrace:"] + [f"  - {frame}" for frame in result["backtrace"][:24]]
        for title, key in (("script warnings", "script_warnings"), ("warnings", "warnings"), ("errors", "errors"),
                           ("writes into the game's folders refused", "refused_writes")):
            if result[key]:
                lines += [f"- {title} ({sum(result[key].values())}):"] + top(result[key], args.top)
    (args.out / "report.md").write_text("\n".join(lines) + "\n")

    page = ["<!doctype html><meta charset=utf-8><title>Smoke run</title>",
            "<style>body{font:14px sans-serif;background:#111;color:#ddd;margin:16px}img{max-width:100%;display:block;margin:4px 0}"
            "h2{margin:24px 0 4px}.bad{color:#f77}.ok{color:#7c7}pre{white-space:pre-wrap;color:#aaa}a{color:#8bf}</style>",
            f"<h1>Smoke run: {good} of {len(results)} maps ran</h1>"]
    for result in results:
        kind = "ok" if result["ok"] else "bad"
        page.append(f"<h2 id={result['map']}>{result['map']} <span class={kind}>{html.escape(result['verdict'])}</span></h2>")
        page.append(f"<a href='{result['map']}/log.txt'>log</a>, {sum(result['script_warnings'].values())} script warnings")
        detail = ([f"hung: {result['hang']}"] if result["hang"] else []) + [f"fatal: {text}" for text in result["fatal"]] + result["backtrace"][:24] + top(result["script_warnings"], 6)
        if detail:
            page.append("<pre>" + html.escape("\n".join(detail)) + "</pre>")
        if result["frames"] and args.campaign:
            page.append("".join(f"<img src='{result['map']}/{name}' style='max-width:32%;display:inline-block'>" for name in result["frames"]))
        elif result["frames"]:
            page.append(f"<img src='{result['map']}/sheet.png'>")
    (args.out / "index.html").write_text("\n".join(page) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("maps", nargs="*", help="map names without .ctm (default: every campaign map)")
    parser.add_argument("--data", type=Path, default=CACHE / "steam" / "GameData", help="the game's GameData folder, only read")
    parser.add_argument("--run-root", type=Path, default=CACHE / "run-smoke", help="where the run copies are made")
    parser.add_argument("--exe", type=Path, default=REPO / "build" / "src" / "Launch" / "aiwha")
    parser.add_argument("--out", type=Path, default=REPO / "build" / "smoke")
    parser.add_argument("-j", "--jobs", type=int, default=3, help="maps run at once (default 3)")
    parser.add_argument("--seconds", type=float, default=90, help="game time each map runs (default 90)")
    parser.add_argument("--shots", help="game times to dump a frame at (default: start, middle and end)")
    parser.add_argument("--timeout", type=float, help="wall time after which a run is killed (default 4 x seconds + 180; with --drive, 4 x max-seconds + 180)")
    parser.add_argument("--stall", type=float, default=60, help="seconds without a log line after which a run is hung (default 60)")
    parser.add_argument("--video", choices=("offscreen", "xvfb"), default="offscreen",
                        help="offscreen draws on the graphics card with no display; xvfb draws in software under Xvfb, slowly")
    parser.add_argument("--top", type=int, default=12, help="kinds of warning listed per map in report.md")
    parser.add_argument("--drive", action="store_true",
                        help="the autopilot plays each map to its end; --seconds is then the game time before the level skip")
    parser.add_argument("--grace", type=float, default=120,
                        help="with --drive, a map that met a goal within this many seconds is played on past --seconds (default 120; 0: never)")
    parser.add_argument("--max-seconds", type=float, help="with --drive, the game time a map is played on to at most (default 2 x seconds)")
    parser.add_argument("--campaign", action="store_true",
                        help="play the maps in one run, each from the travel of the one before, from the first map named (default pro) "
                             "until the menus' map; implies --drive")
    parser.add_argument("--until", metavar="MAP", help="with --campaign, stop when this map starts")
    parser.add_argument("--save-check", type=float, metavar="SECONDS",
                        help="quick-save each map this long after it starts, load it 20 s later and compare the player's state")
    args = parser.parse_args()
    args.drive = args.drive or args.campaign
    if args.drive and not any(arg.startswith("--seconds") for arg in sys.argv[1:]):
        args.seconds = 900
    if args.max_seconds is None:
        args.max_seconds = args.seconds * 2
    args.exe, args.out, args.data = args.exe.resolve(), args.out.resolve(), args.data.resolve()
    if not args.exe.exists():
        sys.exit(f"{args.exe} is missing: build the port first")
    if not (args.data / "Maps").is_dir():
        sys.exit(f"{args.data} has no Maps folder: run tools/setup_env.py or give --data")
    if args.shots is None and args.drive:
        # a driven map ends when it is played, so its frames are taken along the way
        args.shots = ",".join(f"{t:g}" for t in [2] + list(range(45, int(max(args.seconds, args.max_seconds)), 45)))
    elif args.shots is None:
        args.shots = ",".join(f"{t:g}" for t in (2, args.seconds / 2, max(args.seconds - 2, 3)))
    if args.timeout is None:
        args.timeout = (max(args.seconds, args.max_seconds) if args.drive else args.seconds) * 4 + 180
        if args.campaign:
            args.timeout *= 60
    available = {path.stem.lower() for path in (args.data / "Maps").iterdir() if path.suffix.lower() == ".ctm"}
    maps = [name.lower().removesuffix(".ctm") for name in args.maps] or (["pro"] if args.campaign else campaign_maps(args.data / "Maps"))
    unknown = [name for name in maps if name not in available]
    if unknown:
        sys.exit(f"no such map: {', '.join(unknown)}")
    args.out.mkdir(parents=True, exist_ok=True)
    jobs = max(1, min(args.jobs, len(maps)))
    slots = Queue()
    for slot in range(jobs):
        slots.put(slot)
    lock = threading.Lock()
    print(f"{len(maps)} maps, {jobs} at a time, {args.seconds:g} s of game time each, into {args.out}", flush=True)
    if args.campaign:
        print(f"one campaign run from {maps[0]}, into {args.out}", flush=True)
        results = run_campaign(maps[0], args, slots, lock)
        write_reports(results, args)
        good = sum(result["ok"] for result in results)
        print(f"{good} of {len(results)} maps ran. report: {args.out / 'report.md'}, frames: {args.out / 'index.html'}")
        end = (args.until or "entry").lower()
        return 0 if good == len(results) and results and results[-1]["map"] == end else 1
    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(lambda name: run_map(name, args, slots, lock), maps))
    write_reports(results, args)
    good = sum(result["ok"] for result in results)
    print(f"{good} of {len(maps)} ran. report: {args.out / 'report.md'}, frames: {args.out / 'index.html'}")
    return 0 if good == len(maps) else 1


if __name__ == "__main__":
    sys.exit(main())
