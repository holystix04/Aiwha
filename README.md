# Aiwha

Aiwha is a native port of *Star Wars: Republic Commando* for Linux and Windows, built from a decompilation of the game. It is meant to play the Steam release, installed beside the original without changing it.

It continues [Delta Squad](https://github.com/ianfrombailey/deltasquad) by ianfrombailey, which decompiled the original Xbox version and made it playable on macOS. That decompilation is where Aiwha's source started. It is kept as a reference for working out the PC version, whose code is largely the same. Aiwha does not play the Xbox version's files.

> [!IMPORTANT]
> This repository contains no game files. You need your own copy of the game.

## Playing

This part is for players; the rest of this README is for developers.

**What to expect.** Aiwha is not finished; its releases so far are test releases. On Linux it plays the PC menus and the first level, with sound, music and movies, and saves load back. The campaign goes on from there, but nobody has played it through by hand yet; an automatic run got from the prologue to the credits, with god mode on and one map skipped ([docs/campaign-runs.md](docs/campaign-runs.md)). Multiplayer works on a local network; the Internet server list is empty. The Windows version has only been run under Wine on Linux, never on Windows itself: there it plays the menus, the first maps up to the end of GEO_01B, saves, movies and LAN games ([docs/windows-testing.md](docs/windows-testing.md) lists what was seen). Neither version has been started from the Steam client yet.

**You need** the game from Steam, installed, and a graphics driver with OpenGL 4.5. On Linux, a 64-bit distribution with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 and later) and Python 3; on Windows, 64-bit Windows 10 or 11.

**Download** `aiwha-<version>-linux-x86_64.tar.gz` or `aiwha-<version>-windows-x86_64.zip` from [Releases](https://github.com/holystix04/Aiwha/releases), and unpack it anywhere. `SHA256SUMS.txt` beside the archives has their hashes. The `-symbols` archives are only for finding faults; you do not need them to play.

**Install.** On Linux, run `./install.py install` in the unpacked folder. On Windows, double-click `install.cmd`, which runs the installer with the Python in the archive. The installer finds the game in Steam's libraries (or name it with `--game <folder>`), puts the port into the game's `GameData/System` folder, and adds Aiwha to the application menu or the Start menu. It changes none of the game's files, and the original game starts as before. If you may not write to the game's folder, `./install.py install --port-dir ~/Games/Aiwha` on Linux puts the port in a folder of your own that links to the game's files.

**Start** it from the application menu or the Start menu. To start it from Steam instead, set the original game's Launch Options to the line the installer prints; clear them to play the original again. It starts full screen; Alt+Enter switches to a window.

**Saves** and settings are in `~/.local/share/aiwha` on Linux and `%APPDATA%\Aiwha` on Windows. The original game's saves are left alone, and the two do not share saves.

**Multiplayer** works on a local network. MULTIPLAYER, LAN, CREATE LAN GAME hosts a game you play in, and JOIN LAN GAME lists the games on your network; CONNECT TO IP joins one by its address, such as `192.168.1.20`. A firewall has to let through UDP 7777 for the game, and UDP 11138 to 11237 for the LAN list. The INTERNET list stays empty: the master server the original used is gone, and the port contacts none. Choosing a dedicated server in CREATE LAN GAME closes the game and starts it again as a server with no window, as the PC version started its own exe again; the server writes its log to `server.log` in the `Out` folder of the user's folder, keeps running until it is stopped (Ctrl+C, `kill`, or Task Manager on Windows), and the game can be started again to join it.

**A dedicated server** runs from the game's `GameData/System` folder with no window or sound:

```
./aiwha "dm_canyon.ctm?Game=MPGame.DMGame" -SERVER
```

(`aiwha.exe` on Windows). The game types are `MPGame.DMGame` (deathmatch), `MPGame.TDGame` (team deathmatch), `MPGame.CTFGame` (capture the flag) and `MPGame.ASGame` (assault), and `?MaxPlayers=`, `?GoalScore=` and `?TimeLimit=` set the limits, as the host menu does. Its other settings are in `Aiwha.ini` in that folder: `ServerName` in `[Engine.GameReplicationInfo]`, the port in `[URL]` (`Port=7777`, or `PORT=` on the command line), `AdvertiseServer` in `[IpDrv.MasterServerUplink]` (0 keeps it out of LAN lists), the map lists in `[MPGame.MapListDeathMatch]` and the others, and `GamePassword` and `AdminPassword` in `[Engine.AccessControl]`. Two servers on one machine each need their own `PORT=`. A server with a `GamePassword` lets in only a player whose address carries it, such as `192.168.1.20?Password=secret`; the PC version had no prompt for it either, and a player without it is sent back to the menus. The map rotation follows the map list, written one `Maps+=` line per map as the game writes it; a plain `Maps=` line replaces the list with that one map. The PC version's scripts give no way to log in as the admin or to kick a player, so neither can be done in the port either.

**Controllers** do nothing by default, as in the PC version. That version could read a joystick (`UseJoystick`), but came with no buttons bound to it. The port can also read the first controller as the Xbox version did. To play that way:

1. Start the game once, make a profile, and quit.
2. At the end of `Save/Aiwha.ini` in the folder of your saves (above), add:

   ```ini
   [PortDrv.PortClient]
   XboxController=True
   ```

3. The menus then work with the controller, but the PC's files bind none of its buttons for play. At the end of `Save/Profile_<name>/User.ini`, add for example this layout, which is close to the Xbox version's. With A held, the pad gives the squad's orders.

   ```ini
   [Engine.Input]
   GameA=Use | onrelease StopUse
   GameB=AltFire
   GameX=ForceReload
   GameY=Jump
   GameBlack=SwitchGrenade 6
   GameWhite=ToggleHeadlamp
   GameLTrig=ThrowGrenade
   GameRTrig=Fire | onrelease StopFire
   GameDUp=OnDown GameA SquadEngage | OnUp GameA SwitchWeapon 1
   GameDDown=OnDown GameA CancelAllMarkers | OnUp GameA SwitchWeapon 4
   GameDLeft=OnDown GameA SetStanceOffensive | OnUp GameA SwitchWeapon 3
   GameDRight=OnDown GameA SetStanceDefensive | OnUp GameA SwitchWeapon 2
   GameStart=onrelease ShowMenu
   GameBack=ShowGameStats
   GameLStick=Duck
   GameRStick=fov 0
   JoyX=Axis aStrafe Speed=40960
   JoyY=Axis aForward Speed=32768
   JoyU=Axis aBaseX Speed=600
   JoyV=Axis aLookUp Speed=600
   ```

Every profile has its own `User.ini`. `XboxController` wins over `UseJoystick` when both are on. This was tested with scripted input only, not with a real controller. [docs/pc-audio-input.md](docs/pc-audio-input.md#controllers) has the details.

**Uninstall** with `./install.py uninstall`, or `uninstall.cmd` on Windows. It removes exactly what was installed; your saves stay until you delete their folder.

**Not there yet:** a play-through of the whole campaign, Internet multiplayer, controllers (off by default, and no real one tried), and any run on Windows itself or from the Steam client. Each archive's `README.txt` says the same at more length.

## Status

**On Linux the game plays the PC version's menus and its campaign, with sound, music and movies. An autopilot has played the campaign through; a person has not yet.** So far:

- The whole game builds with GCC and Clang on Linux, and with MSVC and clang-cl on Windows. The Windows build has played the menus, the campaign from the prologue to the end of GEO_01B, sound, music and movies, saves, and LAN games with the Linux build, but only under Wine so far, not on Windows itself. [docs/windows-testing.md](docs/windows-testing.md) has the recipe, what was seen and what only Windows can show.
- On Linux it loads the Steam release's packages, opens a window with SDL3 and draws with OpenGL 4.5. It reaches the PC start menu and the profile menu, and it plays the first level.
- A campaign starts from the PC menus with a new profile and goes through the prologue and briefing to the first level. Checkpoints, quick saves and saves from the pause menu are written, listed in the load menu and load back, also after a restart. Going on to the next map keeps the player's health and weapons and the squad's health, within Geonosis and from Geonosis to the assault ship. Profiles keep their own settings and key bindings, and deleting one deletes its saves.
- An autopilot has played all 56 campaign maps in one process, from the prologue to the credits, without a crash. God mode was on; 55 maps ended by their own travel and 1 was skipped. [docs/campaign-runs.md](docs/campaign-runs.md) has every map, the saves and the memory.
- The PC version plays with its own keyboard and mouse controls and its own menus, which have a mouse pointer and take typing. A controller is off by default. It can be read as the PC read a joystick or as the Xbox read its pads, and needs buttons bound to it, which the game does not come with (see Controllers under [Playing](#playing)). [docs/pc-audio-input.md](docs/pc-audio-input.md) compares the sound and the input with the PC's.
- The PC's option screens work and keep their settings where the PC kept them: the screen size (with a dialog to keep or undo it), brightness, the graphics quality options, VSync, the volumes and sound options, mouse sensitivity and inversion, key bindings with their defaults, subtitles, difficulty and the other game options. The first run picks the highest graphics settings at the desktop's size. FSAA offers the multisampling levels the graphics driver takes. [docs/pc-menus.md](docs/pc-menus.md) lists every screen and setting.
- The renderer takes the PC's texture filtering settings (trilinear, anisotropy and the mip biases), its limit of one frame ahead and its FSAA levels, and the `shot` command (Print Screen) saves a PNG in `ScreenShots` in the user's folder. [docs/pc-renderer.md](docs/pc-renderer.md) compares what the PC's `d3ddrv.dll` does with what the port does, and lists the gaps.
- The PC version's sound plays through OpenAL Soft, as the PC's `ALAudio.dll` played it. Its music streams from the `Music` folder through libvorbis, and the zones' reverb and the occlusion the PC asked of EAX come from OpenAL's effects extension instead.
- The PC's movies, such as the intros and the menu background, play through FFmpeg with their sound. A build without FFmpeg runs without them.
- Multiplayer works on a LAN from the PC's own menus. The port answers and sends the LAN queries the PC's GameSpy library did, so its LAN list finds games again, and a game hosted from the menu or a dedicated server can be joined from it. The Internet list is empty: no master server is set or contacted.
- An installer puts the port beside a Steam copy of the game and leaves the game's own files and saves as they are. It has only been run on a copy of an installation so far.

Every function of the game's PC binaries that the port has a body for has been read against our source ([docs/pc-ledger.md](docs/pc-ledger.md#what-was-read)), and where ours differed it was written the PC's way. Where the port differs from the PC on purpose, [docs/findings.md](docs/findings.md) says why.

What is left needs a person, or a machine the project has not had:

- a play-through of the campaign by hand, without god mode;
- a run on Windows itself, not under Wine, and a start from the Steam client on either system;
- a real controller;
- an Internet server list, which stays empty until someone decides on a master server.

The macOS backend in `src/Port/Mac` is kept as a working example of the renderer and is not supported; no CI job builds it.

### The decompilation

<!-- progress -->
**100.00%** decompiled (2,694,583 / 2,694,583 bytes, 12,356 / 12,356 functions)
<!-- /progress -->

This counts the Xbox executable, which the source was first written from. What the PC version does differently is being worked out with the PC ledger below. The code is meant to behave like the original; its machine code does not match.

The figure is weighted by function size. It leaves out the C runtime ranges and the 299 Xbox platform functions in `progress/platform.csv` (Direct3D renderer, Xbox audio, Xbox client and viewport, and parts of Xbox Live). The roots of that list are in `progress/platform-roots.txt`, and `tools/platform.sh` expands them.

The 100% does not mean all of the code is hand-written. Each row in `progress/done.txt` is one of these:

| Kind | Bytes | Share | Label in `done.txt` |
|---|---|---|---|
| C++ in `src/` | 2,125,081 | 78.9% | none |
| Xbox-only C++, since removed from `src/` | 19,132 | 0.7% | `(xbox only)` |
| Ghidra's decompiler output, compiled as C | 513,283 | 19.0% | `(ghidra text)` |
| Compiler-generated code with no source to write | 37,087 | 1.4% | `(compiler generated)` |

- The Ghidra text is in `src/TextRows`. It covers Xbox libraries above address `0x240000` (Direct3D, Xbox Live, C and C++ runtime, a voice library, static initializers) and small functions of 400 bytes or less below it. It builds, nothing links it, and it has not been read. Functions the game really needs from it still have to be written as C++.
- The C++ total includes 55 zlib functions written from the public zlib 1.1.3 source.
- The removed code is the Xbox's entry point, file packing, memory allocators, movie player, client and viewport, which the port replaces, and its search for downloaded content. Commit `3b9eb02` is the last one with it.

To update the figure, run `python3 tools/progress.py --readme`.

### The PC version

The PC ledger compares every function of the PC release with the Xbox executable, to find what the port has to do differently for the PC version. [docs/pc-ledger.md](docs/pc-ledger.md) describes the statuses and how functions are matched and compared. The ledger compares the two builds, not our source with them. `tools/source_check.py` compares our source with the Xbox functions its address comments name, on strings, called functions and constants. [docs/source-check.md](docs/source-check.md) describes it and what it can and cannot find.

<!-- pc-ledger -->
| Binary | Same | Review | Changed | New | Unused | Inline | Replaced | Library |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `core.dll` | 1,363 | 0 | 38 | 0 | 516 | 1,150 | 3 | 2,217 |
| `engine.dll` | 5,681 | 0 | 113 | 0 | 2,243 | 4,884 | 292 | 12,035 |
| `ctgame.dll` | 1,122 | 0 | 2 | 0 | 54 | 1,076 | 0 | 674 |
| `ctmarkers.dll` | 83 | 0 | 0 | 0 | 0 | 117 | 0 | 218 |
| `gameplay.dll` | 38 | 0 | 3 | 0 | 0 | 94 | 0 | 217 |
| `ipdrv.dll` | 197 | 0 | 43 | 0 | 1 | 279 | 0 | 809 |
| `xgame.dll` | 73 | 0 | 3 | 0 | 0 | 100 | 0 | 290 |
| `xinterface.dll` | 213 | 0 | 13 | 0 | 49 | 187 | 0 | 920 |
| `SWRepublicCommando.exe` | 45 | 0 | 9 | 0 | 23 | 70 | 34 | 1,153 |
| `d3ddrv.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 1,277 | 739 |
| `windrv.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 1,804 | 658 |
| `alaudio.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 143 | 213 |
| `gamespymgr.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 267 | 109 |
| **Total** | **8,815** | **0** | **224** | **0** | **2,886** | **7,957** | **3,820** | **20,252** |

By size, the game binaries' code is same 63.2%, inline 16.9%, review 0.0%, changed 8.5%, new 0.0%, unused 11.4%. 7,948 of the Xbox executable's 12,356 game functions (75.0% of its bytes) have a PC counterpart. 0 virtuals a PC class overrides are missing from ours (`--overrides`); 51 more are settled in overrides.csv.
<!-- /pc-ledger -->

`same` is an automatic judgement and can be wrong. `review` rows are waiting for a person to look at them. Most are differences in how the two builds were compiled, not in what the code does.

## Building

You need CMake 3.24 or newer, a C++17 compiler for 64-bit x86, [SDL3](https://libsdl.org), [OpenAL Soft](https://openal-soft.org) and [libvorbis](https://xiph.org/vorbis). [FFmpeg](https://ffmpeg.org) is optional and plays the PC's movies. Ninja is optional. Running the game needs a graphics driver with OpenGL 4.5.

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

On Windows, use `cmake -S . -B build -A x64`, with `-T ClangCL` for clang-cl.

For finding faults, `-DAIWHA_ASAN=ON` builds with AddressSanitizer and `-DAIWHA_UBSAN=ON` with UndefinedBehaviorSanitizer (GCC and Clang, best each in its own build folder). Run it with `ASAN_OPTIONS=detect_leaks=0`, since the engine leaves much of its memory to the end of the process. It stops at the first fault it finds; add `halt_on_error=0` to go on past one. UndefinedBehaviorSanitizer logs each fault and goes on, and leaves out its vptr check, which the engine's objects cannot pass, since they are made in raw memory and get their virtual table later; `UBSAN_OPTIONS=print_stacktrace=1` adds the stack. A sanitized game runs several times slower.

If SDL3, OpenAL Soft or libvorbis is not installed, add `-DAIWHA_FETCH_DEPS=ON` to download and build them. Without SDL3, or with `-DAIWHA_HEADLESS=ON`, the game builds with no window or sound, which is enough for a server. Without OpenAL Soft or libvorbis, the PC version is silent.

On Windows, `-DAIWHA_FETCH_DEPS=ON` also downloads FFmpeg: the LGPL build of FFmpeg 8.1 made by [BtbN's FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds) on 2026-11-30, checked against its hash. Its DLLs and OpenAL Soft's are copied beside `aiwha.exe`, and their licences go into the release folder's `licenses`. Both libraries are under the LGPL, which allows giving them out as separate DLLs beside the port; their source is at [ffmpeg.org](https://ffmpeg.org) (the build names its commit) and [openal-soft.org](https://openal-soft.org). That build holds every codec FFmpeg has. `-DAIWHA_FFMPEG_DIR=<folder>` takes the one `tools/release/build_ffmpeg.sh --windows <folder>` builds on Linux instead, as the release does. The MSVC and clang-cl builds link the C and C++ runtimes in, so the release needs no Visual C++ Redistributable, only Windows 10 or later.

The version is set in one place, `project(aiwha VERSION ...)` in `CMakeLists.txt`. `aiwha --version` prints it with the commit the build was configured from, the log's first lines say it, and the release archives are named after it.

### Making a release

A release is two archives, `aiwha-<version>-linux-x86_64.tar.gz` and `aiwha-<version>-windows-x86_64.zip`, each with the installer, the program, the libraries it needs and their licences, a `README.txt` for players, and no game files. `-DAIWHA_RELEASE=ON` builds them; `cpack --config build/CPackConfig.cmake` packs them, and `tools/release/check_release.py <archive>` checks one.

- **Linux:** `tools/release/build_linux.sh build-release` builds, tests, packs and checks it. It runs on Ubuntu 22.04, the oldest LTS GitHub still runs, so the program asks for no newer glibc than 2.35. Clang 15 builds it, since GCC 11 rejects names the decompilation keeps. SDL3, OpenAL Soft and FFmpeg are shared libraries in `aiwha-lib` beside the program, which finds them through its `RPATH` (`$ORIGIN/aiwha-lib`), and libogg and libvorbis are linked in. They are brought because distributions lack SDL3 or have it too old, ship FFmpeg under several sonames and older than the port needs (5.1), or without the old codecs the movies use, and OpenAL Soft goes with them as on Windows. FFmpeg is built by `tools/release/build_ffmpeg.sh` under the LGPL with only those codecs. Everything else comes from the system: libc, libstdc++, OpenGL and the graphics driver, and what SDL3 and OpenAL Soft load when they start (X11 or Wayland, PipeWire, PulseAudio or ALSA).
- **Windows:** the release folder from above, with Windows's embeddable Python 3.14 in `python` and `install.cmd` and `uninstall.cmd` to run the installer with it, since Windows has no Python of its own. Its FFmpeg has the same version and parts as the Linux release's: `build_ffmpeg.sh --windows` cross-builds it on Linux with mingw-w64, 4.5 MB of DLLs in place of 131 MB, and `-DAIWHA_FFMPEG_DIR=<folder>` gives it to the build. Without that option the release brings the downloaded one.
- `licenses/README.txt` in each lists every library with its version, licence and where its source is.

`.github/workflows/release.yml` does this for a pushed tag `v<version>`, which must match the version in `CMakeLists.txt`. It builds both archives on GitHub's machines, runs `ctest`, checks them, starts the Linux one in Debian, Fedora, Arch and Ubuntu 24.04 containers, and publishes them as that tag's GitHub release, with their debug symbols and `SHA256SUMS.txt`, and with notes that list the pull requests merged since the last one. So to make a release, set the version on `main`, then push the tag:

```
git tag v0.1.0 origin/main
git push origin v0.1.0
```

If a check fails, or the tag does not name the version, nothing is published. Run by hand from the Actions tab, it builds and checks the archives and keeps them with the run, without a release.

## Setting up a machine for development

```
tools/setup_env.py --steam "<Steam library>/steamapps/common/Star Wars Republic Commando" --xbox-iso "<disc image>"
```

This copies both releases' files into `~/.cache/aiwha`, read-only, and checks every file against `config/data.sha256`. It only reads the folders you give it and leaves your saves alone. Run it without arguments to check a machine. The analysis tools need [Ghidra](https://ghidra-sre.org) and Wine as well.

The disc image is only for comparing the PC version's code with the Xbox executable. `ctest` also runs tests on the Steam release's files once they are set up. The game has to have been set up before CMake runs.

## Installing it beside the game

The port is one program, `aiwha`, that goes into the game's `GameData/System` folder next to `SWRepublicCommando.exe`. It replaces and changes none of the game's files, and the original game starts as before.

```
cmake --install build --prefix dist --component aiwha
dist/install.py install
```

The first command makes a folder with the installer and what it installs; `cpack --config build/CPackConfig.cmake` packs the same folder into an archive. The installer needs only Python 3. It looks for the game (app 6000) in Steam's libraries, also those of Flatpak and Snap Steam and where Steam Play installed the Windows game on Linux; `--game <folder>` names an installation instead. It then:

- copies `aiwha` and, on Linux, `aiwha.sh` into `GameData/System`, and writes `Aiwha.ini` there from the game's `System.ini`;
- writes `Aiwha.install.json` there, the record of what it installed and of the hash of every file that was in the game's folder before;
- on Linux writes a desktop entry, `~/.local/share/applications/aiwha.desktop`, and on Windows a Start menu shortcut, unless `--no-desktop` is given;
- checks that every file that was there before is unchanged, and prints how to start the port.

It never overwrites or removes a file it did not install: if one is in the way, nothing is installed. `install.py verify` checks the game's files again at any time, against `config/data.sha256` and against the record. `install.py uninstall` removes exactly what was installed.

The release archives hold the same folder. On Windows, `install.cmd` and `uninstall.cmd` run the installer with the Python that comes with the release.

### A game folder you may not write to

If the game's folder cannot be written to, the installer installs nothing and says so. Either someone who may write there (root, or an administrator) installs the port, or it goes into a folder of the user's own:

```
install.py install --port-dir ~/Games/Aiwha
```

That folder gets `GameData/System` with the port and its `Aiwha.ini`, and links to everything else: each of the game's files in `System`, and its other folders and files. The game's folder is only read. The port has to be started from there because it reads its ini from the `System` folder it starts in, and the game reads `../Movies`, `../Music` and its other folders from beside that ini, so `BASEDIR=` alone cannot point it at a folder that has no `Aiwha.ini`. `install.py install --game ~/Games/Aiwha` installs it again, with links to what the game has then, `verify` checks the game through the links, and `uninstall --game ~/Games/Aiwha` removes the folder again. On Windows, making links needs Developer Mode or an administrator, so there it is simpler to install the port as an administrator.

### Starting it

- **From the desktop:** the desktop entry, or `aiwha` itself. With no arguments it plays the game in the folder it is in.
- **From Steam:** open the original game's Properties and set Launch Options to the line the installer prints, such as `'<game>/GameData/System/aiwha.sh' -- %command%` on Linux or `"<game>\GameData\System\aiwha.exe" -- %command%` on Windows. Steam then starts the port in place of the original; clear the launch options to play the original again. Steam puts the original game's command where `%command%` is, and `aiwha` ignores everything after the two dashes. `aiwha.sh` gives the port the system's libraries instead of the Steam runtime's.
- Or add `aiwha` to Steam with "Add a Non-Steam Game". The installer does not edit Steam's own files.

Starting from Steam has not been tried in Steam itself yet. On Windows the installer has only been run under Wine, with Windows's own Python, and the Start menu shortcut only in the tests on GitHub's Windows machines.

### Saves and settings

The port keeps its saves, profiles and changed settings in the user's own data folder: `~/.local/share/aiwha` on Linux (`$XDG_DATA_HOME/aiwha`), `%APPDATA%\Aiwha` on Windows. `Save` in it is laid out as the PC game's `GameData/Save` is, and `Out` holds stats, replays and memory reports.

The original game's own saves and profiles in `GameData/Save` are neither read nor written. The port writes its saves as the PC game's code does (the same folders and names, not padded, each with a new GUID), but no save has yet been moved between the port and the original game in either direction, and a profile's `User.ini` is rewritten whole when the port saves it, so sharing the folder could damage what the original game keeps there. `install.py install --user-dir <folder>` and `USERDIR=<folder>` on the command line name another folder.

While it runs, the port refuses to write, move or delete anything inside the game's installation, whatever path the game asks for. So it also runs from an installation that is read-only.

## Running a copy for development

The game also runs from a copy of the game's files:

```
python3 tools/make_port_ini.py --user-dir .. <copy>/GameData/System
build/src/Launch/aiwha BASEDIR=<copy>/GameData/System/
```

`--user-dir ..` keeps the copy's saves and settings in the copy itself, in `GameData/Save` and `GameData/Out`; without it they go to the user's data folder, which every copy on the machine would share. On Windows the folder is an ordinary path, such as `BASEDIR=C:\Games\RepublicCommando\GameData\System`. Put it in quotes if it has spaces.

This starts at the PC version's start menu. Name a map, such as `GEO_01A.ctm`, to start there instead, and add `-SERVER` to run it with no window.

The PC version's controls are its own: the keys bound in its `User.ini`, which its controls menu changes. While you play, the mouse is held by the window; in the menus it is let go. It starts full screen, as the PC version did, unless `StartupFullscreen` is off or `-windowed` is given, and full screen covers the desktop without changing the display's mode: the game draws at the size the graphics menu sets, and the picture is scaled to the screen with its shape kept, with black bars when the shapes differ. Alt+Enter switches between a window and full screen. Controllers are read through SDL3 when a setting turns them on, but none has been tried yet.

On Windows, `aiwha.exe` opens no console of its own. Its log goes to the console it was started from or to where it was redirected, and otherwise to `Aiwha.log` in the user's folder. An error before the game starts shows a message box, except in a run scripted with the `AIWHA_*` variables. A crash writes its stack to the log, as offsets into `aiwha.exe` that the build's `aiwha.pdb` turns into functions, and a minidump, `Aiwha.dmp`, beside the log.

`AIWHA_*` environment variables turn on the development aids, each described where it is read in `src/Port`.

`AIWHA_GL_DEBUG=1` runs the OpenGL backend in a debug context and logs every message the driver gives, with the frame and the backend call it came from, and every draw that would read a vertex past the end of its data.

`AIWHA_WATCHDOG=<seconds>` (Linux) watches for a game thread that stops finishing frames. After that many seconds without one (four times as long, and at least two minutes, during a map load), it writes the thread's state and stack to stderr once, with an `addr2line` line for the program's own frames. With `AIWHA_WATCHDOG_ABORT=1` it then aborts, so a core is left. It stays quiet while a debugger is attached, and the console command `DEBUG HANG`, which answers only while `AIWHA_WATCHDOG` is set, stops the game thread to try it. The code is in `src/Core/Src/PortWatchdog.cpp`.

Traps and aids in `AIWHA_EXEC_SEQ` (the console commands, clicks and keys a run is driven with, in `UnPortClient.cpp`):

- Its items go to the engine, which answers few console commands itself. Those the viewport or the player answers, such as `SETRES`, `AA`, `QuickSave` or a cheat, need `PLAYER` before them (`PLAYER SETRES 1280x720w`). An item nobody answers logs an `ExecSeq` warning.
- `AIWHA_KEY_SEQ` presses keys at the SDL level, as typing would; a scripted `0x12` (Alt) held at the same time gives the others the Alt modifier, so `0x12@40-41,0x0d@40.3-40.5` is Alt+Enter. `KEY` in `AIWHA_EXEC_SEQ` is let go at once by the port's sweep of keys the keyboard no longer holds, so it cannot hold a movement key down. For that use `HOLD <key>` and `RELEASE <key>`, which hold a key as a player does until the release, `0x01`, `0x02` and `0x04` being the left, right and middle mouse buttons (`HOLD 0x57@62,RELEASE 0x57@65` walks forward for three seconds). `LOOK <x> <y>` moves the mouse by that many counts while playing, as `AIWHA_MOTION_SEQ` does; a negative `y` looks up.
- `TYPE <text>` types UTF-8 text as the host's text input does: each character reaches the game as one byte of Windows-1252, its code page, and one that code page lacks reaches it not at all. What a menu's box then keeps is the box's own filter, the game's.
- `STATE <label>` logs what a check needs: the view's pitch, the weapon in hand, crouching and the field of view; every pawn a player controller holds, with its `OwnerName` and whether the controller has a viewport; the difficulty; and the place, health, items and squad. A loaded save gives the player back only to the pawn whose `OwnerName` is the URL's `Name`, so a map started from the command line for a save check needs `?Name=<profile>`.
- Its times are real seconds from the first frame, as are those of `AIWHA_KEY_SEQ` and `AIWHA_MOUSE_SEQ` (which count from the program's start, about a second earlier). `AIWHA_AUTOTEST` and `AIWHA_SERVERTEST` count game seconds, which a slow load or a paused game holds back.

`tools/wine_test.sh` runs a Windows build under Wine with no window on the desktop, and the smoke runs below take it as their `--exe`. [docs/windows-testing.md](docs/windows-testing.md) describes it.

### Multiplayer

How to host and join is under [Playing](#playing). For development:

- The PC found LAN games through GameSpy's library, `gamespymgr.dll`, which first checked that GameSpy's servers were up; with them gone the PC's LAN list stays empty. The port's replacement is `src/IpDrv/Src/GameSpyMgr.cpp`, with the packets in `GameSpyQuery.cpp` (checked by `gamespytests`): a server answers queries on UDP 11138, or the next free port up to 11237, and the LAN list broadcasts to UDP 11138 to 11188 and then queries each server that answers. [docs/findings.md](docs/findings.md) describes the packets.
- `LanBroadcastAddress` in `[IpDrv.GameSpyMgr]` makes the LAN list search one address instead of broadcasting, such as `127.0.0.1` to find only the games on this machine; tests use it to keep their packets off the network.
- `MasterServer` in `[IpDrv.GameSpyMgr]` is empty and not used yet: the Internet list comes back empty without contacting anything.
- CD keys: a port server lets every player in without a key check, and a port client answers a server's key challenge with an empty answer.
- A dedicated server also runs from a normal development build, as `aiwha BASEDIR=<copy>/GameData/System/ "dm_canyon.ctm?Game=MPGame.DMGame" -SERVER`. A build made with `-DAIWHA_HEADLESS=ON`, which needs neither SDL3 nor OpenAL Soft, runs as one too: clients of a normal build join it and play.
- `LOG=<name>` on the command line writes the log to that file in the user's `Out` folder, as the dedicated server the host menu starts does with `-log=server.log`; `ABSLOG=<path>` names a whole path.
- `AIWHA_SERVERTEST=<seconds>` on a server logs its players' scores and pings, kills one player by another every `AIWHA_SERVERTEST_KILLEVERY` seconds once two have pawns, carries the flags in capture the flag and assault, runs the console commands in `AIWHA_SERVER_EXEC` at the seconds given (such as `KICK Smoke2@30,SERVERTRAVEL dm_hangar@60`) and quits after the given time. `AIWHA_AUTOTEST=<seconds>` with `AIWHA_AUTOTEST_MODE=mpclient` on a client that joins it logs what reaches the client (scores and deaths: kills are not replicated to clients), restarts its dead player and picks a team. Both are in `src/Port/Common/PortNetTest.cpp`.
- To play with the game's own weapons instead of the test's kills: `AIWHA_SERVERTEST_KILLEVERY=0` with `AIWHA_SERVERTEST_MEETEVERY=<seconds>` only brings two players together now and then, and `AIWHA_MP_FIGHT=1` on the `mpclient` clients turns them to the nearest other player, walks, strafes and shoots with the keys. On a listen server (the map's URL with `?Listen`) running `mpclient`, the server test runs too, and its player fights as the clients do.
- `AIWHA_AUTOTEST_MODE=teamhost` on a listen server and `teamclient` on a client that joins it play a team match between them: kills both ways, and in capture the flag the captures, a dropped flag and its return, until the goal score ends the match and the server travels on.

### Smoke runs

`tools/smoke_maps.py` starts every campaign map in turn, lets each run for a while and reports what happened:

```
tools/smoke_maps.py                      # every campaign map, 90 s of game time each, 3 at a time
tools/smoke_maps.py geo_01a ras_02b      # only these
tools/smoke_maps.py --seconds 120 -j 2
```

- It needs no window and no display, and plays no sound. It draws on the graphics card through SDL's offscreen video driver. `--video xvfb` draws in software under Xvfb instead, which is much slower.
- It makes its own run copies in `~/.cache/aiwha/run-smoke` from the files `tools/setup_env.py` set up, or from `--data`. Each run has a user folder of its own there, emptied before it starts, so runs share no saves or settings and yours are not touched.
- The port presses Enter on the briefing shown when a map has loaded and on the hint screens. It presses nothing else and uses no cheats, so the player stands where the map starts.
- The `AIWHA_*` variables set when you start it reach every run. `AIWHA_KEY_SEQ="x@35-35.2"`, for one, turns on low-light vision 35 seconds after the start, which the maps that begin in the dark need for their frames to show anything.
- The results go to `build/smoke`: `report.md` and `report.json` list for each map whether it loaded, how the run ended (with the backtrace of a crash, or the message of a fatal error or failed assertion), its script warnings and errors, grouped and counted, and the files the port refused to write into the game's folders. `index.html` shows every map's frames. Each map's folder has its whole log.
- A run that stops is ended and reported as hung, with the game thread's stack: when it has logged nothing for `--stall` seconds (60), or when the game's clock has stood still for four times as long, as under a menu nobody closes. `gdb`, if it is installed, takes every thread's stack twice, three seconds apart, into `hang.txt` in the map's folder. The report says whether the game thread had moved in between and how much processor time it used, since one stack looks the same for a stuck call and for an ordinary frame. When the game is not started directly, the hang is still caught but the report has no stack of the game: with `--exe` naming a wrapper script `gdb` sees the wrapper's stack, and with `--video xvfb` it may not attach to the game where the system restricts that (`ptrace_scope` 1).
- The exit status is 0 when every map ran its time or left for its next map.

To play maps through to their ends instead of standing at their starts:

```
tools/smoke_maps.py --drive geo_01a geo_01b   # each map on its own, played to its end
tools/smoke_maps.py --campaign                # the whole campaign in one run, from pro to the menus
tools/smoke_maps.py --campaign geo_01a        # from geo_01a on
tools/smoke_maps.py --drive --save-check 120 geo_03a
```

- `--drive` turns on the port's autopilot, `AIWHA_AUTOPILOT` in `src/Port/Common/PortAutopilot.cpp`. It gives the player god mode and plays with the movement, fire and use keys: it walks (and crouches) along the level's path network towards the helmet's objective tracker and what the level's scripts are waiting for (a trigger to walk into, something to use, an enemy to kill, a squad member to come near), shoots what the game calls the player's enemies, and lets the squad fight. It orders the squad onto the markers that open the way, fires the charges they set, takes a turret to what is too much for its rifle, and revives members that are down; the report lists each marker ordered with the state it ended in, and each revive. The map then ends by its own trigger, as it does for a player.
- When that is not enough it falls back, in this order: it gives itself ammunition when the weapon is out, keeps alive a friend whose death fails the mission, puts the player (and the squad) beside a goal it makes no headway towards, kills the enemies a script waits for or those that keep the squad off a marker, causes the awaited event with the `CauseEvent` cheat, and when `--seconds` of game time (900 with `--drive`) have gone, ends the map with the level-skip cheat (`Darman`). The report lists each fallback a map needed, and "skipped to" for a map the cheat ended.
- `--campaign` plays every map in one run, each from the travel the map before it ended with, so the player's health, items and squad come along as they would for a player, until the menus' map (Entry) is reached after the epilogue. The report has one row per map.
- `--save-check <s>` quick-saves each map `s` seconds after it starts, loads that save 20 seconds later and compares the player's state before and after.
- The report also lists the saves each map wrote, such as its checkpoints.

`tools/smoke_mp.py` does the same for the multiplayer maps, each on a dedicated server that two clients join:

```
tools/smoke_mp.py                        # every multiplayer map, 60 s each, one at a time
tools/smoke_mp.py dm_canyon ctf_hangar   # only these
tools/smoke_mp.py --fight dm_powsmall    # the clients shoot each other; the server test kills no one
```

- The maps played by default are those the game offers for multiplayer: the entries of `System/XMapList.int`, which the host menu's map choice reads, with `bNetworkOK` set. `1138` and `mpcustom` are in `Maps` but not in that list, and have one player start each, so they are left out.

- The server runs `AIWHA_SERVERTEST` and the clients `mpclient`, so each map has kills each way, and the flags carried on the capture the flag maps. With `--fight` the kills are the clients' own shots instead, and a map is played when at least two players killed. `--copies` puts the run copies somewhere other than `~/.cache/aiwha/run-smoke-mp`, for runs side by side. Deathmatch is played on the `dm_` maps and the others, capture the flag on the `ctf_` maps; `--game` picks another type for all of them.
- Each process has its own run copy in `~/.cache/aiwha/run-smoke-mp` and an empty user folder, the servers of maps played at the same time (`-j`) have their own ports, and the copies search only `127.0.0.1` for LAN games, so nothing reaches the network.
- The results go to `build/smoke-mp`: for each map whether both clients got in, the kills each way, the scores the clients saw, how each process ended and the script warnings of each, grouped. The exit status is 0 when every map was played.

The frames are pictures of the game. Look at them, and never commit them.

## Code requirements

- The code must not depend on pointer size. Script bytecode stores object and name references as 4-byte indices.
- Open game files through the file manager. It finds them whatever the case of their names.
- The PC version is what the port has to match. Comments give a function's address in the Xbox executable, or say it is the PC's. Mark what differs from the original with a `port:` comment.
- Never commit game files, or anything that contains parts of them. Leaked engine source must not be used.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | C++, one directory per Unreal module |
| `src/Port` | The port: what the engine needs from the host, and the hosts' backends |
| `src/TextRows` | Ghidra decompiler output compiled as C, not linked |
| `config/` | Hashes of the game files and the Python packages the tools need |
| `docs/` | Findings on the engine, classes and file formats |
| `tools/` | The installer, and setup, extraction, analysis and code generation scripts |
| `symbols/` | Function, class and native names recovered from the Xbox executable |
| `progress/` | The Xbox executable's functions and which are finished |
| `progress/pc/` | The PC ledger: each PC function and its Xbox counterpart |
| `scripts/` | Decompiled UnrealScript, generated locally and ignored by git |
