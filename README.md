# Aiwha

Aiwha is a native port of *Star Wars: Republic Commando* for Linux and Windows, built from a decompilation of the game. It is meant to play the Steam release, installed beside the original without changing it.

It continues [Delta Squad](https://github.com/ianfrombailey/deltasquad) by ianfrombailey, which decompiled the original Xbox version and made it playable on macOS.

> [!IMPORTANT]
> This repository contains no game files. You need your own copy of the game.

## Status

**The game does not have a window, graphics or sound on Linux or Windows yet.** So far:

- The whole game builds with GCC and Clang on Linux, and with MSVC and clang-cl on Windows. The Windows builds have not been run on the game's files yet.
- On Linux it loads the Steam release's packages and runs its first level as a server.

Next is the PC version's main menu, with SDL3 and OpenGL 4.5. The macOS backend in `src/Port/Mac` is kept as a working example of the renderer and is not supported.

### The decompilation

<!-- progress -->
**100.00%** decompiled (2,694,583 / 2,694,583 bytes, 12,356 / 12,356 functions)
<!-- /progress -->

This counts the Xbox executable. What the PC version does differently has not been worked out yet. The code is meant to behave like the original; its machine code does not match.

The figure is weighted by function size. It leaves out the C runtime ranges and the 299 Xbox platform functions in `progress/platform.csv` (Direct3D renderer, Xbox audio, Xbox client and viewport, and parts of Xbox Live). The roots of that list are in `progress/platform-roots.txt`, and `tools/platform.sh` expands them.

The 100% does not mean all of the code is hand-written. Each row in `progress/done.txt` is one of these:

| Kind | Bytes | Share | Label in `done.txt` |
|---|---|---|---|
| C++ in `src/` | 2,144,213 | 79.6% | none |
| Ghidra's decompiler output, compiled as C | 513,283 | 19.0% | `(ghidra text)` |
| Compiler-generated code with no source to write | 37,087 | 1.4% | `(compiler generated)` |

- The Ghidra text is in `src/TextRows`. It covers Xbox libraries above address `0x240000` (Direct3D, Xbox Live, C and C++ runtime, a voice library, static initializers) and small functions of 400 bytes or less below it. It builds, nothing links it, and it has not been read. Functions the game really needs from it still have to be written as C++.
- The C++ total includes 55 zlib functions written from the public zlib 1.1.3 source.
- Some Xbox-only code is written but is not called by the ports: `src/XboxDrv`, `src/Launch/Src/XboxMain.cpp` and the Xbox allocators in `src/Core`. The ports replace the Xbox client, renderer, audio and movie player with their own in `src/Port`.

To update the figure, run `python3 tools/progress.py --readme`.

## Building

You need CMake 3.24 or newer and a C++17 compiler for 64-bit x86. Ninja is optional.

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

On Windows, use `cmake -S . -B build -A x64`, with `-T ClangCL` for clang-cl.

## Setting up a machine for development

```
tools/setup_env.py --steam "<Steam library>/steamapps/common/Star Wars Republic Commando" --xbox-iso "<disc image>"
```

This copies both releases' files into `~/.cache/aiwha`, read-only, and checks every file against `config/data.sha256`. It only reads the folders you give it and leaves your saves alone. Run it without arguments to check a machine. The analysis tools need [Ghidra](https://ghidra-sre.org) and Wine as well.

With that in place, `ctest` also runs the tests on each release's files. The game has to have been set up before CMake runs.

### Running it

The game runs from a `System` folder it can write to, so use a copy of the game's files, not your installation:

```
python3 tools/make_port_ini.py <copy>/GameData/System
build/src/Launch/aiwha BASEDIR=<copy>/GameData/System/ GEO_01A.ctm -SERVER
```

Saves and settings go to `~/.local/share/aiwha` on Linux and `%LOCALAPPDATA%\aiwha` on Windows. `AIWHA_*` environment variables turn on the development aids, each described where it is read in `src/Port`.

## Code requirements

- The code must not depend on pointer size. Script bytecode stores object and name references as 4-byte indices. The Xbox allocators in `src/Core/Src/FMallocXbox.cpp` are an exception, and the port does not use them.
- Open game files through the file manager. It finds them whatever the case of their names.
- Mark what differs from the original with a `port:` comment.
- Never commit game files, or anything that contains parts of them. Leaked engine source must not be used.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | C++, one directory per Unreal module |
| `src/Port` | The port: what the engine needs from the host, and the hosts' backends |
| `src/XboxDrv` | Xbox client, viewport and movie player, not used by the port |
| `src/TextRows` | Ghidra decompiler output compiled as C, not linked |
| `config/` | Hashes of the game files and the Python packages the tools need |
| `docs/` | Findings on the engine, classes and file formats |
| `tools/` | Setup, extraction, analysis and code generation scripts |
| `symbols/` | Function, class and native names recovered from the Xbox executable |
| `progress/` | The Xbox executable's functions and which are finished |
| `scripts/` | Decompiled UnrealScript, generated locally and ignored by git |
