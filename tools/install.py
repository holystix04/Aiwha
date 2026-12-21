#!/usr/bin/env python3
"""Install Aiwha beside a Steam copy of Star Wars: Republic Commando, remove it again, or check the game's files.

    install.py find                    list the installations of the game that Steam knows
    install.py install [--game DIR]    put the port beside the game and write its ini
    install.py install --port-dir DIR  put it in a folder of its own that links to the game, which may be read-only
    install.py verify [--game DIR]     check that the game's own files are unchanged
    install.py uninstall [--game DIR]  remove what install put there

The port goes into the game's GameData/System folder, next to SWRepublicCommando.exe: the program, what it needs, its
ini (Aiwha.ini, made from the game's System.ini) and a record of what was installed (Aiwha.install.json). Nothing of
the game's is replaced or changed, and a file that this script did not install is never overwritten or removed. The
original game starts as before.

When the game's folder cannot be written to, --port-dir puts the port in a folder of the user's own instead, with links
to the game's files (the game reads its other folders, such as ../Movies, from beside the port's ini).

The files to install are in the folder "game" beside this script. A release has it; from the source tree,
`cmake --install build --prefix DIR` makes DIR with this script and that folder in it.
"""

import argparse
import datetime
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
# windows's embeddable python does not look beside the script for its modules
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import make_port_ini  # noqa: E402

APP_ID = "6000"
# the folder Steam installs the game in, for a library whose app manifest is missing
COMMON_NAME = "Star Wars Republic Commando"
INI = make_port_ini.INI
RECORD = "Aiwha.install.json"
RECORD_FORMAT = 1
DESKTOP_NAME = "aiwha.desktop"
SHORTCUT_NAME = "Aiwha.lnk"
# hashes of the Steam release's files: beside this script in a release, in the source tree otherwise
MANIFEST = next((path for path in (HERE / "data.sha256", HERE.parent / "config" / "data.sha256") if path.is_file()),
                HERE / "data.sha256")
MANIFEST_PREFIX = "steam/"


class InstallError(Exception):
    pass


# --- finding the game ------------------------------------------------------------------------------------------------

def parse_vdf(text):
    """Steam's text format as nested dicts: "key" "value" pairs and "key" { ... } blocks."""
    tokens = []
    at = 0
    while at < len(text):
        char = text[at]
        if char == '"':
            at += 1
            value = []
            while at < len(text) and text[at] != '"':
                if text[at] == "\\" and at + 1 < len(text):
                    at += 1
                    value.append({"n": "\n", "t": "\t"}.get(text[at], text[at]))
                else:
                    value.append(text[at])
                at += 1
            tokens.append(("text", "".join(value)))
            at += 1
        elif char in "{}":
            tokens.append((char, char))
            at += 1
        elif text.startswith("//", at):
            end = text.find("\n", at)
            at = len(text) if end < 0 else end
        elif char.isspace():
            at += 1
        else:
            end = at
            while end < len(text) and not text[end].isspace() and text[end] not in '{}"':
                end += 1
            tokens.append(("text", text[at:end]))
            at = end

    def block(at):
        result = {}
        while at < len(tokens) and tokens[at][0] != "}":
            if tokens[at][0] != "text" or at + 1 >= len(tokens):
                raise ValueError("not a Steam data file")
            key = tokens[at][1]
            if tokens[at + 1][0] == "{":
                value, at = block(at + 2)
                at += 1
            elif tokens[at + 1][0] == "text":
                value = tokens[at + 1][1]
                at += 2
            else:
                raise ValueError("not a Steam data file")
            result[key] = value
        return result, at

    return block(0)[0]


def read_vdf(path):
    try:
        return parse_vdf(path.read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError):
        return {}


def child(folder, name):
    """The entry of a folder with this name in any case, or None."""
    exact = folder / name
    if exact.exists():
        return exact
    try:
        return next((entry for entry in sorted(folder.iterdir()) if entry.name.lower() == name.lower()), None)
    except OSError:
        return None


def system_folder(root):
    """The game's System folder below an installation's root, or None when root is not the game."""
    data = child(root, "GameData")
    system = child(data, "System") if data else None
    if system and system.is_dir() and make_port_ini.find_system_ini(system):
        return system
    return None


def steam_roots(home, env, platform):
    """The folders Steam itself may be installed in, with what kind of Steam each is."""
    roots = []
    if platform == "win32":
        try:
            import winreg
            for hive, key, value in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath"),
                                     (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
                                     (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", "InstallPath")):
                try:
                    with winreg.OpenKey(hive, key) as handle:
                        roots.append((Path(winreg.QueryValueEx(handle, value)[0]), "Steam"))
                except OSError:
                    pass
        except ImportError:
            pass
        for name in ("ProgramFiles(x86)", "ProgramFiles"):
            if env.get(name):
                roots.append((Path(env[name]) / "Steam", "Steam"))
    elif platform == "darwin":
        roots.append((home / "Library" / "Application Support" / "Steam", "Steam"))
    else:
        data = Path(env["XDG_DATA_HOME"]) if env.get("XDG_DATA_HOME", "").startswith("/") else home / ".local" / "share"
        flatpak = home / ".var" / "app" / "com.valvesoftware.Steam"
        snap = home / "snap" / "steam" / "common"
        roots += [
            (home / ".steam" / "root", "Steam"),
            (home / ".steam" / "steam", "Steam"),
            (data / "Steam", "Steam"),
            (home / ".local" / "share" / "Steam", "Steam"),
            (home / ".steam" / "debian-installation", "Steam"),
            (flatpak / "data" / "Steam", "Flatpak Steam"),
            (flatpak / ".local" / "share" / "Steam", "Flatpak Steam"),
            (flatpak / ".steam" / "steam", "Flatpak Steam"),
            (snap / ".local" / "share" / "Steam", "Snap Steam"),
            (snap / ".steam" / "steam", "Snap Steam"),
        ]
    return roots


def steam_libraries(root):
    """A Steam folder's libraries: itself and the ones its libraryfolders.vdf names."""
    libraries = [root]
    for parts in (("steamapps", "libraryfolders.vdf"), ("config", "libraryfolders.vdf")):
        folder = child(root, parts[0])
        listing = child(folder, parts[1]) if folder else None
        if not listing:
            continue
        blocks = [block for block in read_vdf(listing).values() if isinstance(block, dict)]
        for value in blocks[0].values() if blocks else ():
            # now a block with a path in it; once the path itself
            path = value.get("path") if isinstance(value, dict) else value
            if isinstance(path, str) and ("/" in path or "\\" in path):
                libraries.append(Path(path))
    return libraries


class Game:
    def __init__(self, root, system, kind="", proton=False, linked=None):
        self.root = root
        self.system = system
        self.kind = kind
        # installed on Linux through Steam Play, which runs the Windows game with Proton
        self.proton = proton
        # a folder of the port's own with links to this installation of the game
        self.linked = linked

    def describe(self):
        return f"{self.root}" + (f" ({self.kind}{', runs with Proton' if self.proton else ''})" if self.kind else "")


def find_games(home=None, env=None, platform=None):
    """Every installation of the game in Steam's libraries."""
    home = Path.home() if home is None else home
    env = os.environ if env is None else env
    platform = sys.platform if platform is None else platform
    games = []
    seen = set()
    for steam, kind in steam_roots(home, env, platform):
        if not steam.is_dir():
            continue
        for library in steam_libraries(steam):
            apps = child(library, "steamapps") if library.is_dir() else None
            common = child(apps, "common") if apps else None
            if not common:
                continue
            names = []
            manifest = child(apps, f"appmanifest_{APP_ID}.acf")
            if manifest:
                installdir = read_vdf(manifest).get("AppState", {}).get("installdir")
                if isinstance(installdir, str) and installdir:
                    names.append(installdir)
            names.append(COMMON_NAME)
            for name in names:
                root = child(common, name)
                system = system_folder(root) if root and root.is_dir() else None
                if not system:
                    continue
                key = os.path.normcase(os.path.realpath(root))
                if key not in seen:
                    seen.add(key)
                    compat = child(apps, "compatdata")
                    games.append(Game(root, system, kind, bool(compat and (compat / APP_ID).is_dir())))
                break
    return games


def game_at(path):
    """The installation a path names: its root, its GameData folder or its System folder."""
    path = Path(path).expanduser()
    path = path.resolve()
    for root in (path, path.parent, path.parent.parent):
        system = system_folder(root) if root.is_dir() else None
        if system:
            return Game(root, system)
    raise InstallError(f"{path} is not the game: no GameData/System folder with a System.ini in it")


def choose_game(path, home=None, env=None, platform=None):
    if path:
        return game_at(path)
    games = find_games(home, env, platform)
    if not games:
        raise InstallError("No installation of the game was found in Steam's libraries. Install it in Steam, or name its "
                           "folder with --game.")
    if len(games) > 1:
        raise InstallError("More than one installation was found. Name one with --game:\n"
                           + "\n".join(f"  {game.describe()}" for game in games))
    return games[0]


# --- hashes ----------------------------------------------------------------------------------------------------------

def sha256(path):
    digest = hashlib.sha256()
    try:
        with open(path, "rb") as file:
            while True:
                chunk = file.read(1 << 20)
                if not chunk:
                    break
                digest.update(chunk)
    except OSError:
        return "unreadable"
    return digest.hexdigest()


def tree_hashes(root, follow=False):
    """The sha256 of every file below root, by its path with forward slashes. follow goes into linked folders."""
    paths = []
    for folder, _, names in os.walk(root, followlinks=follow):
        for name in names:
            paths.append(Path(folder) / name)
    paths.sort()
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
        return dict(zip((path.relative_to(root).as_posix() for path in paths), pool.map(sha256, paths)))


def release_hashes(manifest):
    """The Steam release's files from config/data.sha256: each path and hash, by the path in lower case."""
    hashes = {}
    try:
        lines = manifest.read_text(encoding="utf-8").splitlines()
    except OSError:
        return hashes
    for line in lines:
        digest, _, name = line.partition("  ")
        if name.startswith(MANIFEST_PREFIX):
            hashes[name[len(MANIFEST_PREFIX):].lower()] = (name[len(MANIFEST_PREFIX):], digest)
    return hashes


# --- the record of an installation -----------------------------------------------------------------------------------

def read_record(game):
    path = game.system / RECORD
    if not path.is_file():
        return None
    try:
        record = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise InstallError(f"{path} cannot be read: {error}")
    if not isinstance(record, dict) or record.get("format") != RECORD_FORMAT or not isinstance(record.get("files"), dict):
        raise InstallError(f"{path} was not written by this version of the installer")
    return record


def own_paths(game, record):
    """The files of the port in an installation, by their path below its root, lower case."""
    system = game.system.relative_to(game.root).as_posix()
    names = list(record["files"]) + [RECORD] if record else []
    return {f"{system}/{name}".lower() for name in names}


def default_user_dir(home=None, env=None, platform=None):
    """Where the port keeps saves and settings when its ini names no folder, as in src/Launch/Src/Launch.cpp."""
    home = Path.home() if home is None else home
    env = os.environ if env is None else env
    platform = sys.platform if platform is None else platform
    if platform == "win32":
        return Path(env["APPDATA"]) / "Aiwha" if env.get("APPDATA") else home / "AppData" / "Roaming" / "Aiwha"
    if platform == "darwin":
        return home / "Library" / "Application Support" / "Aiwha"
    data = env.get("XDG_DATA_HOME", "")
    return (Path(data) if data.startswith("/") else home / ".local" / "share") / "aiwha"


# --- checking the game's files ---------------------------------------------------------------------------------------

class Check:
    """What became of an installation's files, against the Steam release and against the record's snapshot."""

    def __init__(self, game, record, manifest):
        # a port folder's links lead to the game's files, which are checked through them
        now = tree_hashes(game.root, follow=bool(record and record.get("links")))
        release = release_hashes(manifest)
        before = record.get("before", {}) if record else {}
        own = own_paths(game, record)
        self.release_total = len(release)
        self.release_same = 0
        # the game's files that no longer are what they were: these fail the check
        self.changed = []
        self.missing = []
        # differences that were already there when the port was installed
        self.differed_before = []
        # other files that were there before the port, such as the original game's saves
        self.others_same = 0
        self.others_changed = []
        self.others_missing = []
        self.added = []
        # the port's own files
        self.own_changed = []
        self.own_missing = []
        self.have_snapshot = bool(before)

        lower_now = {path.lower(): path for path in now}
        lower_before = {path.lower(): digest for path, digest in before.items()}
        for path, (name, digest) in sorted(release.items()):
            found = lower_now.get(path)
            was = lower_before.get(path)
            if found is None:
                (self.missing if was is not None or not before else self.differed_before).append(name)
            elif now[found] == digest:
                self.release_same += 1
            elif was == now[found]:
                self.differed_before.append(found)
            else:
                self.changed.append(found)
        for path, digest in sorted(before.items()):
            if path.lower() in release or path.lower() in own:
                continue
            if path not in now:
                self.others_missing.append(path)
            elif now[path] != digest:
                self.others_changed.append(path)
            else:
                self.others_same += 1
        for path in sorted(now):
            if path.lower() not in release and path not in before and path.lower() not in own:
                self.added.append(path)
        if record:
            system = game.system.relative_to(game.root).as_posix()
            for name, digest in sorted(record["files"].items()):
                found = lower_now.get(f"{system}/{name}".lower())
                if found is None:
                    self.own_missing.append(name)
                elif now[found] != digest:
                    self.own_changed.append(name)

    def game_unchanged(self):
        return not self.changed and not self.missing

    def others_unchanged(self):
        return not self.others_changed and not self.others_missing

    def report(self, out):
        def listing(title, paths):
            if paths:
                out(f"{title}:")
                for path in paths:
                    out(f"  {path}")

        out(f"{self.release_same} of {self.release_total} files of the Steam release are here and match it.")
        listing("CHANGED files of the game", self.changed)
        listing("MISSING files of the game", self.missing)
        listing("Files of the game that already differed from the Steam release when Aiwha was installed",
                self.differed_before)
        if self.have_snapshot:
            total = self.others_same + len(self.others_changed) + len(self.others_missing)
            if total:
                out(f"{self.others_same} of {total} other files that were here before Aiwha are unchanged.")
            listing("Other files changed since Aiwha was installed (the original game changes its own saves and settings)",
                    self.others_changed)
            listing("Other files removed since Aiwha was installed", self.others_missing)
        listing("Files added since Aiwha was installed" if self.have_snapshot else "Files that are not the Steam release's",
                self.added)
        listing("Aiwha's files changed since they were installed", self.own_changed)
        listing("Aiwha's files that are missing", self.own_missing)


# --- installing ------------------------------------------------------------------------------------------------------

def payload_files(payload):
    """The files to copy into System, by their path below the payload folder."""
    if not payload.is_dir():
        raise InstallError(f"There is nothing to install: {payload} is missing. A release has it beside install.py; from "
                           f"the source tree, `cmake --install build --prefix DIR` makes DIR/install.py with it.")
    files = {}
    for folder, _, names in os.walk(payload):
        for name in names:
            path = Path(folder) / name
            files[path.relative_to(payload).as_posix()] = path
    if not any(name.lower() in ("aiwha", "aiwha.exe") for name in files):
        raise InstallError(f"{payload} has no aiwha program in it")
    for name in (INI, RECORD):
        if any(name.lower() == other.lower() for other in files):
            raise InstallError(f"{payload} must not hold {name}, which the installer writes")
    return files


def in_the_way(system, name, record):
    """Why a file cannot be installed at this path below System, or None when it can."""
    ours = set(record["files"]) | {RECORD} if record else set()
    folders = record.get("folders", []) if record else []
    folder = system
    parts = name.split("/")
    for index, part in enumerate(parts):
        found = child(folder, part)
        if found is None:
            return None
        so_far = "/".join(parts[:index + 1])
        if index < len(parts) - 1:
            if not found.is_dir():
                return f"{found} is a file where the port needs a folder"
            if found.name != part or so_far not in folders:
                return f"{found} is already there and is not Aiwha's"
            folder = found
        elif found.name != part or so_far not in ours:
            return f"{found} is already there and was not installed by Aiwha"
    return None


def desktop_entry(program, folder):
    def quoted(text):
        # the desktop entry rules: quote the argument and escape what a quoted argument may not hold bare
        for char in ("\\", '"', "`", "$"):
            text = text.replace(char, "\\" + char)
        return '"' + text.replace("%", "%%") + '"'

    return ("[Desktop Entry]\n"
            "Type=Application\n"
            "Name=Aiwha\n"
            "GenericName=Star Wars: Republic Commando\n"
            "Comment=Play Star Wars: Republic Commando with the Aiwha port\n"
            f"Exec={quoted(str(program))}\n"
            f"Path={folder}\n"
            "Terminal=false\n"
            "Categories=Game;ActionGame;\n"
            "X-Aiwha=installed by Aiwha's install.py\n")


def start_menu_folder(home, env):
    """The user's own programs folder in the Start menu."""
    roaming = Path(env["APPDATA"]) if env.get("APPDATA") else home / "AppData" / "Roaming"
    return roaming / "Microsoft" / "Windows" / "Start Menu" / "Programs"


def write_shortcut(link, target, folder):
    """Makes a Windows shortcut with Windows's own shell, through PowerShell. OSError says why it could not."""
    # the paths go through the environment, so no quoting of them can go wrong
    script = ("$link = (New-Object -ComObject WScript.Shell).CreateShortcut($env:AIWHA_LINK); "
              "$link.TargetPath = $env:AIWHA_TARGET; $link.WorkingDirectory = $env:AIWHA_FOLDER; "
              "$link.Description = 'Play Star Wars: Republic Commando with the Aiwha port'; $link.Save()")
    env = {**os.environ, "AIWHA_LINK": str(link), "AIWHA_TARGET": str(target), "AIWHA_FOLDER": str(folder)}
    try:
        result = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], env=env,
                                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError) as error:
        raise OSError(f"PowerShell could not be run ({error})")
    if result.returncode != 0 or not link.is_file():
        raise OSError(f"PowerShell did not make it ({(result.stderr or result.stdout).strip() or result.returncode})")


def quoted(path, platform):
    """A path as the host's command line takes it."""
    return f'"{path}"' if platform == "win32" else shlex.quote(str(path))


def launch_option(game, files, platform):
    """What to paste into the original game's launch options in Steam so that Steam starts the port."""
    starter = "aiwha.exe" if platform == "win32" else "aiwha.sh" if "aiwha.sh" in files else "aiwha"
    return f"{quoted(game.system / starter, platform)} -- %command%"


def port_folder(game, port_dir, files, platform):
    """A folder of the port's own for a game whose folder cannot be written to: the Game it will be, and the links
    it needs, as {path below it: what the link leads to}. Nothing is written."""
    port_dir = Path(port_dir).expanduser().resolve()
    real = game.root.resolve()
    if port_dir == real or real in port_dir.parents or port_dir in real.parents:
        raise InstallError(f"Nothing was installed: the port's folder, {port_dir}, must be outside the game's folder, "
                           f"{real}, and not hold it.")
    data = child(real, "GameData")
    system = game.system.resolve()
    target = Game(port_dir, port_dir / "GameData" / "System", f"linked to {real}", game.proton, linked=game)
    record = read_record(target) if target.system.is_dir() else None
    if record is not None:
        if record.get("linked_game") != str(real):
            raise InstallError(f"Nothing was installed: {port_dir} already holds Aiwha for another folder, "
                               f"{record.get('linked_game') or 'the game in it'}.")
    elif port_dir.exists() and (not port_dir.is_dir() or any(port_dir.iterdir())):
        raise InstallError(f"Nothing was installed: {port_dir} is not empty. Name a new or empty folder for the port.")
    # the port's own files take the place of none of the game's
    taken = {name.split("/")[0].lower() for name in files} | {INI.lower(), RECORD.lower()}
    links = {}
    for entry in sorted(real.iterdir()):
        if entry.resolve() != data.resolve():
            links[entry.name] = entry
    for entry in sorted(data.iterdir()):
        if entry.resolve() != system:
            links[f"GameData/{entry.name}"] = entry
    for entry in sorted(system.iterdir()):
        if entry.name.lower() not in taken:
            links[f"GameData/System/{entry.name}"] = entry
    return target, links


def make_links(target, links, record):
    """Makes the links of a port folder that are not there yet. Returns what it made, to take away if it fails."""
    made = []
    try:
        missing = [folder for folder in (target.system, *target.system.parents) if not folder.exists()]
        for folder in reversed(missing):
            folder.mkdir()
            made.append(folder)
        for name, source in links.items():
            path = target.root / name
            if path.is_symlink() and Path(os.readlink(path)) == source:
                continue
            if path.exists() or path.is_symlink():
                if not record or name not in record.get("links", []):
                    raise InstallError(f"Nothing was installed: {path} is already there and is not Aiwha's.")
                path.unlink()
            os.symlink(source, path, target_is_directory=source.is_dir())
            made.append(path)
    except OSError as error:
        remove_links(made)
        raise InstallError(f"Nothing was installed: the links to the game's files could not be made ({error}). On "
                           "Windows, links need Developer Mode turned on in Settings, or a command prompt started as "
                           "administrator.")
    except BaseException:
        remove_links(made)
        raise
    return made


def remove_links(paths):
    """Takes away links and empty folders, the last made first."""
    for path in reversed(paths):
        try:
            if path.is_symlink() or path.is_file():
                path.unlink()
            else:
                path.rmdir()
        except OSError:
            pass


def write_atomically(path, data=None, source=None):
    temp = path.with_name(f".{path.name}.aiwha-tmp")
    if temp.exists() or temp.is_symlink():
        raise InstallError(f"{temp} is in the way. Remove it if an earlier installation left it there.")
    try:
        if source is not None:
            shutil.copyfile(source, temp)
            shutil.copymode(source, temp)
        else:
            temp.write_bytes(data)
        os.replace(temp, path)
    finally:
        if temp.exists():
            temp.unlink()


def install(game, payload, manifest=MANIFEST, user_dir=None, desktop=True, version="", home=None, env=None,
            platform=None, port_dir=None, out=print):
    """Puts the port beside the game, or with port_dir in a folder of its own that links to the game."""
    platform = sys.platform if platform is None else platform
    if port_dir is None:
        # a port folder named as the game is installed again, with links to the game it was made for
        record = read_record(game)
        if record and record.get("linked_game"):
            port_dir, game = game.root, game_at(record["linked_game"])
    if port_dir is None:
        return install_files(game, payload, manifest, user_dir, desktop, version, home, env, platform, out)
    target, links = port_folder(game, port_dir, payload_files(payload), platform)
    record = read_record(target) if target.system.is_dir() else None
    made = make_links(target, links, record)
    try:
        check = install_files(target, payload, manifest, user_dir, desktop, version, home, env, platform, out, links)
    except BaseException:
        remove_links(made)
        raise
    # links of an earlier installation to what the game no longer has
    for name in record.get("links", []) if record else []:
        if name not in links and (target.root / name).is_symlink():
            (target.root / name).unlink()
    return check


def install_files(game, payload, manifest, user_dir, desktop, version, home, env, platform, out, links=None):
    home = Path.home() if home is None else home
    env = os.environ if env is None else env
    files = payload_files(payload)
    record = read_record(game)

    # everything is decided before anything is written
    problems = [problem for problem in (in_the_way(game.system, name, record) for name in list(files) + [INI, RECORD])
                if problem]
    if problems:
        raise InstallError("Nothing was installed, because files that Aiwha did not install are in the way:\n"
                           + "\n".join(f"  {problem}" for problem in problems))
    if not os.access(game.system, os.W_OK):
        program = Path(sys.argv[0]).name or "install.py"
        raise InstallError(
            f"Nothing was installed: you may not write to the game's folder, {game.system}.\n"
            f"Either install the port in a folder of your own, which links to the game's files and leaves the game's "
            f"folder as it is:\n"
            f"  {program} install --game {quoted(game.root, platform)} --port-dir {quoted(Path.home() / 'Games' / 'Aiwha', platform)}\n"
            f"or have someone who may write to the game's folder install it there "
            f"({'an administrator' if platform == 'win32' else 'such as root, with sudo'}). "
            f"Once installed, the port never writes to the game's folder.")
    if user_dir is not None:
        user_dir = Path(user_dir).expanduser().resolve()
        saves = child(game.system.parent, "Save") or game.system.parent / "Save"
        if os.path.normcase(str(user_dir / "Save")) == os.path.normcase(str(saves.resolve())):
            raise InstallError(f"{user_dir} would make the port use the original game's own saves and profiles in "
                               f"{saves}, which it might damage. Name another folder.")
    source = make_port_ini.find_system_ini(game.system)
    try:
        ini = make_port_ini.port_ini(source.read_bytes(), make_port_ini.OVERRIDES.read_text(),
                                     str(user_dir) if user_dir else None, str(source))
    except (OSError, make_port_ini.IniError) as error:
        raise InstallError(f"Nothing was installed: {error}")

    # what is there now, so that it can be shown afterwards that none of it changed
    own = own_paths(game, record)
    before = {path: digest for path, digest in tree_hashes(game.root, follow=bool(links)).items()
              if path.lower() not in own}

    new_record = {
        "format": RECORD_FORMAT,
        "version": version,
        "installed": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "user_dir": str(user_dir) if user_dir else "",
        "files": {},
        "folders": [],
        "outside": {},
        "before": before,
    }
    if links:
        new_record["linked_game"] = str(game.linked.root.resolve())
        new_record["links"] = sorted(links)
    written = []
    made_folders = []
    try:
        for name, path in sorted(files.items()):
            target = game.system / name
            folder = Path(name).parent
            for depth in range(len(folder.parts)):
                part = "/".join(folder.parts[:depth + 1])
                if part not in new_record["folders"]:
                    new_record["folders"].append(part)
                if not (game.system / part).is_dir():
                    (game.system / part).mkdir()
                    made_folders.append(game.system / part)
            existed = target.exists()
            write_atomically(target, source=path)
            if platform != "win32" and (target.name == "aiwha" or target.suffix == ".sh"):
                target.chmod(target.stat().st_mode | 0o111)
            if not existed:
                written.append(target)
            new_record["files"][name] = sha256(target)
        existed = (game.system / INI).exists()
        write_atomically(game.system / INI, data=ini)
        if not existed:
            written.append(game.system / INI)
        new_record["files"][INI] = sha256(game.system / INI)

        entry_note = None
        if desktop and platform == "win32":
            shortcut = start_menu_folder(home, env) / SHORTCUT_NAME
            ours = bool(record) and str(shortcut) in record.get("outside", {})
            if shortcut.exists() and not ours:
                entry_note = f"No Start menu shortcut was made: {shortcut} is already there and is not Aiwha's."
            else:
                # the shell makes it under another name first, so a shortcut that fails halfway is never left there
                temp = shortcut.with_name(f".{shortcut.stem}.aiwha-tmp.lnk")
                try:
                    if temp.exists():
                        raise OSError(f"{temp} is in the way")
                    missing = [folder for folder in (shortcut.parent, *shortcut.parent.parents) if not folder.exists()]
                    for folder in reversed(missing):
                        folder.mkdir()
                        made_folders.append(folder)
                    write_shortcut(temp, game.system / "aiwha.exe", game.system)
                    existed = shortcut.exists()
                    os.replace(temp, shortcut)
                    if not existed:
                        written.append(shortcut)
                    new_record["outside"][str(shortcut)] = sha256(shortcut)
                except OSError as error:
                    entry_note = f"No Start menu shortcut was made: {error}."
                finally:
                    if temp.exists():
                        temp.unlink()
        elif desktop and platform != "darwin":
            data = Path(env["XDG_DATA_HOME"]) if env.get("XDG_DATA_HOME", "").startswith("/") else home / ".local" / "share"
            entry = data / "applications" / DESKTOP_NAME
            ours = bool(record) and str(entry) in record.get("outside", {})
            if entry.exists() and not ours:
                entry_note = f"No desktop entry was written: {entry} is already there and is not Aiwha's."
            else:
                missing = [folder for folder in (entry.parent, *entry.parent.parents) if not folder.exists()]
                for folder in reversed(missing):
                    folder.mkdir()
                    made_folders.append(folder)
                existed = entry.exists()
                write_atomically(entry, data=desktop_entry(game.system / "aiwha", game.system).encode("utf-8"))
                if not existed:
                    written.append(entry)
                new_record["outside"][str(entry)] = sha256(entry)

        write_atomically(game.system / RECORD, data=json.dumps(new_record, indent=1).encode("utf-8"))
    except BaseException:
        # a failed installation leaves nothing new behind
        for path in written:
            try:
                path.unlink()
            except OSError:
                pass
        for folder in reversed(made_folders):
            try:
                folder.rmdir()
            except OSError:
                pass
        raise

    # files of an earlier installation that this one no longer has
    if record:
        for name in record["files"]:
            if name not in new_record["files"] and (game.system / name).is_file():
                (game.system / name).unlink()
        for folder in sorted(record.get("folders", []), reverse=True):
            if folder not in new_record["folders"]:
                try:
                    (game.system / folder).rmdir()
                except OSError:
                    pass
        for path, digest in record.get("outside", {}).items():
            if path not in new_record["outside"] and Path(path).is_file() and sha256(Path(path)) == digest:
                Path(path).unlink()

    check = Check(game, new_record, manifest)
    out(f"Installed Aiwha{' ' + version if version else ''} in {game.system}:")
    for name in sorted(new_record["files"]) + [RECORD]:
        out(f"  {name}")
    if links:
        out(f"With links to the game's files in {game.linked.root}. The game's folder was not written to.")
    for path in new_record["outside"]:
        out(f"{'Start menu shortcut' if platform == 'win32' else 'Desktop entry'}: {path}")
    if entry_note:
        out(entry_note)
    out("")
    if check.game_unchanged() and check.others_unchanged():
        out(f"Checked: all {len(before)} files that were there before are unchanged.")
    check.report(out)
    if check.release_same < check.release_total:
        out("The port is made for the Steam release. A game that differs from it may not work.")
    out("")
    where = user_dir if user_dir else default_user_dir(home, env, platform)
    out(f"The port keeps its saves, profiles and settings in {where}.")
    out("The original game's own, in GameData/Save, are neither read nor written.")
    if game.kind == "Flatpak Steam":
        out("Started from Flatpak Steam it runs inside Steam's sandbox, which has its own data folder and libraries.")
    if game.proton and platform not in ("win32", "darwin"):
        out("Steam runs the original game with Proton here. The port is a Linux program and does not use it.")
    out("")
    out("To start it:")
    out(f"  {game.system / ('aiwha.exe' if platform == 'win32' else 'aiwha')}")
    out("To start it from Steam, open the original game's Properties, and under General set Launch Options to:")
    out(f"  {launch_option(game, new_record['files'], platform)}")
    out("Clear the launch options again to play the original game.")
    out("To remove it:")
    if platform == "win32" and (HERE / "uninstall.cmd").is_file():
        # the release's, which runs this with the python beside it
        out(f"  {quoted(HERE / 'uninstall.cmd', platform)} --game {quoted(game.root, platform)}")
    else:
        out(f"  {Path(sys.argv[0]).name} uninstall --game {quoted(game.root, platform)}")
    return check


def uninstall(game, manifest=MANIFEST, out=print):
    record = read_record(game)
    if record is None:
        raise InstallError(f"Aiwha is not installed in {game.system}: there is no {RECORD}")
    kept = []
    for name in sorted(record["files"]):
        path = game.system / name
        if path.is_file() or path.is_symlink():
            path.unlink()
    for folder in sorted(record.get("folders", []), reverse=True):
        try:
            (game.system / folder).rmdir()
        except OSError:
            kept.append(str(game.system / folder))
    for name, digest in record.get("outside", {}).items():
        path = Path(name)
        if not path.is_file():
            continue
        # a file outside the game's folder goes only while it is still what was written
        if sha256(path) == digest:
            path.unlink()
        else:
            kept.append(name)
    (game.system / RECORD).unlink()
    linked = record.get("linked_game")
    if linked:
        # a folder of the port's own: its links go, and then the folder, if nothing else was put in it
        for name in record.get("links", []):
            if (game.root / name).is_symlink():
                (game.root / name).unlink()
        for folder in (game.system, game.system.parent, game.root):
            try:
                folder.rmdir()
            except OSError:
                kept.append(str(folder))
                break
        out(f"Removed Aiwha and its links to the game's files from {game.root}.")
    else:
        out(f"Removed Aiwha from {game.system}.")
    for name in kept:
        out(f"Left in place, since it has changed since it was installed or holds files that are not Aiwha's: {name}")
    if linked:
        try:
            game = game_at(linked)
        except InstallError:
            out(f"The game is no longer in {linked}, so its files were not checked.")
            return None
    check = Check(game, {"files": {}, "before": record.get("before", {})}, manifest)
    if check.game_unchanged() and check.others_unchanged() and not check.added:
        out("Checked: the game's folder holds exactly the files it held before Aiwha was installed, unchanged.")
    check.report(out)
    out("Saves, profiles and settings made with the port were not removed. They are in "
        f"{record.get('user_dir') or default_user_dir()}.")
    out("If Steam's launch options for the game name aiwha, clear them.")
    return check


def read_version():
    try:
        return (HERE / "VERSION").read_text(encoding="utf-8").strip()
    except OSError:
        return ""


def main(argv=None):
    parser = argparse.ArgumentParser(description="Install Aiwha beside a Steam copy of Star Wars: Republic Commando.")
    commands = parser.add_subparsers(dest="command", required=True)
    game_help = "the game's folder; without it the game is looked for in Steam's libraries"
    commands.add_parser("find", help="list the installations of the game that Steam knows")
    command = commands.add_parser("install", help="put the port beside the game")
    command.add_argument("--game", help=game_help)
    command.add_argument("--user-dir", help="keep the port's saves and settings in this folder instead of the user's "
                                            "data folder")
    command.add_argument("--no-desktop", action="store_true", help="write no desktop entry, or on Windows no Start menu "
                         "shortcut")
    command.add_argument("--port-dir", help="put the port in this folder of your own, with links to the game's files, "
                                            "instead of in the game's folder: for a game folder you may not write to")
    command.add_argument("--payload", type=Path, default=HERE / "game", help=argparse.SUPPRESS)
    command.add_argument("--manifest", type=Path, default=MANIFEST, help=argparse.SUPPRESS)
    command = commands.add_parser("verify", help="check that the game's own files are unchanged")
    command.add_argument("--game", help=game_help)
    command.add_argument("--strict", action="store_true", help="also fail when a file that is not the Steam release's "
                                                               "was changed, removed or added since the port was installed")
    command.add_argument("--manifest", type=Path, default=MANIFEST, help=argparse.SUPPRESS)
    command = commands.add_parser("uninstall", help="remove what install put there")
    command.add_argument("--game", help=game_help)
    command.add_argument("--manifest", type=Path, default=MANIFEST, help=argparse.SUPPRESS)
    args = parser.parse_args(argv)

    try:
        if args.command == "find":
            games = find_games()
            for game in games:
                print(game.describe())
            if not games:
                print("No installation of the game was found in Steam's libraries.")
            return 0 if games else 1
        game = choose_game(args.game)
        if args.command == "install":
            check = install(game, args.payload, args.manifest, args.user_dir, not args.no_desktop, read_version(),
                            port_dir=args.port_dir)
            return 0 if check.game_unchanged() and check.others_unchanged() else 1
        if args.command == "uninstall":
            check = uninstall(game, args.manifest)
            return 0 if check is None or check.game_unchanged() else 1
        record = read_record(game)
        print(f"{game.system}: Aiwha is {'installed' if record else 'not installed'}.")
        check = Check(game, record, args.manifest)
        check.report(print)
        good = check.game_unchanged() and not (args.strict and (not check.others_unchanged() or check.added))
        print("The game's own files are unchanged." if check.game_unchanged() else "The game's own files are NOT unchanged.")
        return 0 if good else 1
    except InstallError as error:
        print(error, file=sys.stderr)
        return 1
    except PermissionError as error:
        # windows keeps the files of a running program. what was done so far is recorded, so running this again goes on.
        print(f"Not finished: {error.filename} cannot be changed. If the game or a server of it is still running, close "
              f"it{' (aiwha.exe in Task Manager)' if sys.platform == 'win32' else ''}. Then run this again.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
