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

--listen makes the host a player too (a listen server, as the host menu's default is) with one client by default:
the host runs the client test as well, and fights with --fight. --all-games plays each map with every game type its
entry in the map list offers (SupportedGames), into <map>-<game>. --goal N and --time-limit M give the match a goal and
a time limit, so it ends by itself; the report says whether the server then went on to another map and every client
followed it. --rejoin S has the first client leave S seconds after it starts and join again 8 seconds later. --name
gives the first client its player name. The report compares each client's last scoreboard with the server's.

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


def supported_games(data):
    """Each map's game types as its map list entry offers them (SupportedGames="DM,TD"), by lower-case file name."""
    games = {}
    for path in sorted((data / "System").iterdir()):
        if path.name.lower() != "xmaplist.int":
            continue
        for line in path.read_text(errors="replace").splitlines():
            name = re.search(r'(?i)FileName="?([^",)]+)', line)
            offered = re.search(r'(?i)SupportedGames="([^"]*)"', line)
            if name and offered:
                games[name.group(1).lower()] = [g.strip().lower() for g in offered.group(1).split(",") if g.strip().lower() in GAMES]
    return games


def kills_scored(text):
    """Each player's kills as the game scored them, from the server's score lines: the rises in each player's count, so
    a player who leaves and joins again (and starts again from nothing) keeps what it scored before."""
    last, total = {}, Counter()
    for line in re.findall(r"NT: server scores (.*)", text):
        for name, count in re.findall(r"\[(\S+) team=\S+ score=\S+ kills=(\d+)", line):
            count = int(count)
            if count > last.get(name, 0):
                total[name] += count - last.get(name, 0)
            last[name] = count
    return total


def strip_kills(line):
    """A server score line as a client sees it (the clients are not sent the kills), its players in any order."""
    line = re.sub(r" kills=\d+", "", line).strip().lower()
    return frozenset(re.findall(r"\[[^]]*\]", line)), " ".join(re.findall(r"teams=\S+", line))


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


MAP_LISTS = {"MPGame.DMGame": "MPGame.MapListDeathMatch", "MPGame.TDGame": "MPGame.MapListTeamDeathMatch",
             "MPGame.CTFGame": "MPGame.MapListCaptureTheFlag", "MPGame.ASGame": "MPGame.MapListAssault"}


def set_map_list(system, game, next_map):
    """The server's map cycle for this game type holds one map, so the match's end travels to it. The game's own ini has
    these sections commented out, and an empty list travels to the same map again."""
    ini = system / "Aiwha.ini"
    section = f"[{MAP_LISTS[game]}]"
    text = ini.read_text(errors="replace")
    text = re.sub(rf"(?ms)^\[{re.escape(MAP_LISTS[game])}\]\r?\n.*?(?=^\[|\Z)", "", text)
    text = text.rstrip("\n") + f"\n\n{section}\nMapNum=0\nMaps={next_map}\nMaps={next_map}\n"
    ini.write_text(text)


def next_map_for(name, maps):
    """Another map of the same kind (dm_ or ctf_), the one after this in the list."""
    kind = [m for m in maps if m.split("_")[0] == name.split("_")[0] and m != name]
    later = [m for m in kind if m > name]
    return (later or kind or [name])[0]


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


def run_pair(job, args, slots, lock):
    name, forced = job
    slot = slots.get()
    try:
        root = args.copies
        label = f"{name}-{forced}" if forced and args.all_games else name
        out = args.out / label
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        port = 7900 + 10 * slot
        game = game_for(name, forced or args.game)
        url = f"{name}?Game={game}?GoalScore={args.goal}?TimeLimit={args.time_limit}"
        server_system = make_slot(root / f"server{slot}", args.data)
        local_lan_only(server_system)
        if args.goal or args.time_limit:
            set_map_list(server_system, game, next_map_for(name, args.all_maps))
        server_env = {"AIWHA_SERVERTEST": str(args.seconds + 40), "AIWHA_SERVERTEST_KILLEVERY": str(args.kill_every)}
        if args.fight:
            # no kills by the test: it only brings the players together, and the clients shoot each other
            server_env.update({"AIWHA_SERVERTEST_KILLEVERY": "0", "AIWHA_SERVERTEST_MEETEVERY": str(args.fight)})
        if args.listen:
            # the host plays as well: the client test drives its player, and the server test its game
            server_env.update({"AIWHA_AUTOTEST": str(args.seconds + 30), "AIWHA_AUTOTEST_MODE": "mpclient"})
            if args.fight:
                server_env["AIWHA_MP_FIGHT"] = "1"
            server_args = [f"{url}?Listen?Name=Host", f"PORT={port}", "-windowed"]
        else:
            server_args = [url, "-server", f"PORT={port}"]
        server, server_log = start(args.exe, server_system, root / f"server{slot}-user", server_args, server_env, out / "server.txt")
        time.sleep(6)
        clients = []
        for index in range(1, args.clients + 1):
            system = make_slot(root / f"client{slot}-{index}", args.data)
            local_lan_only(system)
            env = {"AIWHA_AUTOTEST": str(args.seconds + 20), "AIWHA_AUTOTEST_MODE": "mpclient"}
            if args.fight:
                env["AIWHA_MP_FIGHT"] = "1"
            player = args.name if index == 1 and args.name else f"Smoke{index}"
            if index == 1:
                seq = [f"SHOT@{t}" for t in (args.seconds // 2, args.seconds)]
                if args.rejoin:
                    seq += [f"DISCONNECT@{args.rejoin}", f"OPEN 127.0.0.1:{port}?Name={player}@{args.rejoin + 8}"]
                env.update({"AIWHA_DUMP_DIR": str(out), "AIWHA_DUMP_EVERY": "100000000", "AIWHA_EXEC_SEQ": ",".join(seq)})
            clients.append(start(args.exe, system, root / f"client{slot}-{index}-user",
                                 [f"127.0.0.1:{port}?Name={player}", "-windowed"], env, out / f"client{index}.txt"))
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
        players_in_match = args.clients + (1 if args.listen else 0)
        if args.fight:
            # the game's own kills: each player's kills on the server's last score line before the map ended (after a
            # travel the next map's board starts again from nothing)
            scored = kills_scored(server_text.split("ProcessServerTravel:")[0])
            kills = Counter({("the others", name): count for name, count in scored.items() if count})
        sides = {"server": {"end": ended(server_result, server_code, server_hung), **pick(server_result)}}
        joined, in_map, scores, followed, matched, adjusts = [], [], [], [], [], []
        travel = re.search(r"ProcessServerTravel: ([^.?\s]+)", server_text)
        later_map = travel.group(1).lower() if travel else None
        server_scores = [strip_kills(line) for line in re.findall(r"NT: server scores (.*)", server_text)]
        server_scores_before_travel = [strip_kills(line) for line in re.findall(r"NT: server scores (.*)", server_text.split("ProcessServerTravel:")[0])]
        for index, (code, hung) in enumerate(ends, 1):
            text = (out / f"client{index}.txt").read_text(errors="replace")
            parsed = parse_log(text, args.exe, hung)
            sides[f"client{index}"] = {"end": ended(parsed, code, hung), **pick(parsed)}
            player = args.name if index == 1 and args.name else f"Smoke{index}"
            joined.append(f"Join succeeded: {player}" in server_text)
            in_map.append(f"nt: client level {name}" in text.lower())
            if later_map:
                # the client loads the server's next level (a client that left and came back loads the first one twice)
                loads = re.findall(rf"(?i)LoadMap: 127\.0\.0\.1:{port}/(\S+?)[?\s]", text)
                followed.append(len(loads) > (2 if args.rejoin and index == 1 else 1) and loads[-1].lower() == later_map)
            seen = [line.strip() for line in re.findall(r"NT: client scores (.*)", text)]
            scores.append(seen[-1] if seen else "")
            # when the match ended, the client's last scoreboard on the first map is the server's last one: updates still
            # reach it until it travels. in a match still going on, it is one the server had
            lower = text.lower()
            over = lower.find("state=gameended")
            travels = lower.find("browse: ", over) if over >= 0 else -1
            first_map = lower[:travels] if travels >= 0 else lower
            seen_first = [strip_kills(line) for line in re.findall(r"nt: client scores (.*)", first_map)]
            wanted = server_scores_before_travel[-1:] if travels >= 0 else server_scores
            matched.append(bool(seen_first) and seen_first[-1] in wanted)
            counts = [int(n) for n in re.findall(r"NT: client pings own=\S+ adjusts=(\d+)", text)]
            adjusts.append(counts)
        # a map with too few player starts for its players: the game's script logs this when every start is taken
        spawn_failures = Counter(re.findall(r"Couldn't spawn player of type \S+ at (\S+)", server_text))
        pairs = set(kills)
        if args.fight:
            each_way = len({killer for _, killer in pairs}) >= min(players_in_match, 2)
        else:
            each_way = any((killer, victim) in pairs for victim, killer in pairs) or args.clients < 2
        result = {
            "map": name, "label": label, "game": game, "port": port, "joined": all(joined), "in_map": all(in_map),
            "later_map": later_map, "followed": bool(followed) and all(followed), "scoreboard_matched": all(matched),
            "rejoined": server_text.count("Join succeeded: ") > args.clients if args.rejoin else None,
            "adjusts": adjusts, "listen": args.listen,
            "kills": {f"{killer} killed {victim}": count for (victim, killer), count in kills.items()},
            "each_way": each_way, "spawn_failures": dict(spawn_failures), "client_scores": scores, "sides": sides, "frames": convert_frames(out),
            "seconds": round(time.monotonic() - began),
        }
        clean = all(side["end"] == "exited" for side in sides.values())
        result["verdict"] = "played" if result["joined"] and result["in_map"] and each_way and clean else "failed"
        with lock:
            ends_text = " ".join(f"{key}={side['end']}" for key, side in sides.items())
            print(f"{label:24} {result['verdict']:7} joined={result['joined']} in_map={result['in_map']} "
                  f"kills={sum(kills.values())} each_way={each_way} board={result['scoreboard_matched']} "
                  f"next={later_map or '-'} followed={result['followed']} rejoined={result['rejoined']} {ends_text}", flush=True)
        return result
    finally:
        slots.put(slot)


def pick(parsed):
    return {key: parsed[key] for key in ("fatal", "backtrace", "script_warnings", "warnings")}


def write_reports(results, args):
    (args.out / "report.json").write_text(json.dumps(results, indent=1))
    lines = ["# Multiplayer smoke run", "",
             f"{len(results)} runs, {args.seconds} s each, on a {'listen' if args.listen else 'dedicated'} server with "
             f"{args.clients} clients, goal {args.goal}, time limit {args.time_limit} min.", "",
             "| Map | Game | Verdict | Joined | Kills | Scoreboards | Next map | Clients followed | Rejoined | Ends | Script warnings |",
             "|---|---|---|---|---|---|---|---|---|---|---:|"]
    for r in results:
        kills = ", ".join(f"{k}: {v}" for k, v in r["kills"].items()) or "none"
        ends = ", ".join(f"{key} {side['end']}" for key, side in r["sides"].items())
        warnings = sum(sum(side["script_warnings"].values()) for side in r["sides"].values())
        rejoined = "-" if r["rejoined"] is None else ("yes" if r["rejoined"] else "no")
        lines.append(f"| {r['map']} | {r['game'].split('.')[-1]} | {r['verdict']} | {'yes' if r['joined'] else 'no'} | {kills} | "
                     f"{'same' if r['scoreboard_matched'] else 'differ'} | {r['later_map'] or '-'} | "
                     f"{('yes' if r['followed'] else 'no') if r['later_map'] else '-'} | {rejoined} | {ends} | {warnings} |")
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
            lines += ["", f"## {r['label']}", "", f"Scores the clients saw last: {seen}", ""]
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
    parser.add_argument("--all-games", action="store_true", help="every game type each map's entry in the map list offers")
    parser.add_argument("--listen", action="store_true", help="the host plays too (a listen server); one client unless --clients says")
    parser.add_argument("--goal", type=int, default=0, help="the match's goal score (default 0, none)")
    parser.add_argument("--time-limit", type=int, default=0, help="the match's time limit in minutes (default 0, none)")
    parser.add_argument("--rejoin", type=int, default=0, metavar="SECONDS", help="the first client leaves this long after it starts and joins again 8 s later")
    parser.add_argument("--name", help="the first client's player name (default Smoke1)")
    parser.add_argument("--clients", type=int, default=0, help="clients joining each server (default 2, or 1 with --listen: a kill each way needs two players)")
    parser.add_argument("-j", "--jobs", type=int, default=1, help="maps at a time, each a server and its clients (default 1)")
    parser.add_argument("--exe", type=Path, default=REPO / "build" / "src" / "Launch" / "aiwha")
    parser.add_argument("--data", type=Path, default=CACHE / "steam" / "GameData")
    parser.add_argument("--out", type=Path, default=REPO / "build" / "smoke-mp")
    parser.add_argument("--copies", type=Path, default=CACHE / "run-smoke-mp", help="where the run copies go (default ~/.cache/aiwha/run-smoke-mp)")
    args = parser.parse_args()
    args.exe = args.exe.resolve()
    if not args.clients:
        args.clients = 1 if args.listen else 2
    args.all_maps = multiplayer_maps(args.data)
    maps = [name.lower() for name in args.maps] or args.all_maps
    if args.all_games:
        offered = supported_games(args.data)
        jobs = [(name, game) for name in maps for game in offered.get(name, ["ctf" if name.startswith("ctf_") else "dm"])]
    else:
        jobs = [(name, None) for name in maps]
    args.out.mkdir(parents=True, exist_ok=True)
    slots = Queue()
    for slot in range(args.jobs):
        slots.put(slot)
    lock = threading.Lock()
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda job: run_pair(job, args, slots, lock), jobs))
    write_reports(results, args)
    print(f"report: {args.out / 'report.md'}")
    return 0 if all(r["verdict"] == "played" for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
