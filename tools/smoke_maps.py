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

The frames are pictures of the game: look at them, never commit them.
"""

import argparse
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


def parse_log(text, exe, timed_out):
    result = {"loaded": False, "end": None, "left_for": None, "fatal": [], "backtrace": [], "menus": [], "status": [],
              "script_warnings": {}, "warnings": {}, "errors": {}, "refused_writes": {}, "storms": [], "presses": 0}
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
            elif body.startswith("menu ") and body.split()[1] != "none":
                result["menus"].append(body.split()[1])
            elif body.startswith("enter "):
                result["presses"] += 1
            elif body.startswith("status "):
                result["status"].append(fields)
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


def run_map(name, args, slots, lock):
    slot = slots.get()
    try:
        system = make_slot(args.run_root / f"slot{slot}", args.data)
        # the run's own folder for saves and settings, outside the copy and empty, so nothing of an earlier run or
        # of the user's reaches this one
        user = args.run_root / f"user{slot}"
        shutil.rmtree(user, ignore_errors=True)
        user.mkdir(parents=True)
        folder = args.out / name
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        env = dict(os.environ)
        env.update({
            "AIWHA_AUTOTEST": str(args.seconds), "AIWHA_AUTOTEST_MODE": "smoke", "AIWHA_AUTOTEST_SHOTS": args.shots,
            "AIWHA_DUMP_DIR": str(folder), "AIWHA_DUMP_EVERY": "1000000000",
            # the sound runs as it would, into no device
            "ALSOFT_DRIVERS": "null",
        })
        command = [str(args.exe), f"BASEDIR={system}/", f"USERDIR={user}/"] + ([] if name == "entry" else [name + ".ctm"])
        if args.video == "xvfb":
            env["SDL_VIDEO_DRIVER"] = "x11"
            command = ["xvfb-run", "-a", "-s", "-screen 0 1280x960x24"] + command
        else:
            env["SDL_VIDEO_DRIVER"] = "offscreen"
            for key in ("DISPLAY", "WAYLAND_DISPLAY"):
                env.pop(key, None)
        started = time.time()
        timed_out = False
        with open(folder / "log.txt", "wb") as log:
            process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env, cwd=folder,
                                       start_new_session=True, preexec_fn=lambda: os.nice(5))
            try:
                code = process.wait(timeout=args.timeout)
            except subprocess.TimeoutExpired:
                timed_out = True
                os.killpg(process.pid, signal.SIGKILL)
                code = process.wait()
        text = (folder / "log.txt").read_text(errors="replace")
        result = parse_log(text, args.exe, timed_out)
        result.update({"map": name, "exit": code, "timed_out": timed_out, "wall": round(time.time() - started, 1),
                       "frames": convert_frames(folder)})
        if timed_out:
            verdict = "hung" if result["loaded"] else "never loaded"
        elif result["fatal"]:
            verdict = "fatal error"
        elif code < 0 or result["backtrace"]:
            verdict = "crash"
        elif not result["loaded"]:
            verdict = "never loaded"
        elif result["end"] == "left":
            verdict = "left for " + (result["left_for"] or "?")
        elif result["end"] == "done" and code == 0:
            verdict = "ran"
        else:
            verdict = f"stopped (exit {code})"
        result["verdict"] = verdict
        result["ok"] = verdict == "ran" or verdict.startswith("left for")
        with lock:
            last = result["status"][-1] if result["status"] else {}
            print(f"{name:16} {verdict:22} {result['wall']:6.0f}s  script warnings {sum(result['script_warnings'].values()):5}"
                  f"  state {last.get('state', '-')}", flush=True)
        return result
    finally:
        slots.put(slot)


def top(counts, limit):
    items = list(counts.items())
    lines = [f"  - {count}x {text}" for text, count in items[:limit]]
    if len(items) > limit:
        lines.append(f"  - and {len(items) - limit} more kinds, {sum(count for _, count in items[limit:])} lines")
    return lines


def write_reports(results, args):
    (args.out / "report.json").write_text(json.dumps(results, indent=1))
    good = sum(result["ok"] for result in results)
    lines = [f"# Smoke run: {good} of {len(results)} maps ran", "",
             f"{args.seconds:g} s of game time each, video `{args.video}`.", "",
             "| Map | Result | Game s | Wall s | Fps | Script warnings | Storms | Refused writes | Last state | Menus |",
             "|---|---|---:|---:|---:|---:|---:|---:|---|---|"]
    for result in results:
        last = result["status"][-1] if result["status"] else {}
        fps = [float(status["fps"]) for status in result["status"] if "fps" in status]
        lines.append(f"| `{result['map']}` | {result['verdict']} | {last.get('t', '-')} | {result['wall']:.0f} | {min(fps) if fps else 0:.0f} |"
                     f" {sum(result['script_warnings'].values())} | {len(result['storms'])} | {sum(result['refused_writes'].values())} |"
                     f" {last.get('state', '-')} |"
                     f" {', '.join(dict.fromkeys(result['menus'])) or '-'} |")
    for result in results:
        if not (result["fatal"] or result["backtrace"] or result["script_warnings"] or result["warnings"] or result["errors"]
                or result["refused_writes"] or not result["ok"]):
            continue
        lines += ["", f"## {result['map']}: {result['verdict']}", ""]
        if result["status"]:
            lines.append("- last status: " + " ".join(f"{key}={value}" for key, value in result["status"][-1].items()))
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
        detail = [f"fatal: {text}" for text in result["fatal"]] + result["backtrace"][:24] + top(result["script_warnings"], 6)
        if detail:
            page.append("<pre>" + html.escape("\n".join(detail)) + "</pre>")
        if result["frames"]:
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
    parser.add_argument("--timeout", type=float, help="wall time after which a run is killed (default 4 x seconds + 180)")
    parser.add_argument("--video", choices=("offscreen", "xvfb"), default="offscreen",
                        help="offscreen draws on the graphics card with no display; xvfb draws in software under Xvfb, slowly")
    parser.add_argument("--top", type=int, default=12, help="kinds of warning listed per map in report.md")
    args = parser.parse_args()
    args.exe, args.out, args.data = args.exe.resolve(), args.out.resolve(), args.data.resolve()
    if not args.exe.exists():
        sys.exit(f"{args.exe} is missing: build the port first")
    if not (args.data / "Maps").is_dir():
        sys.exit(f"{args.data} has no Maps folder: run tools/setup_env.py or give --data")
    if args.shots is None:
        args.shots = ",".join(f"{t:g}" for t in (2, args.seconds / 2, max(args.seconds - 2, 3)))
    if args.timeout is None:
        args.timeout = args.seconds * 4 + 180
    available = {path.stem.lower() for path in (args.data / "Maps").iterdir() if path.suffix.lower() == ".ctm"}
    maps = [name.lower().removesuffix(".ctm") for name in args.maps] or campaign_maps(args.data / "Maps")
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
    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(lambda name: run_map(name, args, slots, lock), maps))
    write_reports(results, args)
    good = sum(result["ok"] for result in results)
    print(f"{good} of {len(maps)} ran. report: {args.out / 'report.md'}, frames: {args.out / 'index.html'}")
    return 0 if good == len(maps) else 1


if __name__ == "__main__":
    sys.exit(main())
