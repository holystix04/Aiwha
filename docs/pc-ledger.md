# The PC ledger

This project's source was decompiled from the Xbox executable. The ledger records which
functions of the PC release behave like their Xbox counterparts, and which ones the port
has to take from the PC version.

It lists every function of the PC binaries in `progress/pc/<binary>.csv`, matched to the
Xbox executable where possible. `README.md` shows the totals.

## Running it

```
tools/pc_functions.sh                      # once per machine, about 20 minutes
python3 tools/pc_ledger.py --readme        # about a minute
python3 tools/pc_ledger.py --show engine:10360ac0
```

- `tools/pc_functions.sh` uses Ghidra to list the functions of each PC binary. It writes
  the lists to `~/.cache/aiwha/pc/functions`, and those lists are not committed. It first
  runs `tools/unpack_pc_exe.py`, since the game's exe is packed.
- `tools/pc_ledger.py` writes the ledger and updates the table in `README.md`.
- `--show` prints what was compared for one function, using its PC address, beside its
  Xbox counterpart.

Both need the game files to be set up with `tools/setup_env.py`. They also need the
`capstone` package that the setup installs into `~/.cache/aiwha/venv`, so run the ledger
with that environment's Python.

## Statuses

| Status | Meaning |
|---|---|
| `same` | It does what its Xbox counterpart does, so our source stands. |
| `review` | It has an Xbox counterpart, but the code differs in a way that may matter. Or our source has it and no Xbox function matched. A person has to look. |
| `changed` | Set by a person: it really differs, and our source needs the PC behaviour. |
| `new` | No Xbox function matches it, and our source does not have it. |
| `inline` | A function from our headers, or one the compiler generates (copy constructor, `operator=`), that the Xbox build inlined everywhere. This includes PC functions whose matched callers only match their Xbox counterparts once the function is inlined into them. |
| `replaced` | It is in a binary the port replaces with its own code: `d3ddrv.dll`, `windrv.dll`, `alaudio.dll` and `gamespymgr.dll`. |
| `library` | Exception-handling funclets, import thunks, the C runtime's start-up code, and the D3DX library in the exe. |

To record a decision about a function, add a row to `progress/pc/reviewed.csv` with its
binary, its address, the new status and a note. That row overrides the tools on every
later run.

## The game's exe

`SWRepublicCommando.exe`, and its identical copy `TestApp.exe`, are packed with PECompact 2.
The packer compresses the sections and leaves a small loader that unpacks them in memory.
`tools/unpack_pc_exe.py` runs that loader in the `unicorn` emulator and rebuilds the original
PE from the result, in about a second:

```
~/.cache/aiwha/venv/bin/python tools/unpack_pc_exe.py
```

- It reads the copy `tools/setup_env.py` made and writes
  `~/.cache/aiwha/pc/unpacked/SWRepublicCommando.exe`. It needs neither Wine nor Steam.
  The result is the game's code, so never commit it.
- The loader records the original entry point, import directory and sections, so those are
  restored exactly. Section names are not recorded: `.data1` and `.rsrc1` are made up.
- After unpacking, the loader asks Steam whether the player owns the game (`steam.dll`,
  `SteamIsAppSubscribed`). That check decrypts nothing. The emulator stops when the loader
  reaches it, and the unpacked copy does not contain it. The copy is for reading, not for
  playing: run the original to play.
- The tool checks the hash of what it made, so every machine reads the same addresses.

Like the DLLs, the exe keeps its `guard()` blocks, which name its larger functions. It holds:

| Addresses | Contents |
|---|---|
| `10901000`–`10907270` | The Windows launcher: start-up, main loop, splash and safe mode windows, the log window's console commands |
| `10907270`–`1090bc48` | `FConfigCacheIni`, the ini files. `engine.dll` has its own copy of much of it. |
| `10908690` | `WinMain`, in among the ini code |
| `1090bc48`–`1094026a` | D3DX 8, with its copies of libjpeg, libpng and zlib. The game uses it for one call, which loads the logo for the video card test. |
| `10940a6c`–`10942200` | The C runtime's start-up code and the exception handlers |

**Start-up.** `WinMain` picks the language from Windows' locale, and hands its command line to
the game if one is already running. It calls `appInit`, shows the splash, sets up the video
settings, opens the log window, applies `-640x480` and the like, and then calls `InitEngine`,
which loads and starts `UGameEngine`. `-EXEC=` runs a console command before the main loop.

**Video settings.** `SetInitialConfiguration` (`109040b0`) acts when the video card is not the one
named in `[VideoSettings] VideoCard`. It measures the card's memory and speed, picks one of the `GraphicsQualityLowest` to `GraphicsQualityHighest` sections, and copies its values into
`[WinDrv.WindowsClient]`. A section named after the card, if it has `BloomQuality`, is used instead.

**Main loop.** `MainLoop` (`10906dc0`) calls `MessagePump` (`10906020`) until the game exits.
Each pass ticks the engine with the time since the last one. If
`UEngine::GetMaxTickRate` sets a limit, it then sleeps to keep to it, which the Xbox loop does
not do. Last, it handles Windows messages.
`-BENCHMARK`, `-SECONDS=`, `-FIXEDFPS=` and `-RECORDMOVIE` also live here. Our loop sleeps the
same way and takes `-FIXEDFPS=`. The other three need the stats and screenshot code, and are not ported.

**Saves.** The exe has no code for saved games or profiles. It does decide where settings go.
`FConfigCacheIni::Find` (`10909080`) reads an ini file from `System`, and then again from the
folder in `GGlobalSettingsPath`, or `GCurrProfilePath` for `User.ini`. `FConfigFile::Write`
(`10907a80`) writes only to those folders, and does not write `User.ini` when there is no
profile. Our source does the same, with the Xbox build's `GSystemIniDir` and `GUserIniDir`.

## How functions are matched

The two builds came from the same source with the same compiler (Visual C++ 7.1, build
3077), but with different settings. The matcher works in passes:

1. **Names.** The PC DLLs export about 14,000 decorated names. They also keep their
   `guard()` blocks, whose exception handlers report the function's name, which names
   most unexported functions too. These names are compared with the Xbox names in
   `progress/done.txt` and `symbols/`. Overloads are settled by which candidates are
   most alike. The Xbox linker folded overloads whose code came out identical, such as
   `AMenuBase::DispatchCallback`'s `INT` and `FName` versions, into one function. The PC
   keeps them apart, so a PC overload with the same instructions as a paired one gets
   the same Xbox function.
2. **Vtables.** The PC DLLs export each class's vtable, and `symbols/class-symbols.csv`
   has the Xbox ones. 425 of the 435 classes found in both have the same number of
   slots, and the matcher pairs those slot by slot.
3. **Calls.** Where a matched function calls unmatched ones, and the calls on both sides
   sit between the same matched calls, the callees are paired.
4. **Strings.** A string that exactly one function uses on each side pairs those two
   functions.
5. **Fingerprints and similarity.** Unmatched functions whose features are identical
   and unique on both sides are paired, and then the closest pairs among those sharing
   rare constants.

Passes 3 to 5 repeat until nothing new is found.

## How a pair is judged

`tools/codefeat.py` reduces each function to what does not depend on how it was compiled:

- the functions it calls, in order;
- the vtable offsets of its virtual calls;
- the field offsets it reads and writes;
- its constants and floats;
- the strings it uses;
- how many bytes of arguments it pops.

It follows control flow from the entry. That leaves out the PC build's exception handlers.
It also ignores the stack, and the PC build's exception frame.

The builds differ in ways that affect these features, and the comparison allows for them:

- **Inlining.** The PC DLLs can't inline what they import from each other, and the two
  builds inline different things anyway. So callees under 64 bytes are compared as if
  inlined on both sides. Callees under 256 bytes that the other side has no call for
  are treated the same way.
- **Code generation.** Some constructs compile differently in the two builds:
  - `lea r, [x*8]` versus `shl r, 3`;
  - a byte test versus a dword test of the same flag;
  - a float pushed as an immediate versus one loaded from memory, by an x87 or an SSE
    instruction, or made with `fld1`;
  - a field reached through a pointer the code moved first.

  Each of these is normalised.
- **Registers.** One build keeps a constant's value or address in a register where the
  other loads it again, so floats and strings are compared by which ones appear, not how
  often. `0.0` and `-0.0` are left out, since both builds often make them without a
  constant (`xorps`, `fldz`, `fchs`).
- **Assertions.** Strings that name source files come only from the PC build's
  assertions, so they are ignored.

A pair is `same` when its strings, floats, calls, virtual calls and argument bytes all
agree, and at least 60% of its field offsets and constants do. Destructors and the
constructors `DECLARE_CLASS` makes are judged on their strings and floats alone, since
most of their code is written by the compiler. An unexported destructor has no name on
the PC, so when the name or vtable pass found the pair, the Xbox function's name decides.

Floats loaded by SSE instructions or `fld1` are used only to judge a pair, not to find
one. Used to find pairs too, they cost three correct ones between near-twins such as
`UHelmet::DrawDetonateText` and `DrawReviveText`.

### How far `same` can be trusted

Pairing each virtual function with its vtable neighbour gives about 14,000 wrong pairs.
For functions of 40 bytes or more, six different wrong pairs were judged `same`. Five
are near-twins: `ToLocal`/`ToWorld` compute the same matrices in opposite order, and the
`GetEncroachExtent`/`GetEncroachCenter` pair are tiny. The sixth is `ADoor::PrePath`
against `ADoor::PostPath`, which really differ. The name and vtable passes pair all of
these correctly, so the risk is mostly in pairs found by the other passes. A mismatched
small constant can also hide among enough agreeing ones.

Rightly paired functions can also be wrongly judged `same` when they differ only in a
constant or a call to an empty function. Three of these turned up in the PC controls:
`UObject::execIsOnConsole` returns 0 instead of 1, `AMenuBase::CheckPlatform` hides the
console's widgets instead of the PC's, and `AMenuBase::execHandleInputMouseMove` calls a
`HandleMouseMove` that is empty on the Xbox. Platform checks like these are worth reading
by hand.

`review` is deliberately broad. Most review rows are build differences the comparison
does not model, not real changes. The column `how` says what differed, for example
`calls 5/4` or `floats -4.0`.

## Other output

`progress/pc/xbox-names.csv` lists Xbox functions whose PC counterpart has a different
name, from an export or a guard block. Many of the Xbox names were inferred by hand, and
the PC name is usually the real one. For example, Xbox `UHelmet::ForgetActor` is
`UHelmet::ActorDestroyed` on PC. These are suggestions, so check each pair before
renaming: matches found by calls or similarity can be wrong.

## Next

- Work through `review`, starting with `ctgame.dll`, `ctmarkers.dll` and `gameplay.dll`.
  These hold the squad and enemy behaviour.
- Write the `new` gameplay functions. Many large `new` functions in `engine.dll` are
  editor or build tools that the game never calls, such as `ABrush::OldBuildCoords`,
  `UStaticMesh::Build` and `UTexture::CreateMips`. Some, like `ATerrainInfo::Render`
  and the light map scene nodes, belong to the PC renderer, which the port replaces.
- In the exe, the ini code is worth reviewing first, since it decides how settings are saved.
  Most of its `new` rows are the launcher's Windows parts, which `src/Launch` and `src/Port`
  replace. What the port's launcher may still want from them is the limit on the tick rate,
  which matters most for a server, and the choice of video settings on the first run.
- Most unnamed `new` code has no `guard()` block. That includes much of the Karma
  physics library, and its PC build lines up less well with the Xbox one.
