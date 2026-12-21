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
python3 tools/pc_ledger.py --show engine:10360ac0 core:10101200
```

- `tools/pc_functions.sh` uses Ghidra to list the functions of each PC binary. It writes
  the lists to `~/.cache/aiwha/pc/functions`, and those lists are not committed. It first
  runs `tools/unpack_pc_exe.py`, since the game's exe is packed.
- `tools/pc_ledger.py` writes the ledger and updates the table in `README.md`.
- `--show` prints what was compared for a function, using its PC address, beside its
  Xbox counterpart. Give it several to see them all from one run of the ledger.
- `--unlisted` counts the code that gets no row (see "What the game reaches").
- `--redundant` lists the rows of `progress/pc/reviewed.csv` that the code-shape rules
  (see `inline` below) settle the same way by themselves, so the hand row can go.

Both need the game files to be set up with `tools/setup_env.py`. They also need the
`capstone` package that the setup installs into `~/.cache/aiwha/venv`, so run the ledger
with that environment's Python.

**A row's size** is the sum of the function's pieces. The compiler puts some pieces elsewhere: the
code around a `catch` block, or a branch it takes to be rare. For 829 rows (603 of them in
`engine.dll`, such as `TArray::Realloc`) the address plus the size therefore passes the start of the
next row. Those sizes are right, and no two functions share a byte. One more row passes the next for
another reason: `11125610` in `windrv.dll` is a table in the code that a pointer in data makes look
like a function.

## Statuses

| Status | Meaning |
|---|---|
| `same` | It does what its Xbox counterpart does, so our source stands. |
| `review` | It has an Xbox counterpart, but the code differs in a way that may matter. Or our source has it, no Xbox function matched, and the game reaches it. A person has to look. |
| `changed` | Set by a person: it really differs, and our source needs the PC behaviour. |
| `new` | No Xbox function matches it, our source does not have it, and the game reaches it: still to write. |
| `unused` | As `new`, or as an unmatched function our source has, but nothing the game runs reaches it. Either nothing reaches it at all, or only the editor does, or only the binaries the port replaces do. The `how` column says which. |
| `inline` | A function from our headers, or one the compiler generates (copy constructor, `operator=`, the static constructor `IMPLEMENT_CLASS` makes), that the Xbox build inlined everywhere. This includes PC functions whose matched callers only match their Xbox counterparts once the function is inlined into them. With no Xbox counterpart, a few kinds are `inline` by name alone: an instance of one of our templates (`TArray`, `TMap` and the like); `StaticClass`, `StaticPackageName` and `operator new`, which `DECLARE_CLASS` writes; a compiler-generated destructor; and `Class::X` where our headers declare `Class::eventX`, the event wrapper. An unnamed function with no Xbox counterpart is also `inline` by its code's shape: a vector or scalar deleting destructor; a trivial body of up to 12 bytes (`ret`, or a constant returned); a jump thunk of up to 8 bytes; a forwarder that passes the call on to a member's virtual; one only exception unwinding calls; and the two start-up initialisers `IMPLEMENT_CLASS` makes, one that only stores the class into its exported `autoclass` pointer and one that only stores the native table and jumps to `RegisterNatives`. Hand rows the shape rules settle the same way are redundant: `--redundant` lists them. |
| `replaced` | It is in a binary the port replaces with its own code: `d3ddrv.dll`, `windrv.dll`, `alaudio.dll` and `gamespymgr.dll`. Also set by hand on engine code only the PC's renderer needs, which the port's renderer does its own way: the light map scene nodes, the fluid surface's and frame grid's vertex fills, the vertex streams, `FRenderInterface` and the null render device (see `docs/pc-renderer.md`). |
| `library` | Exception-handling funclets, import thunks, the C runtime's start-up code, the destructors of global objects that start-up code registers with `atexit`, and the D3DX library in the exe. |

What the port does in place of the replaced DLLs is compared with the PC in `docs/pc-renderer.md` (`d3ddrv.dll`) and
`docs/pc-audio-input.md` (`alaudio.dll` and `windrv.dll`).

The code-shape rules can hide two kinds of real difference:

- **A trivial body can be an override our class lacks.** The base's body may return
  something else. Guarding against this, the rules only see functions left unmatched.
  For the 427 classes whose vtables have as many slots as the Xbox's, every slot,
  trivial or not, is paired with its Xbox counterpart first. That leaves the 8 classes
  whose slot counts differ, and vtables that are not exported. Their trivial-bodied
  slots need checking by hand against our classes.
- **Only unwinding calls a function.** That is right for the destructors of locals our
  headers have, and wrong for a class our source lacks altogether. Core's
  `FClock::~FClock` is the known case. It is named, and the rules only look at
  unnamed functions, so its `new` row stays.

Whether our source has a function comes from `tools/srcindex.py`, a rough reader of our
`.h` and `.cpp` files that lists what they define: members by `Class::Name`, free functions
by their name and also by their parameter types, so that `Parse`'s dozen overloads are told
apart (`Parse(char const *, char const *, unsigned long &)` is ours only if we define
`Parse(const TCHAR*, const TCHAR*, DWORD&)`; our typedefs are spelled out as the PC's
names spell them). Members carry no parameters, apart from a default constructor and a
copy constructor or assignment. `python tools/srcindex.py NAME...` shows what it found.

To record a decision about a function, add a row to `progress/pc/reviewed.csv` with its
binary, its address, the new status and a note. That row overrides the tools on every
later run.

Where the tools pair a function with the wrong Xbox function, or miss its counterpart,
add a row to `progress/pc/pairs.csv` with its binary, its address, the Xbox address and a
note. The pair is made before any pass, so the rest of the matching builds on it. An empty
Xbox address says the function has no counterpart, and no pass will pair it.

## What the game reaches

A function is `unused` rather than `new` when no path leads to it from what the game runs.
The ledger builds the graph over all the PC binaries:

- **Edges:** direct calls and jumps, calls through imports (including `call reg` after
  `mov reg, [__imp_X]`), and pointers to functions inside code, which the relocation table
  lists (a callback pushed as an argument, a vtable stored by a constructor).
- **Roots:** pointers to functions in data, such as vtables, native function tables,
  static initializer lists and exception tables. Also each binary's entry point, every
  exported `exec` native, and whatever the binaries the port replaces import.

A pointer in code counts for the function that code belongs to: the listed function before it,
unless new code starts between the two, on 16 bytes after padding. Such code has no row because
nothing leads to it, so its pointers lead nowhere either.

The exe has no relocations, so there every four bytes of a function's code and every aligned word
in data that equal a function's address count instead.

- **Editor only.** The editor's roots are counted apart: the vtables of `UEditor*`,
  commandlet, factory, exporter and brush builder classes, and the editor's virtual
  functions (`PostEditChange`, `PreEditChange`, `PostEditMove`, `PreEditUndo`,
  `PostEditUndo`, `CheckForErrors`, `RenderEditorInfo`, `RenderEditorSelected`). A
  function only they reach is "only the editor reaches it".
- **Replaced binaries only.** A function only the replaced binaries' imports reach
  (`d3ddrv.dll`, `windrv.dll`, `alaudio.dll`, `gamespymgr.dll`) is "only the binaries the
  port replaces reach it".

A virtual function counts as reached whenever its vtable is, since what calls it through
the vtable can't be followed.

On the 54 `ctgame.dll` functions its reviewer had found by hand to be exported but never
called, or editor only, the graph agreed on all 54. Those rows are now `unused` in
`reviewed.csv`.

The function lists come from Ghidra, which misses functions that only a data pointer
reaches, such as the methods of classes whose vtables are not exported (the AI's move
modes), or that code only names as an address (a callback pushed as an argument, a
function pointer stored into a structure). A relocated pointer to code that no listed
function covers, aligned on 16 bytes as the builds start functions, is added as a function
when it lies in data, or in code as an instruction's immediate operand (`push`, `mov r, imm`,
`mov [mem], imm`). Other relocated words in code are jump tables and the like, and what is
not aligned is an exception handler's unwind code. In the exe any `push` or `mov` of such an
address counts.

Ghidra also takes code that is only jumped to (a tail call, or the jump behind a
this-adjusting entry) for a part of the function that jumps, or lists it nowhere. The ledger follows
the calls and jumps of every listed function to code that none covers, and from there on, and adds
what starts on 16 bytes after padding or a return and looks like a function. A block that ends with
an epilogue, uses the frame of a function around it or jumps back into one is a piece of that
function. Where Ghidra lists the target as a piece of the function that jumps to it, it stays one:
`qh_settempfree_all` (`105d6040`) is in `qh_freebuild`'s row. This and the wider search for
addresses in code added 52 rows on 2026-12-21: 19 in `engine.dll`, 14 in the exe, 9 in
`d3ddrv.dll`, 10 in `windrv.dll` and none elsewhere. `docs/findings.md` says what they are.

A function whose address is pushed just
before a call to `atexit` (or `_onexit`) is the compiler's destructor for a global object, so
it is `library`.

**Code without a row.** 8,356 functions (350,525 bytes) get none, because no listed function calls
them, jumps to them or points at them:

| Binary | Functions | Bytes |
|---|---:|---:|
| `core.dll` | 839 | 21,792 |
| `engine.dll` | 5,708 | 204,717 |
| `ctgame.dll` | 339 | 8,641 |
| `ctmarkers.dll` | 33 | 910 |
| `gameplay.dll` | 34 | 704 |
| `ipdrv.dll` | 118 | 2,929 |
| `xgame.dll` | 95 | 2,632 |
| `xinterface.dll` | 133 | 3,295 |
| `SWRepublicCommando.exe` | 89 | 15,966 |
| `d3ddrv.dll` | 223 | 14,809 |
| `windrv.dll` | 554 | 62,263 |
| `alaudio.dll` | 73 | 4,209 |
| `gamespymgr.dll` | 118 | 7,658 |

`--unlisted` counts them, in about 10 seconds: every address on 16 bytes, after padding or a return,
that lies in no listed function, looks like the start of one by the rules above and does not hold a
jump table. The size runs to the next start, without the padding. Most are small functions of the
headers and templates that the compiler wrote out and the linker kept. They have no
row because the game cannot run them, and a listed `unused` function may have such code as its
only caller.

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

## The two builds of the DLLs

The Steam release ships the game's DLLs twice: in `GameData/System`, beside the exe, and in
`GameData/System-Scalar`. The second folder holds the same 14 DLLs, from `core.dll` to `xinterface.dll`,
and no exe or ini. Each of them differs from its namesake in `System`. Their debug-info paths name a
release build made without SSE, and `System`'s name the plain release build.

**Which one runs.** The game always starts `System/SWRepublicCommando.exe`: Steam's install script and
the launcher's `Launcher.xml` both name that path. Windows loads a program's DLLs from its own folder
first, so the `System` build is what runs.
- **No setting loads the scalar folder.** Nothing in the exe, the launcher's files or the ini files names
  it, and no switch or ini key loads it.
- **`-NOSSE` does not either.** `core.dll`'s `-NOSSE` only leaves SSE out of the processor features it
  logs.
- **The only way:** the scalar DLLs run only if someone copies them over `System`'s.
- **Who chose it once, probably:** the launcher's hardware plugin (`HardwareEx.lpg`), `LecSetup2.dll`
  and `syscheck.exe` each have an SSE check, but the Steam `Launcher.xml` does not ask for it. Most
  likely the retail installer used it to choose which folder to install. Its `Setup.exe` is not in the
  Steam copy, so that is not confirmed.

A PC of today, installed from Steam, runs the `System` build.

**The ledger's addresses are the `System` build's.** `tools/pc_functions.sh` and `tools/pc_ledger.py`
read `GameData/System`, and so does every address in `progress/pc/` and in the docs. The same
function sits elsewhere in the scalar DLLs. Karma's GJK test is at `105ce400` in `System/engine.dll`
and at `105aab90` in `System-Scalar/engine.dll`. In the `System` build, `105aab90` falls inside an
unrelated function.

**How they differ, where it has been seen.**
- **Float arithmetic:** the `System` build does its float arithmetic with SSE instructions in single
  precision (about 77,000 of them in `engine.dll`). The scalar build does all of it on the x87 unit
  (two SSE scalar instructions in all). The x87 unit keeps intermediate results in wider registers, so
  the same function can round differently in the two builds.
- **Karma's solver:** both builds carry Karma's packed SSE solver beside its plain one, and choose
  between them the same way (below).

**Karma's own choice.** Separately from the build, Karma picks its solver when a level's Karma world
is made (`engine` `105991b0`, by `1059b530`), from its own `cpuid` test. It takes the SSE solver
when all three hold:
- the vendor is `GenuineIntel` or `AuthenticAMD`;
- `cpuid` reports SSE;
- a test that the system supports SSE passes.

Otherwise it takes the plain x86 one, even in the `System` build. Intel and AMD processors of today
get the SSE solver. A processor that reports another vendor gets the plain one, for example Hygon,
VIA or Zhaoxin, or an emulator or virtual machine that reports its own vendor.

So "what the PC does" has one answer for a PC of today: the `System` build, with Karma's SSE solver
on Intel and AMD. There are two other answers, in the float rounding of any function and in Karma's
solver, only for scalar DLLs copied in by hand or for a processor of another vendor.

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
   has the Xbox ones. 427 of the 435 classes found in both have the same number of
   slots, and the matcher pairs those slot by slot. The PC builds have no RTTI, so
   nothing lies between one vtable and the next, and not every vtable is exported. A
   vtable ends where an exported one starts, or at an address code stores (a constructor
   or destructor setting its object's vtable, a secondary `FExec` one included). Without
   that, `UHelloWorldCommandlet`'s ran on into `USystem`'s, so the editor seemed to be
   all that reached `USystem`'s destructor.
3. **Calls.** Where a matched function calls unmatched ones, and the calls on both sides
   sit between the same matched calls, the callees are paired.
4. **Strings.** A string that exactly one function uses on each side pairs those two
   functions.
5. **Fingerprints and similarity.** Unmatched functions whose features are identical
   and unique on both sides are paired, and then the closest pairs among those sharing
   rare constants.

Passes 3 to 5 repeat until nothing new is found.

These passes don't pair a function whose own name rules the Xbox one out: a constructor
or destructor with one of another class, which happens where the Xbox inlined this one
and calls its parent's, or an Xbox function that a differently named PC function already
has by name.

An Xbox function's body is read up to the next function, not only as far as the size
Ghidra gave it: Ghidra's size can stop at the end of a function's first chunk, as
`UGameEngine::LoadMap`'s does about 4 KB early. On the PC, Ghidra sometimes splits a
function where it jumps forward to its own continuation: at a loop head, or after each
`try` block of a `guard()`ed function, whose catch funclets sit between the block and the
code after it. A start that the function before ends by jumping to, with only padding
(`int3`, `nop`, `lea r, [r]`) and catch or unwind funclets between, and that does not
begin as a function does (with `push`, `sub esp`, `enter` or an `fs:` access), is merged
back into it, and the piece after it can be merged in turn. That joins 14, among them
`KWorldStep` and the seven pieces of `appPlatformInit`.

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
  are treated the same way. A small callee that both builds call stays a call, because
  folding it in can bring in its floats or virtual calls on one side only, where the
  other build folded a near-identical callee of its own. Where that model finds a
  difference, the comparison is run again with every small callee folded, and the pair
  is `same` if either finds none.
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
- **Merged calls.** One build calls a virtual function from two branches where the other
  merged the two calls into one, so virtual calls are compared by which slots are called,
  like floats and strings, and field offsets and constants by which ones appear.
- **Small offsets.** Offsets under 16 count only when both sides use them. Most are a small
  struct copied field by field, which the other build copies with `movs`, or an array's
  data and count reached through a pointer. So do "offsets" of 64 KB and more, which are a
  global's address and never the same in the two builds. The masks `0x1FFFFFFF` and `0xE0000000` of an
  array's packed count are ignored, since the builds also do that with shifts. The operand
  of `and`, `or`, `xor` or `test` is never read as a float: `0xC0000000` is -2.0.
- **Imported floats.** The PC DLLs import some float constants from each other, such as
  core's `NEAR_CLIPPING_PLANE`, where the Xbox loads its own copy. A load through such an
  import counts as that float.
- **Class registration.** Each `IMPLEMENT_CLASS` builds the class's empty `FGuid` on the
  stack on the PC, where the Xbox passes a static one, so that copy is left out.
- **`UClass` layout.** The PC's `UClass` has 0x20 more bytes before `ClassConstructor`, which
  `StaticConstructObject` calls like a virtual function. A PC call through `+0x100` and an Xbox
  one through `+0xE0` are taken as the same call. `UNetConnection` is 4 bytes smaller on the
  PC and `UNetPendingLevel` 8 bytes, so their registrations stay in review.
- **Assertions.** Strings that name source files come only from the PC build's
  assertions, so they are ignored.
- **Tail calls.** A function that ends by jumping through a vtable slot (`jmp [reg+slot]`)
  makes a virtual call there, so the jump counts as one.
- **Event wrappers.** The PC keeps most `eventX` wrappers out of line, where the Xbox inlines
  them into their callers. A PC function whose only calls are `ProcessEvent` and the `FName`
  and `FString` code around it, and whose one string is the event's name, is `same` when the
  Xbox function uses that same string and no other: the rest of the difference is the
  wrapper's code, inlined on one side only.
- **Floats that look like text.** Some float constants' bytes are printable: 0.95 is
  `33s?`. Constants loaded by x87 or SSE instructions are read as floats before strings.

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

The ledger compares the PC with the Xbox, not with our source. Reading `engine.dll`'s
review rows by hand turned up nine functions where our source differs from both builds,
such as `APawn::physFlying` passing `bFluid` 0 to `calcVelocity` where both pass 1, and
`execGetMapName` finding the current map without regard to case. A row marked `same` says
nothing about our source.

A decompiled listing hides how a float becomes an integer: `cvtss2si` looks like a plain
cast. Read the disassembly around it. With `0x3f80` loaded into `mxcsr` first it rounds down
(`appFloor`), without that it goes to the nearest (`appRound`), and a call to `_ftol2`
truncates (a cast). Ten functions had `appRound` where both builds round down or truncate.

`review` is deliberately broad. Most review rows are build differences the comparison
does not model, not real changes. The column `how` says what differed, for example
`calls 5/4` or `floats -4.0`.

## Lost overrides

The Xbox linker merges functions whose code is identical. A PC class can override a virtual
with code that matches another class's function, so its row reads `same` while our class
never declared the override and inherits its base's. `--overrides` lists these: for each
exported PC vtable, it compares each slot with the same slot in the nearest ancestor that
has a vtable, and reports the slots where our class, and every class between it and that
ancestor, leaves the virtual undefined. It skips:

- deleting destructors;
- bodies identical to the base's, or that only call the base's;
- slots where both functions pair with one Xbox function and read alike;
- methods our source defines under another name, found by the Xbox address noted on them.

`progress/pc/classes.csv` maps a PC class to ours where the names differ. For each mapped
class, every virtual the PC class defines itself must be on our class, under the PC's name
or with its Xbox address noted there.

`progress/pc/overrides.csv` settles the rest that the game does not need, with the reason.
Every run of the ledger counts what is left in its summary, so the count also lands in
README.md. While any are left, the run lists them and ends with an error after writing its
files. A row of `overrides.csv` that no longer matches a lost override is an error too.

The first run found 76: 61 in `engine.dll`, 5 in `core.dll` and 10 in the game DLLs. Now
none are left.
- `engine.dll`: 21 were written. Three of them changed what the game does:
  - `USoundMultiple::Destroy` unregistered the multisound. Its handle is its rendered
    member's, so this freed that member's buffer.
  - `UScriptedTexture::GetRenderInterface` returned none, so the renderer had no texture
    for a material showing a scripted texture.
  - `UClient::PostEditChange` is how `SET` and a config reload apply the client's
    settings: it clamps and applies gamma, re-uploads textures and saves.

  37 are settled as editor-only or unreachable. Three turned out to be the same Xbox
  code compiled twice.
- `core.dll`: `FArchiveCountMem::GetResourceObject` was written; OBJ MEM had been counting
  no render resources. The three `Link`s and `UPackage::Destroy` are settled.
- The game DLLs: #56 wrote six (`UStateMarkerAttack::OnResume`, three `OnShutdown`s,
  `UStateBerserk::ProcessStimulus`, `UxUtil::LanguageChange`). Two are settled, and
  `AMenuBase::NativeDrawMenu` is noted on ours. `UStateMarkerAttack::DebugColor` turned out
  to be the base's code compiled again.

72 PC classes with a vtable were left out at first, because our source declares no class
of that name with a base the check could compare against:

- **Roots and interfaces our source declares; nothing is inherited, so nothing can be
  lost (17).** `UObject`, `FArchive`, `FOutputDevice`, `FExec`, `FFileManager`,
  `FTransactionBase`, `FRenderInterface`, `FRenderResource`, `FSceneNode`,
  `FAbstractSource`, `FListener`, `FNetworkNotify`, `FMovie`, `CDKeyResponseInterface`,
  `HActor`, `HTerrain`, `FInternetLink`.
- **The editor's (29).** `UTerrainBrush` and its 12 brushes, `FTerrainTools`,
  `FMatineeTools`, the hit proxies (`HHitProxy`, `HBspSurf`, `HCoords`, `HMaterialTree`,
  `HMatineeAction`, `HMatineeScene`, `HMatineeSubAction`, `HMatineeTimePath`,
  `HTerrainToolLayer`) and `FHitObserver`, `FNotifyHook`, and the light map scene nodes
  (`FLightMapSceneNode`, `FPointLightMapSceneNode`, `FDirectionalLightMapSceneNode`).
- **The PC's platform layer, which `src/Port` replaces (13).** `FALAudioStream`,
  `FALAudioStreamOgg`, `WWindowsViewportWindow`, `GameSpyCDKeyResponseInterface` (in four
  binaries), `FMalloc`, `FThrowOut`, `FLogOutError`, `FNullOutError`, `FErrorOutError` and
  `FOutputDeviceAnsiError`.
- **Made by the game (12).** Ours is the port renderer's own class, or the same code under
  another name:
  - The port renderer has its own classes for the PC renderer's `FVertexPool`,
    `FAnimMeshVertexStream`, `FStaticMeshUVRawStream`, `FScriptedPortalSceneNode` and
    `FRaw32BitIndexBuffer`.
  - Neither build constructs `FCollisionHash`: both make the octree.
  - `UProfileManager` is our `FProfileManager` and `FPathingStatistics` is our
    `FPathStats`. `FFrameGrid` is the code of our `FDistortionGrid`. `UBitMatrix`,
    `FBezier` and `FFrustumQuery` are code without a class in ours.

  Four of them are mapped in `classes.csv`: `UProfileManager`, `FPathingStatistics`,
  `FFrameGrid` and `FFrustumQuery`. That check finds nine slots, all already matched by
  hand: seven `UProfileManager` methods that ours names differently (`NewProfile` is our
  `Create`, for example) or that are empty, `FFrameGrid::Tick` (our `Update`) and
  `FPathingStatistics::DebugOutputSelf` (our `Dump`). They are settled in
  `overrides.csv`, with the name ours uses.
- **`FArchiveDummySave` (1).** Only its vtable is left in the PC; every row of it is
  inline.

## Fault lists

`same` says nothing about our source, and reading a function twice still misses faults that
look right on the page. Some classes of them can be listed by a script instead, from the
machine code or the decompiled code of every matched function, and each entry then checked
against ours. The scripts print the game's code, so they are not in the repository. This is
what each one looks for, so that it can be written again:

- **Sums in 16 bits.** Every add, subtract, shift or multiply on a 16-bit register or
  memory operand, and every sign or zero extension of a 16-bit result. Ours is wrong where
  it does the sum in 32 bits and then compares or halves it.
- **Unsigned compares.** Every `ja`, `jae`, `jb` or `jbe` after an integer `cmp`, less the
  ones that compare addresses, bound a switch or walk an array. Ours is wrong where the
  same value is signed and can be negative or zero.
- **Values that are not numbers.** Every division or inverse root whose operand was not
  compared with a constant before, followed by the float compares its result reaches. A
  compare with a value that is not a number leaves `jae` and `ja` untaken and `jb` and
  `jbe` taken. Ours is wrong where `!(a > b)` is written as `a <= b`, or the other way
  round. A divisor compared only with another variable still counts as unchecked.
- **Flag bits.** Every bit a function tests or sets in a flag word, by the name our class
  layout gives it, against the names our function and what it calls mention; then the same
  the other way round. A bit that is on one side only is an entry.
- **The wrong object.** Every member read and every call the PC makes through a named
  object (`Pawn`, `Enemy`, `Anchor`), with local variables traced back to the member they
  were read from, against the same pairs in ours; then the other way round. A member that
  ours reaches, but never through that object, is an entry.

| Class | core | engine | xinterface | xgame | gameplay | ipdrv | ctgame | ctmarkers | Checked | Wrong |
|---|---|---|---|---|---|---|---|---|---|---|
| Sums in 16 bits | 22 | in #87 | 0 | 0 | 0 | 2 | in #87 | in #87 | all | 2, in #87 |
| Unsigned compares | 19 | 19 | 3 | 1 | 0 | 0 | 0 | 0 | all | 0 |
| Not a number | 1 | 173 | 23 | 0 | 0 | 0 | 15 | 0 | all | 18 functions |
| Flag bits, PC only | 44 | 51 | 0 | 0 | 0 | 0 | 6 | 0 | all | 0 |
| Flag bits, ours only | 2 | 39 | 16 | 0 | 0 | 0 | 16 | 2 | all | 0 |
| Wrong object, PC only | 7 | 116 | 8 | 0 | 1 | 6 | 107 | 6 | all | 1 |
| Wrong object, ours only | 5 | 178 | 15 | 1 | 0 | 19 | 79 | 2 | all | 0 |

What they leave out:

- A function our source has under another name, unless its comment or the ledger's note
  gives the PC address. For flag bits that was 335 functions, about half of them library
  code, constructors and destructors.
- An object the script cannot name: a parameter, the result of a call, or a structure the
  decompiler has no type for. In the two DLLs with the game's own code, half the uses have a
  name. In `engine.dll` it is about one in seven, and nearly half are through `this`.
- A member that ours names nowhere in the function. There are about 1,300 of these, nearly
  all of them calls the decompiler only knows by their slot, or by the name another class has
  for that slot. They were looked through by name, not one by one.

The 18 functions matter only at the edges: a light whose inner radius is its radius, a scene
action that takes no time, a panner without a rate, a throw without speed. The wrong object
was `ASquadMarker::GetMarkerSpotLocation`, which asks the actor the marker is anchored to;
ours asked the marker itself.

## What was read

The ledger compares the PC with the Xbox, not with our source: where both do the same and ours was
misread, the row still says `same`. `progress/pc/read.csv` lists the PC functions our own source was
read against, with the pull requests that did it and the verdict:

| Verdict | Meaning |
|---|---|
| `as ours` | Ours does what the PC does. |
| `fixed` | Ours differed, and was written the PC's way. |
| `port:` | Ours differs on purpose. The row in `reviewed.csv` or `docs/findings.md` says why. |
| `not compared` | Opened and left undecided. It does not count as read. |

```
python3 tools/pc_read.py                          # read and unread, and the largest unread classes
python3 tools/pc_read.py --top 40 engine          # more classes, of one binary
python3 tools/pc_read.py --unread AActor engine   # the unread functions of a class
python3 tools/pc_read.py --add 104 "as ours" engine:1043fb30 engine:10562040-10563740
python3 tools/pc_read.py --check                  # the file is sorted and agrees with the ledger
python3 tools/pc_read.py --merge                  # settle a conflict in read.csv
```

- **Every pull request that reads our source against the PC adds its functions**, with `--add`. A range
  takes every row of the ledger inside it. A row that is there already keeps its old numbers and gets
  the new one too, and stays `fixed` if it was.
- **A conflict in `read.csv` is settled with `--merge`**, never by hand: several readers add rows to the
  one sorted file. Leave git's markers in it, run the command, then `git add`. It writes the rows of
  both sides, one for each function, with the pull requests of both and the higher verdict, and checks
  the result. `--merge OURS THEIRS` does the same with two copies of the file.
- "Code of the game" in the report is the `same` and `changed` rows, and the `inline` ones our source
  has a body for. Left out are what the compiler or a macro makes: constructors, destructors,
  `StaticClass`, class registration, event wrappers, instances of the container templates. A
  constructor with code of its own is therefore not counted. Karma's library inside engine.dll has a line
  of its own. Below the table stands how many more functions the PC's copy of it has than the Xbox's
  (status `library`), which are not in that line, and how many of those were read.
- The file was filled on 2026-12-21 from the descriptions of #60 to #102 and the notes in
  `reviewed.csv` that say ours was compared. Functions only named in an older description, without an
  address, are missing, so some that count as unread have been read once. A name in a list is no
  proof of a careful reading either: second readings found faults the first ones had passed.
- How good those older rows are was measured on 2026-12-21: 240 of the 2,299 `as ours` rows of at least
  16 bytes that rest only on pull requests before #106 were drawn at random and read again without
  looking at the first note. Three differed from the PC, none of them visibly in play: what an emitter
  keeps of a mesh without LOD models, the text of one load error, and a result nothing reads. That is
  1.3% (95% interval 0.3% to 3.6%), so about 29 of the 2,299 (6 to 83). Four more rows named functions
  our source does not have, which nothing in the PC game reaches; the 13 rows of that kind are `port:` now:
  constructors of `core.dll`, and mesh and skeleton helpers of `engine.dll`.
- The old rows were then read a second time, the largest first, again without looking at the first note:
  all of `engine.dll` (#140, #141, #142), the 300 largest that the sample had left of `ctgame.dll`, and those
  of at least 200 bytes of the other binaries (#145, #148). The count includes the sample and has every size,
  also under 16 bytes. "Old" means `as ours` on nothing but pull requests before #106.

  | Binary | Old rows | Read a second time | Changes the game | Text only | Not seen in play | Not read a second time |
  |---|---|---|---|---|---|---|
  | `engine.dll` | 1,012 | 1,012 | 1 | 11 | 10 | 0 |
  | `ctgame.dll` | 654 | 368 | 0 | 0 | 0 | 286, all under 200 bytes |
  | `core.dll` | 487 | 207 | 0 | 1 | 3 | 280, all under 200 bytes |
  | `xinterface.dll` | 166 | 107 | 0 | 0 | 0 | 59, all under 200 bytes |
  | `ipdrv.dll` | 72 | 48 | 0 | 0 | 0 | 24, all under 200 bytes |
  | `ctmarkers.dll` | 38 | 18 | 0 | 0 | 0 | 20, all under 200 bytes |
  | `xgame.dll` | 35 | 14 | 0 | 0 | 0 | 21, all under 200 bytes |
  | `d3ddrv.dll` | 4 | 3 | 0 | 0 | 2 | 1, under 200 bytes |
  | `windrv.dll` | 4 | 4 | 0 | 0 | 0 | 0 |
  | `gameplay.dll` | 3 | 2 | 0 | 0 | 0 | 1, under 200 bytes |
  | Together | 2,475 | 1,783 | 1 | 12 | 15 | 692 |

  The one row that can change the game is the emitter's, from the sample, though it was not seen to; none of
  the 1,543 rows read after the sample can. Most faults sit in the large functions of `engine.dll`: 13 in its
  300 largest, 7 in the next 300, none in the last 307. Of the rows under 200 bytes about 760 were read a
  second time, and four differed, none of them in what the game does.
  The seven rows of `d3ddrv.dll` and `windrv.dll` are code the port replaces, so there is no function to lay beside
  them; what they do was compared with the port's renderer and save folders. The two that differed are the
  driver's: the texture upload left out the smaller mips of cubemaps, which changes a few pixels at the edges of
  reflections, and the particle material's "modulated" style, which no emitter uses (see `pc-renderer.md`).
- **692 old rows were not read a second time**, and rest on one reading. At the measured rate (1 in 1,783
  changes the game, 95% interval up to 0.31%) that leaves none to two such faults in them. The rate comes
  from the other rows, not from a draw among these. All of these are under 200 bytes, which speaks for them: of
  the rows of that size read a second time four in about 760 differed, and none changed the game.
  `pc_read.py` keeps the record: a row was read a second time when its numbers are both
  below #106 and from #134 on.
- What the lists of one kind of fault cover (#102) is not in it. They look at one instruction pattern
  in every function, not at the function.

## The last digit of a float

Where the port does the PC's sums, its results are the PC's, but the last digit of a float can still differ.
How the PC gets that digit depends on the code:

- **SSE code** rounds every operation to a float, as the port does. Most of the game's own code is of this
  kind: of the functions of `engine.dll` outside Karma's library that do float arithmetic, 482 use SSE only, 53
  the x87 only and 175 both. What can still move the digit is the order in which three or more terms are
  added, which the PC's compiler chose anew for each sum.
- **x87 code** computes in 53 bits, a double, and rounds a value when it is stored. Karma's library is almost all
  of this kind. In the rest it turns up in square roots and inverse roots, points taken into another frame, and
  a few sums and divisions.
- **Estimated roots.** The PC's inlined vector lengths and normalisations take the processor's estimate of
  1 / sqrt and one Newton step, not the exact root. The estimate is the processor's own, so the PC's last digit
  is not the same on every machine. Ours takes the exact root (`appSqrt`, `appInvSqrt`).

**What the port matches to the last digit:** Karma's library, its solver (whose SSE build is single precision on
the PC too, with the same estimates), and the engine's own code around the physics step (see
[docs/findings.md](findings.md#the-engines-karma-code-to-the-last-digit)). Beyond those, only single functions
that a reader wrote out in double, in the PC's order or with the estimate (`appInvSqrtEst`), each with the PC's
address in a comment.

**What it does not:** everywhere else the last digit may differ, where the PC's code is x87, estimates a root or
adds in another order than the source reads. The readers judged that this does not change play. No place is known
outside Karma where that digit decides a branch that matters; nobody has searched for one.

## Other output

`progress/pc/xbox-names.csv` lists Xbox functions whose PC counterpart has a different
name, from an export or a guard block. Many of the Xbox names were inferred by hand, and
the PC name is usually the real one. For example, Xbox `UHelmet::ForgetActor` is
`UHelmet::ActorDestroyed` on PC. These are suggestions, so check each pair before
renaming: matches found by calls or similarity can be wrong.

## Next

- Work through `review`. `engine.dll` below `1047c050` is done; what is left above it is
  mostly the projectors, the scene nodes, coronas, the Karma glue and the emitters' vertex
  streams. `core.dll`, `ctgame.dll`, `ctmarkers.dll`, `gameplay.dll`, `xgame.dll` and
  `xinterface.dll` are done.
- `UProfileManager` and the save code were checked by hand with the saves work: 20 of
  `UProfileManager`'s rows are `same`, and four are still `new`.
- Write the `new` gameplay functions. `engine.dll` has 1,839 `new` functions (about 220 KB)
  against 2,550 `unused` ones (about 370 KB). The graph can't see that the port's renderer
  replaces the PC's, because the engine calls the PC renderer's code itself, so that code
  is sorted by hand into `replaced`; below `1047c050` that is done. What stays `new` there
  is 765 functions (about 57 KB): 92 named ones (about 14 KB), the largest
  `UHelmet::DrawPromptText` and `DrawTextInfo`, `FMemStats`, `FFrameGrid`, `FBezier::Evaluate`
  and the `FWaveModInfo` and `FSoundData` sound helpers, and 673 unnamed helpers.
- In the exe, the ini code is worth reviewing first, since it decides how settings are saved.
  Most of its `new` rows are the launcher's Windows parts, which `src/Launch` and `src/Port`
  replace. What the port's launcher may still want from them is the limit on the tick rate,
  which matters most for a server. The choice of video settings on the first run is in
  `PortSetInitialConfiguration` (`src/Port/Common/PortVideo.cpp`).
- Most unnamed `new` code has no `guard()` block. That includes much of the Karma
  physics library, and its PC build lines up less well with the Xbox one.
