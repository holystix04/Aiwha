#!/usr/bin/env python3
"""Tests of tools/install.py and tools/make_port_ini.py on made-up installations. No game files are needed."""

import hashlib
import io
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path, PurePosixPath
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import install  # noqa: E402
import make_port_ini  # noqa: E402

# what the port's ini is made from: the keys and sections the port replaces, with the game's line endings
SYSTEM_INI = (b"[Engine.Engine]\r\n"
              b"RenderDevice=D3DDrv.D3DRenderDevice\r\n"
              b";RenderDevice=Engine.NullRenderDevice\r\n"
              b"ViewportManager=WinDrv.WindowsClient\r\n"
              b"AudioDevice=ALAudio.ALAudioSubsystem\r\n"
              b"\r\n"
              b"[WinDrv.WindowsClient]\r\n"
              b"Brightness=0.5\r\n"
              b"\r\n"
              b"[Karma]\r\n"
              b"ME_MAX_TIMESTEP=0.1\r\n"
              b"ME_DO_DOUBLETICK_TIMESTEP=0.05\r\n"
              b"\r\n"
              b"[Core.System]\r\n"
              b"SavePath=../Save\r\n")
ORIGINALS = {
    "LaunchRC.exe": b"launcher",
    "GameData/System/system.ini": SYSTEM_INI,
    "GameData/System/SWRepublicCommando.exe": b"the original game",
    "GameData/System/Core.u": b"core package",
    "GameData/Maps/GEO_01A.ctm": b"a map",
}
SAVES = {
    "GameData/Save/System.ini": b"[WinDrv.WindowsClient]\r\nBrightness=0.7\r\n",
    "GameData/Save/Profile_Delta/User.ini": b"[Engine.Input]\r\nW=MoveForward\r\n",
    "GameData/Save/Delta/Delta.cts": b"a saved game",
}


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def tree(root):
    """Every file and folder below root with its bytes, to compare two states of a folder."""
    return {path.relative_to(root).as_posix(): path.read_bytes() if path.is_file() else None for path in root.rglob("*")}


def vdf_text(text):
    return str(text).replace("\\", "\\\\")


class Sandbox(unittest.TestCase):
    """A made-up home folder, a made-up installation of the game, and the files of a release to install."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.top = Path(self.temp.name).resolve()
        self.home = self.top / "home"
        self.home.mkdir()
        self.env = {}
        self.root = self.top / "library" / "steamapps" / "common" / "Star Wars Republic Commando"
        for name, data in {**ORIGINALS, **SAVES}.items():
            write(self.root / name, data)
        self.payload = self.top / "release" / "game"
        write(self.payload / "aiwha", b"the port")
        write(self.payload / "aiwha.sh", b"#!/bin/sh\n")
        self.manifest = self.top / "data.sha256"
        self.manifest.write_text("".join(f"{hashlib.sha256(data).hexdigest()}  steam/{name}\n" for name, data in ORIGINALS.items())
                                 + f"{'0' * 64}  xbox/default.xbe\n")
        self.game = install.game_at(self.root)
        self.output = []

    def install(self, **options):
        options.setdefault("platform", "linux")
        return install.install(self.game, self.payload, self.manifest, home=self.home, env=self.env, out=self.output.append,
                               **options)

    def uninstall(self):
        return install.uninstall(self.game, self.manifest, out=self.output.append)

    def check(self):
        return install.Check(self.game, install.read_record(self.game), self.manifest)

    @property
    def system(self):
        return self.root / "GameData" / "System"

    @property
    def entry(self):
        return self.home / ".local" / "share" / "applications" / "aiwha.desktop"


class FindingTheGame(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.top = Path(self.temp.name).resolve()
        self.home = self.top / "home"

    def add_game(self, library, folder="Star Wars Republic Commando", manifest=True, proton=False):
        root = library / "steamapps" / "common" / folder
        write(root / "GameData" / "System" / "System.ini", SYSTEM_INI)
        if manifest:
            write(library / "steamapps" / "appmanifest_6000.acf",
                  f'"AppState"\n{{\n\t"appid"\t\t"6000"\n\t"installdir"\t\t"{folder}"\n}}\n'.encode())
        if proton:
            (library / "steamapps" / "compatdata" / "6000" / "pfx").mkdir(parents=True)
        return root

    def find(self, platform="linux", env=None):
        return install.find_games(self.home, env or {}, platform)

    def test_steam_data_format(self):
        data = install.parse_vdf('"libraryfolders"\n{\n\t// a comment\n\t"0"\n\t{\n\t\t"path"\t\t"D:\\\\Steam Library"\n'
                                 '\t\t"apps"\n\t\t{\n\t\t\t"6000"\t\t"123"\n\t\t}\n\t}\n\t"quoted"\t\t"a \\"b\\""\n}\n')
        self.assertEqual(data["libraryfolders"]["0"]["path"], "D:\\Steam Library")
        self.assertEqual(data["libraryfolders"]["0"]["apps"], {"6000": "123"})
        self.assertEqual(data["libraryfolders"]["quoted"], 'a "b"')
        self.assertRaises(ValueError, install.parse_vdf, '"a" { "b" }')

    def test_game_in_steams_own_library(self):
        root = self.add_game(self.home / ".local" / "share" / "Steam")
        games = self.find()
        self.assertEqual([game.root for game in games], [root])
        self.assertEqual(games[0].system, root / "GameData" / "System")
        self.assertEqual(games[0].kind, "Steam")
        self.assertFalse(games[0].proton)

    def test_game_in_another_library(self):
        steam = self.home / ".local" / "share" / "Steam"
        library = self.top / "big disk" / "SteamLibrary"
        root = self.add_game(library, folder="Republic Commando", proton=True)
        write(steam / "steamapps" / "libraryfolders.vdf",
              f'"libraryfolders"\n{{\n\t"0"\n\t{{\n\t\t"path"\t\t"{vdf_text(steam)}"\n\t}}\n'
              f'\t"1"\n\t{{\n\t\t"path"\t\t"{vdf_text(library)}"\n\t\t"apps"\n\t\t{{\n\t\t\t"6000"\t\t"1"\n\t\t}}\n\t}}\n}}\n'.encode())
        games = self.find()
        self.assertEqual([game.root for game in games], [root])
        self.assertTrue(games[0].proton)
        self.assertIn("Proton", games[0].describe())

    def test_old_library_list(self):
        steam = self.home / ".steam" / "steam"
        library = self.top / "library"
        root = self.add_game(library)
        write(steam / "steamapps" / "libraryfolders.vdf",
              f'"LibraryFolders"\n{{\n\t"TimeNextStatsReport"\t\t"1"\n\t"1"\t\t"{vdf_text(library)}"\n}}\n'.encode())
        self.assertEqual([game.root for game in self.find()], [root])

    def test_flatpak_and_snap(self):
        flatpak = self.add_game(self.home / ".var" / "app" / "com.valvesoftware.Steam" / "data" / "Steam")
        snap = self.add_game(self.home / "snap" / "steam" / "common" / ".local" / "share" / "Steam")
        games = self.find()
        self.assertEqual({game.root: game.kind for game in games}, {flatpak: "Flatpak Steam", snap: "Snap Steam"})
        self.assertRaisesRegex(install.InstallError, "More than one", install.choose_game, None, self.home, {}, "linux")

    def test_library_without_its_manifest(self):
        root = self.add_game(self.home / ".local" / "share" / "Steam", manifest=False)
        self.assertEqual([game.root for game in self.find()], [root])

    def test_one_library_reached_twice(self):
        steam = self.home / ".local" / "share" / "Steam"
        self.add_game(steam)
        try:
            (self.home / ".steam").mkdir()
            os.symlink(steam, self.home / ".steam" / "steam", target_is_directory=True)
        except OSError:
            self.skipTest("no links on this host")
        self.assertEqual(len(self.find()), 1)

    def test_other_folders_are_not_the_game(self):
        steam = self.home / ".local" / "share" / "Steam"
        write(steam / "steamapps" / "common" / "Star Wars Republic Commando" / "GameData" / "System" / "readme.txt", b"")
        write(steam / "steamapps" / "appmanifest_6000.acf", b'"AppState"\n{\n\t"installdir"\t\t"Star Wars Republic Commando"\n}\n')
        write(steam / "steamapps" / "libraryfolders.vdf", b"not steam's format {{{")
        self.assertEqual(self.find(), [])
        self.assertRaisesRegex(install.InstallError, "No installation", install.choose_game, None, self.home, {}, "linux")

    def test_windows_program_folder(self):
        root = self.add_game(self.top / "Program Files (x86)" / "Steam")
        games = self.find("win32", {"ProgramFiles(x86)": str(self.top / "Program Files (x86)")})
        self.assertIn(root, [game.root for game in games])

    def test_named_folder(self):
        root = self.add_game(self.top / "library")
        for path in (root, root / "GameData", root / "GameData" / "System"):
            self.assertEqual(install.game_at(path).root, root)
        self.assertRaises(install.InstallError, install.game_at, self.top)

    def test_user_folder(self):
        home = Path("/home/delta")
        self.assertEqual(install.default_user_dir(home, {}, "linux"), home / ".local" / "share" / "aiwha")
        self.assertEqual(install.default_user_dir(home, {"XDG_DATA_HOME": "/data"}, "linux"), Path("/data") / "aiwha")
        self.assertEqual(install.default_user_dir(home, {"XDG_DATA_HOME": "relative"}, "linux"), home / ".local" / "share" / "aiwha")
        self.assertEqual(install.default_user_dir(home, {"APPDATA": "C:\\Users\\delta\\AppData\\Roaming"}, "win32"),
                         Path("C:\\Users\\delta\\AppData\\Roaming") / "Aiwha")


class Installing(Sandbox):
    def test_install(self):
        before = tree(self.root)
        check = self.install(version="1.0")
        after = tree(self.root)
        added = {"GameData/System/aiwha", "GameData/System/aiwha.sh", "GameData/System/Aiwha.ini", "GameData/System/Aiwha.install.json"}
        self.assertEqual(set(after) - set(before), added)
        self.assertEqual({name: data for name, data in after.items() if name not in added}, before)
        self.assertEqual(after["GameData/System/aiwha"], b"the port")
        ini = after["GameData/System/Aiwha.ini"]
        self.assertIn(b"RenderDevice=PortDrv.PortRenderDevice\r\n", ini)
        self.assertIn(b"ViewportManager=PortDrv.PortClient\r\n", ini)
        self.assertIn(b"[PortDrv.PortClient]\r\nBrightness=0.5\r\n", ini)
        self.assertNotIn(b"[Aiwha]", ini)
        self.assertTrue(check.game_unchanged() and check.others_unchanged())
        self.assertEqual((check.release_same, check.release_total, check.others_same), (len(ORIGINALS), len(ORIGINALS), len(SAVES)))
        self.assertEqual(check.added + check.own_changed + check.own_missing, [])
        record = install.read_record(self.game)
        self.assertEqual(record["version"], "1.0")
        self.assertEqual(set(record["files"]), {"aiwha", "aiwha.sh", "Aiwha.ini"})
        self.assertEqual(set(record["before"]), set(ORIGINALS) | set(SAVES))
        text = "\n".join(self.output)
        self.assertIn("aiwha.sh' -- %command%", text)
        self.assertIn(str(self.home / ".local" / "share" / "aiwha"), text)
        if os.name == "posix":
            self.assertTrue(os.access(self.system / "aiwha", os.X_OK) and os.access(self.system / "aiwha.sh", os.X_OK))

    def test_notes_for_steam_play_and_flatpak(self):
        self.game.proton = True
        self.game.kind = "Flatpak Steam"
        self.install()
        text = "\n".join(self.output)
        self.assertIn("Proton", text)
        self.assertIn("sandbox", text)

    def test_desktop_entry(self):
        self.install()
        text = self.entry.read_text()
        program = str(self.system / "aiwha").replace("\\", "\\\\")
        self.assertIn(f'Exec="{program}"\n', text)
        self.assertIn(f"Path={self.system}\n", text)
        self.assertEqual(list(install.read_record(self.game)["outside"]), [str(self.entry)])
        self.uninstall()
        self.assertFalse(self.entry.exists())

    def test_desktop_entry_is_optional(self):
        self.install(desktop=False)
        self.assertFalse(self.entry.exists())
        self.fake_shortcut()
        self.install(platform="win32")
        self.assertFalse(self.entry.exists())
        self.assertIn(f'"{self.system / "aiwha.exe"}" -- %command%', "\n".join(self.output))

    def test_desktop_entry_of_someone_else_stays(self):
        write(self.entry, b"[Desktop Entry]\nName=Mine\n")
        self.install()
        self.assertEqual(self.entry.read_bytes(), b"[Desktop Entry]\nName=Mine\n")
        self.assertIn("No desktop entry was written", "\n".join(self.output))
        self.uninstall()
        self.assertEqual(self.entry.read_bytes(), b"[Desktop Entry]\nName=Mine\n")

    def test_changed_desktop_entry_stays(self):
        self.install()
        self.entry.write_text(self.entry.read_text() + "Icon=mine\n")
        self.uninstall()
        self.assertTrue(self.entry.exists())
        self.assertIn("Left in place", "\n".join(self.output))

    def fake_shortcut(self, fail=None):
        """install.write_shortcut without Windows: the shortcut is a file naming its target, or it fails."""
        def write(link, target, folder):
            if fail:
                raise OSError(fail)
            link.write_text(f"{target}|{folder}")
        original = install.write_shortcut
        install.write_shortcut = write
        self.addCleanup(setattr, install, "write_shortcut", original)

    @property
    def shortcut(self):
        return self.home / "AppData" / "Roaming" / "Microsoft" / "Windows" / "Start Menu" / "Programs" / "Aiwha.lnk"

    def test_start_menu_shortcut(self):
        self.fake_shortcut()
        self.install(platform="win32")
        self.assertEqual(self.shortcut.read_text(), f"{self.system / 'aiwha.exe'}|{self.system}")
        self.assertEqual(list(install.read_record(self.game)["outside"]), [str(self.shortcut)])
        self.assertFalse(self.entry.exists())
        self.assertEqual([path.name for path in self.shortcut.parent.iterdir()], ["Aiwha.lnk"])
        self.uninstall()
        self.assertFalse(self.shortcut.exists())

    def test_start_menu_folder_from_the_environment(self):
        self.fake_shortcut()
        self.env["APPDATA"] = str(self.top / "roaming")
        self.install(platform="win32")
        self.assertTrue((self.top / "roaming" / "Microsoft" / "Windows" / "Start Menu" / "Programs" / "Aiwha.lnk").is_file())

    def test_start_menu_shortcut_is_optional(self):
        self.fake_shortcut()
        self.install(platform="win32", desktop=False)
        self.assertFalse(self.shortcut.exists())

    def test_failed_shortcut_still_installs(self):
        self.fake_shortcut(fail="PowerShell could not be run")
        self.install(platform="win32")
        self.assertFalse(self.shortcut.exists())
        self.assertTrue((self.system / "aiwha").is_file())
        self.assertIn("No Start menu shortcut was made: PowerShell could not be run.", "\n".join(self.output))
        self.assertEqual(install.read_record(self.game)["outside"], {})

    def test_start_menu_shortcut_of_someone_else_stays(self):
        self.fake_shortcut()
        write(self.shortcut, b"theirs")
        self.install(platform="win32")
        self.assertEqual(self.shortcut.read_bytes(), b"theirs")
        self.assertIn("No Start menu shortcut was made", "\n".join(self.output))
        self.uninstall()
        self.assertEqual(self.shortcut.read_bytes(), b"theirs")

    @unittest.skipUnless(sys.platform == "win32", "makes a real shortcut with Windows's shell")
    def test_real_shortcut(self):
        import subprocess
        link = self.top / "Aiwha shortcut é.lnk"
        install.write_shortcut(link, self.system / "aiwha.exe", self.system)
        script = "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:AIWHA_LINK); $s.TargetPath; $s.WorkingDirectory"
        result = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], capture_output=True,
                                text=True, env={**os.environ, "AIWHA_LINK": str(link)}, check=True)
        self.assertEqual(result.stdout.split("\n")[:2], [str(self.system / "aiwha.exe"), str(self.system)])

    def test_desktop_entry_quoting(self):
        # a desktop entry is a Linux file: its paths are spelled the same whatever host the test runs on
        text = install.desktop_entry(PurePosixPath('/games/50% "off" $HOME/aiwha'), PurePosixPath("/games"))
        self.assertIn('Exec="/games/50%% \\"off\\" \\$HOME/aiwha"\n', text)

    def test_refuses_files_it_did_not_install(self):
        for name in ("aiwha", "AIWHA", "Aiwha.ini", "aiwha.INI", "Aiwha.install.json"):
            with self.subTest(name=name):
                if name == "Aiwha.install.json":
                    write(self.system / name, b"{}")
                else:
                    write(self.system / name, b"someone else's")
                before = tree(self.top)
                self.assertRaises(install.InstallError, self.install)
                self.assertEqual(tree(self.top), before)
                (self.system / name).unlink()

    def test_refuses_to_write_over_a_temporary_file(self):
        write(self.system / ".Aiwha.ini.aiwha-tmp", b"someone else's")
        before = tree(self.top)
        self.assertRaisesRegex(install.InstallError, "in the way", self.install)
        self.assertEqual(tree(self.top), before)

    def test_refuses_a_folder_in_the_way(self):
        write(self.payload / "lib" / "libopenal.so.1", b"a library")
        write(self.system / "lib" / "theirs.txt", b"someone else's")
        before = tree(self.top)
        self.assertRaisesRegex(install.InstallError, "in the way", self.install)
        self.assertEqual(tree(self.top), before)

    def test_installs_again_over_its_own_files(self):
        write(self.payload / "lib" / "libopenal.so.1", b"a library")
        self.install()
        self.assertTrue((self.system / "lib" / "libopenal.so.1").is_file())
        # the next version has other files
        (self.payload / "lib" / "libopenal.so.1").unlink()
        (self.payload / "lib").rmdir()
        (self.payload / "aiwha.sh").unlink()
        write(self.payload / "aiwha", b"the port, improved")
        check = self.install()
        self.assertEqual((self.system / "aiwha").read_bytes(), b"the port, improved")
        self.assertFalse((self.system / "aiwha.sh").exists() or (self.system / "lib").exists())
        self.assertTrue(check.game_unchanged() and check.others_unchanged())
        self.assertEqual(set(install.read_record(self.game)["before"]), set(ORIGINALS) | set(SAVES))
        self.assertIn("aiwha' -- %command%", "\n".join(self.output))

    def test_uninstall_leaves_what_was_there(self):
        before = tree(self.root)
        write(self.payload / "lib" / "libopenal.so.1", b"a library")
        self.install()
        check = self.uninstall()
        self.assertEqual(tree(self.root), before)
        self.assertTrue(check.game_unchanged() and check.others_unchanged())
        self.assertIn("exactly the files it held before", "\n".join(self.output))
        self.assertRaisesRegex(install.InstallError, "not installed", self.uninstall)

    def test_the_game_is_running(self):
        before = tree(self.root)
        self.install()
        unlink = Path.unlink

        def locked(path, *args, **kwargs):
            if path.name == "aiwha":
                raise PermissionError(13, "in use", str(path))
            unlink(path, *args, **kwargs)

        errors = io.StringIO()
        with mock.patch.object(Path, "unlink", locked), redirect_stderr(errors), redirect_stdout(io.StringIO()):
            self.assertEqual(install.main(["uninstall", "--game", str(self.root), "--manifest", str(self.manifest)]), 1)
        self.assertIn("still running", errors.getvalue())
        # once it is closed, uninstalling again finishes
        self.uninstall()
        self.assertEqual(tree(self.root), before)

    def test_uninstall_keeps_files_added_by_others(self):
        self.install()
        write(self.system / "PlayerNotes.txt", b"mine")
        write(self.root / "GameData" / "Save" / "Profile_New" / "User.ini", b"new")
        self.uninstall()
        self.assertEqual((self.system / "PlayerNotes.txt").read_bytes(), b"mine")
        self.assertTrue((self.root / "GameData" / "Save" / "Profile_New" / "User.ini").is_file())
        self.assertFalse((self.system / "aiwha").exists())

    def test_needs_the_pc_version(self):
        write(self.system / "system.ini", SYSTEM_INI.replace(b"WinDrv.WindowsClient", b"XboxDrv.XboxClient"))
        before = tree(self.top)
        self.assertRaisesRegex(install.InstallError, "Xbox", self.install)
        self.assertEqual(tree(self.top), before)

    def test_needs_files_to_install(self):
        (self.payload / "aiwha").unlink()
        self.assertRaisesRegex(install.InstallError, "no aiwha program", self.install)
        self.payload = self.top / "missing"
        self.assertRaisesRegex(install.InstallError, "nothing to install", self.install)

    def test_user_folder_in_the_ini(self):
        folder = self.top / "my saves"
        self.install(user_dir=folder)
        self.assertTrue((self.system / "Aiwha.ini").read_bytes().endswith(f"\r\n[Aiwha]\r\nUserDir={folder}\r\n".encode()))
        self.assertIn(str(folder), "\n".join(self.output))
        self.assertEqual(install.read_record(self.game)["user_dir"], str(folder))

    def test_refuses_the_original_games_saves(self):
        before = tree(self.top)
        self.assertRaisesRegex(install.InstallError, "original game's own saves", self.install, user_dir=self.root / "GameData")
        self.assertEqual(tree(self.top), before)

    @unittest.skipUnless(os.name == "posix" and os.geteuid() != 0, "needs a host with file permissions")
    def test_read_only_installation(self):
        before = tree(self.top)
        os.chmod(self.system, 0o555)
        self.addCleanup(os.chmod, self.system, 0o755)
        self.assertRaisesRegex(install.InstallError, "may not write to the game's folder(.|\n)*--port-dir", self.install)
        self.assertEqual(tree(self.top), before)

    def read_only_game(self):
        for folder in sorted({path.parent for path in self.root.rglob("*")} | {self.root}, reverse=True):
            os.chmod(folder, 0o555)
            self.addCleanup(os.chmod, folder, 0o755)

    @unittest.skipUnless(os.name == "posix", "needs links")
    def test_port_folder(self):
        write(self.payload / "aiwha-lib" / "libSDL3.so.0", b"a library")
        if os.geteuid() != 0:
            self.read_only_game()
        before = tree(self.root)
        port = self.top / "my games" / "Aiwha"
        check = self.install(port_dir=port)
        self.assertEqual(tree(self.root), before)
        self.assertTrue(check.game_unchanged() and check.others_unchanged())
        self.assertEqual(check.release_same, len(ORIGINALS))
        system = port / "GameData" / "System"
        self.assertEqual((system / "aiwha").read_bytes(), b"the port")
        self.assertEqual((system / "aiwha-lib" / "libSDL3.so.0").read_bytes(), b"a library")
        self.assertTrue((system / "Aiwha.ini").is_file() and not (system / "Aiwha.ini").is_symlink())
        # the game's files are reached through links, as the port reads them: System's one by one, the rest by folder
        for name in ("LaunchRC.exe", "GameData/Maps", "GameData/Save", "GameData/System/Core.u",
                     "GameData/System/system.ini"):
            self.assertTrue((port / name).is_symlink(), name)
            self.assertEqual(os.readlink(port / name), str(self.root / name))
        self.assertFalse((port / "GameData" / "System").is_symlink())
        self.assertIn(str(system / "aiwha"), self.entry.read_text())
        text = "\n".join(self.output)
        self.assertIn("The game's folder was not written to", text)
        self.assertIn(f"{install.quoted(system / 'aiwha.sh', 'linux')} -- %command%", text)

        # named as the game, the port folder is installed again and checked against the game
        game = install.game_at(port)
        self.assertEqual(install.read_record(game)["linked_game"], str(self.root))
        write(self.payload / "aiwha", b"the port, newer")
        install.install(game, self.payload, self.manifest, home=self.home, env=self.env, platform="linux",
                        out=self.output.append)
        self.assertEqual((system / "aiwha").read_bytes(), b"the port, newer")
        self.assertTrue(install.Check(game, install.read_record(game), self.manifest).game_unchanged())

        check = install.uninstall(game, self.manifest, out=self.output.append)
        self.assertFalse(port.exists())
        self.assertTrue((self.top / "my games").is_dir())
        self.assertFalse(self.entry.exists())
        self.assertTrue(check.game_unchanged())
        self.assertEqual(tree(self.root), before)

    @unittest.skipUnless(os.name == "posix", "needs links")
    def test_port_folder_must_be_new_and_outside_the_game(self):
        before = tree(self.top)
        self.assertRaisesRegex(install.InstallError, "outside the game's folder", self.install,
                               port_dir=self.root / "GameData" / "Aiwha")
        write(self.top / "full" / "notes.txt", b"mine")
        self.assertRaisesRegex(install.InstallError, "not empty", self.install, port_dir=self.top / "full")
        self.assertEqual(os.listdir(self.top / "full"), ["notes.txt"])
        (self.top / "full" / "notes.txt").unlink()
        (self.top / "full").rmdir()
        self.assertEqual(tree(self.top), before)

    @unittest.skipUnless(os.name == "posix", "needs links")
    def test_failed_port_folder_leaves_nothing(self):
        before = tree(self.top)
        self.assertRaises(TypeError, self.install, port_dir=self.top / "Aiwha", version=object())
        self.assertEqual(tree(self.top), before)

    def test_failed_installation_leaves_nothing(self):
        before = tree(self.top)
        # a version that cannot be written into the record fails the installation at its last file
        self.assertRaises(TypeError, self.install, version=object())
        self.assertEqual(tree(self.top), before)


class Verifying(Sandbox):
    def test_changed_game_file(self):
        self.install()
        write(self.system / "Core.u", b"core package, patched")
        check = self.check()
        self.assertEqual(check.changed, ["GameData/System/Core.u"])
        self.assertFalse(check.game_unchanged())
        self.assertTrue(check.others_unchanged())

    def test_missing_game_file(self):
        self.install()
        (self.root / "GameData" / "Maps" / "GEO_01A.ctm").unlink()
        check = self.check()
        self.assertEqual(check.missing, ["GameData/Maps/GEO_01A.ctm"])
        self.assertFalse(check.game_unchanged())

    def test_saves_of_the_original_game(self):
        self.install()
        write(self.root / "GameData" / "Save" / "Delta" / "Delta.cts", b"saved again")
        (self.root / "GameData" / "Save" / "System.ini").unlink()
        write(self.root / "GameData" / "Save" / "New" / "New.cts", b"another save")
        check = self.check()
        self.assertTrue(check.game_unchanged())
        self.assertEqual(check.others_changed, ["GameData/Save/Delta/Delta.cts"])
        self.assertEqual(check.others_missing, ["GameData/Save/System.ini"])
        self.assertEqual(check.added, ["GameData/Save/New/New.cts"])
        self.assertEqual(check.others_same, 1)

    def test_game_that_differed_before(self):
        # another language's files, or a patched game: not the port's doing
        write(self.system / "Core.u", b"core package in german")
        (self.root / "LaunchRC.exe").unlink()
        check = self.install()
        self.assertTrue(check.game_unchanged())
        self.assertEqual(sorted(check.differed_before), ["GameData/System/Core.u", "LaunchRC.exe"])
        self.assertEqual(check.release_same, len(ORIGINALS) - 2)
        self.assertIn("may not work", "\n".join(self.output))
        write(self.system / "Core.u", b"core package changed again")
        self.assertEqual(self.check().changed, ["GameData/System/Core.u"])

    def test_ports_own_files(self):
        self.install()
        write(self.system / "Aiwha.ini", b"edited")
        (self.system / "aiwha.sh").unlink()
        check = self.check()
        self.assertEqual((check.own_changed, check.own_missing), (["Aiwha.ini"], ["aiwha.sh"]))
        self.assertTrue(check.game_unchanged())

    def test_without_the_port(self):
        check = install.Check(self.game, None, self.manifest)
        self.assertTrue(check.game_unchanged())
        self.assertEqual(check.added, sorted(SAVES))
        write(self.system / "Core.u", b"changed")
        self.assertEqual(install.Check(self.game, None, self.manifest).changed, ["GameData/System/Core.u"])

    def test_command_line(self):
        def run(*arguments):
            with redirect_stdout(io.StringIO()) as out, redirect_stderr(out):
                return install.main(list(arguments)), out.getvalue()

        game = ("--game", str(self.root), "--manifest", str(self.manifest))
        code, text = run("verify", *game)
        self.assertEqual(code, 0)
        self.assertIn("not installed", text)
        self.assertEqual(run("uninstall", *game)[0], 1)
        self.install()
        self.assertEqual(run("verify", "--strict", *game)[0], 0)
        write(self.root / "GameData" / "Save" / "Delta" / "Delta.cts", b"saved again")
        self.assertEqual(run("verify", *game)[0], 0)
        self.assertEqual(run("verify", "--strict", *game)[0], 1)
        write(self.system / "Core.u", b"changed")
        code, text = run("verify", *game)
        self.assertEqual(code, 1)
        self.assertIn("CHANGED", text)
        self.assertEqual(run("verify", "--game", str(self.top))[0], 1)


class PortIni(unittest.TestCase):
    OVERRIDES = make_port_ini.OVERRIDES.read_text()

    def test_values_and_sections(self):
        ini = make_port_ini.port_ini(SYSTEM_INI, self.OVERRIDES)
        self.assertEqual(ini.count(b"\r\n"), SYSTEM_INI.count(b"\r\n"))
        self.assertNotIn(b"\n\n", ini.replace(b"\r\n", b""))
        self.assertIn(b"RenderDevice=PortDrv.PortRenderDevice\r\n;RenderDevice=Engine.NullRenderDevice\r\n", ini)
        self.assertIn(b"AudioDevice=PortDrv.ALAudioSubsystem\r\n", ini)
        self.assertIn(b"[PortDrv.PortClient]\r\n", ini)
        self.assertIn(b"ME_MAX_TIMESTEP=0.1\r\nME_DO_DOUBLETICK_TIMESTEP=0.025\r\n", ini)
        self.assertIn(b"SavePath=../Save\r\n", ini)

    def test_user_folder(self):
        ini = make_port_ini.port_ini(SYSTEM_INI.rstrip(b"\r\n"), self.OVERRIDES, "..")
        self.assertTrue(ini.endswith(b"SavePath=../Save\r\n\r\n[Aiwha]\r\nUserDir=..\r\n"))

    def test_other_files(self):
        self.assertRaisesRegex(make_port_ini.IniError, "Xbox", make_port_ini.port_ini,
                               SYSTEM_INI.replace(b"WinDrv.WindowsClient", b"XboxDrv.XboxClient"), self.OVERRIDES)
        self.assertRaisesRegex(make_port_ini.IniError, "keys not found", make_port_ini.port_ini, b"[Core.System]\r\n", self.OVERRIDES)


if __name__ == "__main__":
    unittest.main()
