# Aiwha

Aiwha is a native port of *Star Wars: Republic Commando* for Linux and Windows, built from a decompilation of the game. It is meant to play the Steam release, installed beside the original without changing it.

It continues [Delta Squad](https://github.com/ianfrombailey/deltasquad) by ianfrombailey, which decompiled the original Xbox version and made it playable on macOS. That decompilation is where Aiwha's source started. It is kept as a reference for working out the PC version, whose code is largely the same. Aiwha does not play the Xbox version's files.

> [!IMPORTANT]
> This repository contains no game files. You need your own copy of the game.

## Status

**On Linux the game plays the PC version's menus and first level, with sound, music and movies.** So far:

- The whole game builds with GCC and Clang on Linux, and with MSVC and clang-cl on Windows. The Windows builds have not been run on the game's files yet.
- On Linux it loads the Steam release's packages, opens a window with SDL3 and draws with OpenGL 4.5. It reaches the PC start menu and the profile menu, and it plays the first level.
- The PC version plays with its own keyboard and mouse controls and its own menus, which have a mouse pointer and take typing. A controller can play as well.
- The PC version's sound plays through OpenAL Soft, as the PC's `ALAudio.dll` played it. Its music streams from the `Music` folder through libvorbis, and the zones' reverb and the occlusion the PC asked of EAX come from OpenAL's effects extension instead.
- The PC's movies, such as the intros and the menu background, play through FFmpeg with their sound. A build without FFmpeg runs without them.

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
| Binary | Same | Review | Changed | New | Inline | Replaced | Library |
|---|---:|---:|---:|---:|---:|---:|---:|
| `core.dll` | 890 | 420 | 1 | 1,150 | 434 | 0 | 1,710 |
| `engine.dll` | 3,598 | 1,881 | 1 | 5,391 | 1,749 | 0 | 9,606 |
| `ctgame.dll` | 706 | 414 | 0 | 689 | 306 | 0 | 542 |
| `ctmarkers.dll` | 27 | 59 | 0 | 76 | 30 | 0 | 196 |
| `gameplay.dll` | 24 | 11 | 0 | 67 | 26 | 0 | 202 |
| `ipdrv.dll` | 113 | 120 | 0 | 203 | 61 | 0 | 711 |
| `xgame.dll` | 26 | 41 | 0 | 72 | 23 | 0 | 261 |
| `xinterface.dll` | 119 | 88 | 8 | 142 | 93 | 0 | 773 |
| `SWRepublicCommando.exe` | 20 | 26 | 0 | 124 | 11 | 0 | 1,141 |
| `d3ddrv.dll` | 0 | 0 | 0 | 0 | 0 | 1,148 | 668 |
| `windrv.dll` | 0 | 0 | 0 | 0 | 0 | 1,344 | 602 |
| `alaudio.dll` | 0 | 0 | 0 | 0 | 0 | 133 | 166 |
| `gamespymgr.dll` | 0 | 0 | 0 | 0 | 0 | 255 | 99 |
| **Total** | **5,523** | **3,060** | **10** | **7,914** | **2,733** | **2,880** | **16,677** |

By size, the game binaries' code is same 26.0%, inline 9.3%, review 39.5%, changed 0.1%, new 25.2%. 7,566 of the Xbox executable's 12,356 game functions (69.9% of its bytes) have a PC counterpart.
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

If SDL3, OpenAL Soft or libvorbis is not installed, add `-DAIWHA_FETCH_DEPS=ON` to download and build them. On Windows the downloaded OpenAL Soft is a DLL, copied beside `aiwha.exe`. FFmpeg is never downloaded. Without SDL3, or with `-DAIWHA_HEADLESS=ON`, the game builds with no window or sound, which is enough for a server. Without OpenAL Soft or libvorbis, the PC version is silent.

## Setting up a machine for development

```
tools/setup_env.py --steam "<Steam library>/steamapps/common/Star Wars Republic Commando" --xbox-iso "<disc image>"
```

This copies both releases' files into `~/.cache/aiwha`, read-only, and checks every file against `config/data.sha256`. It only reads the folders you give it and leaves your saves alone. Run it without arguments to check a machine. The analysis tools need [Ghidra](https://ghidra-sre.org) and Wine as well.

The disc image is only for comparing the PC version's code with the Xbox executable. `ctest` also runs tests on the Steam release's files once they are set up. The game has to have been set up before CMake runs.

### Running it

The game runs from a `System` folder it can write to, so use a copy of the game's files, not your installation:

```
python3 tools/make_port_ini.py <copy>/GameData/System
build/src/Launch/aiwha BASEDIR=<copy>/GameData/System/
```

On Windows the folder is an ordinary path, such as `BASEDIR=C:\Games\RepublicCommando\GameData\System`. Put it in quotes if it has spaces.

This starts at the PC version's start menu. Name a map, such as `GEO_01A.ctm`, to start there instead, and add `-SERVER` to run it with no window.

The PC version's controls are its own: the keys bound in its `User.ini`, which its controls menu changes. While you play, the mouse is held by the window; in the menus it is let go. Alt+Enter switches between a window and full screen. Controllers are read through SDL3 as well, but none has been tried yet.

Saves, profiles and changed settings go to `GameData/Save` in the copy, as the PC game's do. `AIWHA_*` environment variables turn on the development aids, each described where it is read in `src/Port`.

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
| `tools/` | Setup, extraction, analysis and code generation scripts |
| `symbols/` | Function, class and native names recovered from the Xbox executable |
| `progress/` | The Xbox executable's functions and which are finished |
| `progress/pc/` | The PC ledger: each PC function and its Xbox counterpart |
| `scripts/` | Decompiled UnrealScript, generated locally and ignored by git |
