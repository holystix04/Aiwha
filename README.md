# Aiwha

Aiwha is a native port of *Star Wars: Republic Commando* for Linux and Windows, built from a decompilation of the game. It is meant to play the Steam release, installed beside the original without changing it.

It continues [Delta Squad](https://github.com/ianfrombailey/deltasquad) by ianfrombailey, which decompiled the original Xbox version and made it playable on macOS. That decompilation is where Aiwha's source started. It is kept as a reference for working out the PC version, whose code is largely the same. Aiwha does not play the Xbox version's files.

> [!IMPORTANT]
> This repository contains no game files. You need your own copy of the game.

## Status

**On Linux the game plays the PC version's menus and first level, with sound, music and movies.** So far:

- The whole game builds with GCC and Clang on Linux, and with MSVC and clang-cl on Windows. The Windows build has played the menus, the first level, its sound, music and movies, and saves, but only under Wine so far, not on Windows itself.
- On Linux it loads the Steam release's packages, opens a window with SDL3 and draws with OpenGL 4.5. It reaches the PC start menu and the profile menu, and it plays the first level.
- A campaign starts from the PC menus with a new profile and goes through the prologue and briefing to the first level. Checkpoints, quick saves and saves from the pause menu are written, listed in the load menu and load back, also after a restart. Going on to the next map keeps the player's health and weapons and the squad's health, within Geonosis and from Geonosis to the assault ship. Profiles keep their own settings and key bindings, and deleting one deletes its saves.
- The PC version plays with its own keyboard and mouse controls and its own menus, which have a mouse pointer and take typing. A controller can play as well.
- The PC's option screens work and keep their settings where the PC kept them: the screen size (with a dialog to keep or undo it), brightness, the graphics quality options, VSync, the volumes and sound options, mouse sensitivity and inversion, key bindings with their defaults, subtitles, difficulty and the other game options. The first run picks the highest graphics settings at the desktop's size. FSAA is not offered yet. [docs/pc-menus.md](docs/pc-menus.md) lists every screen and setting.
- The PC version's sound plays through OpenAL Soft, as the PC's `ALAudio.dll` played it. Its music streams from the `Music` folder through libvorbis, and the zones' reverb and the occlusion the PC asked of EAX come from OpenAL's effects extension instead.
- The PC's movies, such as the intros and the menu background, play through FFmpeg with their sound. A build without FFmpeg runs without them.
- An installer puts the port beside a Steam copy of the game and leaves the game's own files and saves as they are. It has only been run on a copy of an installation so far.

Next are the rest of the PC version's differences from the Xbox version, found with the ledger, then the campaign and saves. The macOS backend in `src/Port/Mac` is kept as a working example of the renderer and is not supported.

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

The PC ledger compares every function of the PC release with the Xbox executable, to find what the port has to do differently for the PC version. [docs/pc-ledger.md](docs/pc-ledger.md) describes the statuses and how functions are matched and compared.

<!-- pc-ledger -->
| Binary | Same | Review | Changed | New | Unused | Inline | Replaced | Library |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `core.dll` | 1,073 | 279 | 4 | 647 | 704 | 481 | 0 | 1,710 |
| `engine.dll` | 4,691 | 749 | 9 | 2,208 | 3,694 | 1,986 | 0 | 9,625 |
| `ctgame.dll` | 1,115 | 2 | 1 | 132 | 54 | 949 | 0 | 545 |
| `ctmarkers.dll` | 80 | 3 | 0 | 11 | 0 | 106 | 0 | 207 |
| `gameplay.dll` | 38 | 0 | 3 | 10 | 0 | 84 | 0 | 211 |
| `ipdrv.dll` | 194 | 0 | 43 | 22 | 0 | 257 | 0 | 729 |
| `xgame.dll` | 65 | 0 | 3 | 9 | 0 | 91 | 0 | 264 |
| `xinterface.dll` | 209 | 2 | 11 | 43 | 105 | 95 | 0 | 773 |
| `SWRepublicCommando.exe` | 44 | 0 | 1 | 90 | 28 | 17 | 0 | 1,142 |
| `d3ddrv.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 1,222 | 681 |
| `windrv.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 1,741 | 614 |
| `alaudio.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 140 | 182 |
| `gamespymgr.dll` | 0 | 0 | 0 | 0 | 0 | 0 | 255 | 99 |
| **Total** | **7,509** | **1,035** | **75** | **3,172** | **4,585** | **4,066** | **3,358** | **16,782** |

By size, the game binaries' code is same 42.9%, inline 11.3%, review 21.5%, changed 0.7%, new 10.9%, unused 12.7%. 7,683 of the Xbox executable's 12,356 game functions (70.7% of its bytes) have a PC counterpart.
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

If SDL3, OpenAL Soft or libvorbis is not installed, add `-DAIWHA_FETCH_DEPS=ON` to download and build them. Without SDL3, or with `-DAIWHA_HEADLESS=ON`, the game builds with no window or sound, which is enough for a server. Without OpenAL Soft or libvorbis, the PC version is silent.

On Windows, `-DAIWHA_FETCH_DEPS=ON` also downloads FFmpeg: the LGPL build of FFmpeg 8.1 made by [BtbN's FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds) on 2026-11-30, checked against its hash. Its DLLs and OpenAL Soft's are copied beside `aiwha.exe`, and their licences go into the release folder's `licenses`. Both libraries are under the LGPL, which allows giving them out as separate DLLs beside the port; their source is at [ffmpeg.org](https://ffmpeg.org) (the build names its commit) and [openal-soft.org](https://openal-soft.org). The MSVC and clang-cl builds link the C and C++ runtimes in, so the release needs no Visual C++ Redistributable, only Windows 10 or later.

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

The PC version's controls are its own: the keys bound in its `User.ini`, which its controls menu changes. While you play, the mouse is held by the window; in the menus it is let go. It starts full screen, as the PC version did, unless `StartupFullscreen` is off or `-windowed` is given, and full screen covers the desktop without changing the display's mode. Alt+Enter switches between a window and full screen. Controllers are read through SDL3 as well, but none has been tried yet.

On Windows, `aiwha.exe` opens no console of its own. Its log goes to the console it was started from or to where it was redirected, and otherwise to `Aiwha.log` in the user's folder. An error before the game starts shows a message box. A crash writes its stack to the log, as offsets into `aiwha.exe` that the build's `aiwha.pdb` turns into functions, and a minidump, `Aiwha.dmp`, beside the log.

`AIWHA_*` environment variables turn on the development aids, each described where it is read in `src/Port`.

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
- The exit status is 0 when every map ran its time or left for its next map.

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
