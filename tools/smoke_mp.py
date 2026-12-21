#!/usr/bin/env python3
"""Host each multiplayer map on a dedicated server, join it with two clients, play it, and report what happened.

    tools/smoke_mp.py                        every map the game offers for multiplayer, 60 s each, one at a time
    tools/smoke_mp.py dm_canyon ctf_hangar   only these
    tools/smoke_mp.py --seconds 90 -j 2      two maps at a time: six game processes

The sibling of smoke_maps.py, whose run copies, log reading and frames it uses. Each map gets a dedicated server
(-SERVER) and clients that join it by address: two by default, because a kill each way needs two players and the
game has no bots in multiplayer. Every process starts from its own run copy of the game's System folder
(~/.cache/aiwha/run-smoke-mp/server<N>, client<N>-<M>) with a user folder of its own beside it, emptied before each
run. The servers of maps run at the same time have their own game ports (PORT=7900 + 10 N), and every copy searches
only 127.0.0.1 for LAN games (LanBroadcastAddress), so nothing goes onto the network. The processes draw on SDL's
offscreen video driver and play their sound into no device.

The server runs the port's server test (AIWHA_SERVERTEST, src/Port/Common/PortNetTest.cpp): once two players have
pawns it kills one by the other every few seconds, by turns, so there are kills each way; on capture the flag maps
it also carries the flags. The clients run AIWHA_AUTOTEST_MODE=mpclient, which presses fire to restart a dead player
and Enter in the team menu, and logs what reaches them.

For each map the report gives whether the clients got in, the kills the server counted, the scores the clients saw
last, how each process ended (with a crash's backtrace or a fatal error's message), and the script warnings and
other warnings of every log, grouped and counted. A map is played when both clients got in, there was a kill each
way and every process exited by itself. Everything is written under --out (build/smoke-mp):

    report.md, report.json     the results
    <map>/server.txt           the server's whole log
    <map>/client<M>.txt        each client's whole log
    <map>/*.png                the first client's frames

The frames are pictures of the game: look at them, never commit them.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from queue import Queue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from smoke_maps import CACHE, CAMPAIGN, REPO, convert_frames, make_slot, parse_log  # noqa: E402

GAMES = {"dm": "MPGame.DMGame", "td": "MPGame.TDGame", "ctf": "MPGame.CTFGame", "as": "MPGame.ASGame"}


def multiplayer_maps(data):
    """The maps the game offers for multiplayer: those of its map list (System/XMapList.int, whose Public section
    the host menu's map choice reads through xUtil.GetMapList) with bNetworkOK set and a .ctm file. Other maps in
    Maps, such as 1138 and mpcustom with one player start each, are not offered."""
    system = data / "System"
    listed = []
    for path in sorted(system.iterdir()):
        if path.name.lower() != "xmaplist.int":
            continue
        for line in path.read_text(errors="replace").splitlines():
            entry = re.match(r"(?i)\s*Map\+?=\((.*)\)\s*$", line)
            if not entry:
                continue
            name = re.search(r'(?i)FileName="?([^",)]+)', entry.group(1))
            network = re.search(r"(?i)bNetworkOK=(\d+)", entry.group(1))
            if name and network and int(network.group(1)):
                listed.append(name.group(1).lower())
    files = {path.stem.lower() for path in (data / "Maps").iterdir() if path.suffix.lower() == ".ctm"}
    return sorted(name for name in set(listed) if name in files and not CAMPAIGN.match(name))


def game_for(name, forced):
    if forced:
        return GAMES[forced]
    return GAMES["ctf"] if name.startswith("ctf_") else GAMES["dm"]


def local_lan_only(system):
    """The client's LAN searches go to this machine alone (LanBroadcastAddress), never onto the network."""
    ini = system / "Aiwha.ini"
    text = ini.read_text(errors="replace")
    text = re.sub(r"(?m)^LanBroadcastAddress=.*\r?\n", "", text)
    if "[IpDrv.GameSpyMgr]" in text:
        text = text.replace("[IpDrv.GameSpyMgr]", "[IpDrv.GameSpyMgr]\nLanBroadcastAddress=127.0.0.1", 1)
    else:
        text += "\n[IpDrv.GameSpyMgr]\nLanBroadcastAddress=127.0.0.1\n"
    ini.write_text(text)


def start(exe, system, user, args, env_extra, log_path):
    if user.exists():
        shutil.rmtree(user)
    user.mkdir(parents=True)
    env = dict(os.environ)
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        env.pop(name, None)
    env.update({"SDL_VIDEO_DRIVER": "offscreen", "ALSOFT_DRIVERS": "null"})
    env.update(env_extra)
    log = open(log_path, "w", errors="replace")
    process = subprocess.Popen([str(exe), f"BASEDIR={system}/", f"USERDIR={user}/", *args], cwd=system, env=env,
                               stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    return process, log


def wait(process, deadline):
    try:
        return process.wait(timeout=max(deadline - time.monotonic(), 1)), False
    except subprocess.TimeoutExpired:
        process.kill()
        return process.wait(), True


def ended(result, code, timed_out):
    if timed_out:
        return "hung"
    if result["fatal"]:
        return "fatal error"
    if result["backtrace"] or code < 0:
        return "crash"
    return "exited" if code == 0 else f"exit {code}"


def run_pair(name, args, slots, lock):
    slot = slots.get()
    try:
        root = args.copies
        out = args.out / name
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        port = 7900 + 10 * slot
        game = game_for(name, args.game)
        url = f"{name}?Game={game}?GoalScore=0?TimeLimit=0"
        server_system = make_slot(root / f"server{slot}", args.data)
        local_lan_only(server_system)
        server_env = {"AIWHA_SERVERTEST": str(args.seconds + 40), "AIWHA_SERVERTEST_KILLEVERY": str(args.kill_every)}
        if args.fight:
            # no kills by the test: it only brings the players together, and the clients shoot each other
            server_env.update({"AIWHA_SERVERTEST_KILLEVERY": "0", "AIWHA_SERVERTEST_MEETEVERY": str(args.fight)})
        server, server_log = start(args.exe, server_system, root / f"server{slot}-user", [url, "-server", f"PORT={port}"],
                                   server_env, out / "server.txt")
        time.sleep(6)
        clients = []
        for index in range(1, args.clients + 1):
            system = make_slot(root / f"client{slot}-{index}", args.data)
            local_lan_only(system)
            env = {"AIWHA_AUTOTEST": str(args.seconds + 20), "AIWHA_AUTOTEST_MODE": "mpclient"}
            if args.fight:
                env["AIWHA_MP_FIGHT"] = "1"
            if index == 1:
                shots = ",".join(f"SHOT@{t}" for t in (args.seconds // 2, args.seconds))
                env.update({"AIWHA_DUMP_DIR": str(out), "AIWHA_DUMP_EVERY": "100000000", "AIWHA_EXEC_SEQ": shots})
            clients.append(start(args.exe, system, root / f"client{slot}-{index}-user",
                                 [f"127.0.0.1:{port}?Name=Smoke{index}", "-windowed"], env, out / f"client{index}.txt"))
            time.sleep(2)
        began = time.monotonic()
        deadline = began + args.seconds + 90
        ends = [wait(process, deadline) for process, _ in clients]
        server_code, server_hung = wait(server, deadline + 30)
        server_log.close()
        for _, log in clients:
            log.close()
        server_text = (out / "server.txt").read_text(errors="replace")
        server_result = parse_log(server_text, args.exe, server_hung)
        kills = Counter(re.findall(r"NT: kill (\S+) by (\S+)", server_text))
        if args.fight:
            # the game's own kills: each player's kills on the server's last score line before the map ended
            for line in reversed(re.findall(r"NT: server scores (.*)", server_text)):
                players = re.findall(r"\[(\S+) team=\S+ score=\S+ kills=(\d+)", line)
                if len(players) >= args.clients:
                    kills = Counter({("the others", name): int(count) for name, count in players if int(count)})
                    break
        sides = {"server": {"end": ended(server_result, server_code, server_hung), **pick(server_result)}}
        joined, in_map, scores = [], [], []
        for index, (code, hung) in enumerate(ends, 1):
            text = (out / f"client{index}.txt").read_text(errors="replace")
            parsed = parse_log(text, args.exe, hung)
            sides[f"client{index}"] = {"end": ended(parsed, code, hung), **pick(parsed)}
            joined.append(f"Join succeeded: Smoke{index}" in server_text)
            in_map.append(f"nt: client level {name}" in text.lower())
            seen = re.findall(r"NT: client scores (.*)", text)
            scores.append(seen[-1].strip() if seen else "")
        # a map with too few player starts for its players: the game's script logs this when every start is taken
        spawn_failures = Counter(re.findall(r"Couldn't spawn player of type \S+ at (\S+)", server_text))
        pairs = set(kills)
        if args.fight:
            each_way = len({killer for _, killer in pairs}) >= min(args.clients, 2)
        else:
            each_way = any((killer, victim) in pairs for victim, killer in pairs) or args.clients < 2
        result = {
            "map": name, "game": game, "port": port, "joined": all(joined), "in_map": all(in_map),
            "kills": {f"{killer} killed {victim}": count for (victim, killer), count in kills.items()},
            "each_way": each_way, "spawn_failures": dict(spawn_failures), "client_scores": scores, "sides": sides, "frames": convert_frames(out),
            "seconds": round(time.monotonic() - began),
        }
        clean = all(side["end"] == "exited" for side in sides.values())
        result["verdict"] = "played" if result["joined"] and result["in_map"] and each_way and clean else "failed"
        with lock:
            ends_text = " ".join(f"{key}={side['end']}" for key, side in sides.items())
            print(f"{name:20} {result['verdict']:7} joined={result['joined']} in_map={result['in_map']} "
                  f"kills={sum(kills.values())} each_way={each_way} {ends_text}", flush=True)
        return result
    finally:
        slots.put(slot)


def pick(parsed):
    return {key: parsed[key] for key in ("fatal", "backtrace", "script_warnings", "warnings")}


def write_reports(results, args):
    (args.out / "report.json").write_text(json.dumps(results, indent=1))
    lines = ["# Multiplayer smoke run", "",
             f"{len(results)} maps, {args.seconds} s each, on a dedicated server with {args.clients} clients.", "",
             "| Map | Game | Verdict | Joined | Kills | Ends | Script warnings |", "|---|---|---|---|---|---|---:|"]
    for r in results:
        kills = ", ".join(f"{k}: {v}" for k, v in r["kills"].items()) or "none"
        ends = ", ".join(f"{key} {side['end']}" for key, side in r["sides"].items())
        warnings = sum(sum(side["script_warnings"].values()) for side in r["sides"].values())
        lines.append(f"| {r['map']} | {r['game'].split('.')[-1]} | {r['verdict']} | {'yes' if r['joined'] else 'no'} | {kills} | "
                     f"{ends} | {warnings} |")
    kinds = Counter()
    for r in results:
        for key, side in r["sides"].items():
            for warning in side["script_warnings"]:
                kinds[f"{'server' if key == 'server' else 'client'}: {warning}"] += 1
    lines += ["", "## Kinds of script warnings", "", "How many processes each kind came up in.", ""]
    lines += [f"- {count}: `{key}`" for key, count in kinds.most_common()] or ["- none"]
    for r in results:
        problems = []
        for key, side in r["sides"].items():
            problems += [f"- {key} fatal: `{message}`" for message in side["fatal"]]
            if side["backtrace"]:
                problems.append(f"- {key} crash:")
                problems += [f"    - `{frame}`" for frame in side["backtrace"][:12]]
            problems += [f"- {key} warning ({count}): `{text}`" for text, count in list(side["warnings"].items())[:8]]
        if problems or r["verdict"] != "played":
            seen = "; ".join(f"client{i} `{s or 'nothing'}`" for i, s in enumerate(r["client_scores"], 1))
            lines += ["", f"## {r['map']}", "", f"Scores the clients saw last: {seen}", ""]
            if r["spawn_failures"]:
                starts = ", ".join(f"{start} ({count} times)" for start, count in r["spawn_failures"].items())
                lines += [f"The server could not spawn a player at {starts}: the map has too few free player starts.", ""]
            lines += problems
    (args.out / "report.md").write_text("\n".join(lines) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("maps", nargs="*", help="maps to run (default: every multiplayer map)")
    parser.add_argument("--seconds", type=int, default=60, help="how long each pair plays (default 60)")
    parser.add_argument("--kill-every", type=float, default=6.0, help="seconds between the server test's kills (default 6)")
    parser.add_argument("--fight", type=float, nargs="?", const=10.0, default=0.0, metavar="SECONDS",
                        help="no kills by the server test: it brings two players together every SECONDS (default 10) and "
                             "the clients shoot each other (AIWHA_MP_FIGHT), so the kills are the game's own")
    parser.add_argument("--game", choices=sorted(GAMES), help="one game type for every map (default: CTF on ctf_ maps, else DM)")
    parser.add_argument("--clients", type=int, default=2, help="clients joining each server (default 2: a kill each way needs two players)")
    parser.add_argument("-j", "--jobs", type=int, default=1, help="maps at a time, each a server and its clients (default 1)")
    parser.add_argument("--exe", type=Path, default=REPO / "build" / "src" / "Launch" / "aiwha")
    parser.add_argument("--data", type=Path, default=CACHE / "steam" / "GameData")
    parser.add_argument("--out", type=Path, default=REPO / "build" / "smoke-mp")
    parser.add_argument("--copies", type=Path, default=CACHE / "run-smoke-mp", help="where the run copies go (default ~/.cache/aiwha/run-smoke-mp)")
    args = parser.parse_args()
    args.exe = args.exe.resolve()
    maps = [name.lower() for name in args.maps] or multiplayer_maps(args.data)
    args.out.mkdir(parents=True, exist_ok=True)
    slots = Queue()
    for slot in range(args.jobs):
        slots.put(slot)
    lock = threading.Lock()
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda name: run_pair(name, args, slots, lock), maps))
    write_reports(results, args)
    print(f"report: {args.out / 'report.md'}")
    return 0 if all(r["verdict"] == "played" for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
