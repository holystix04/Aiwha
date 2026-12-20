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
  the lists to `~/.cache/aiwha/pc/functions`, and those lists are not committed.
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
| `library` | Exception-handling funclets, import thunks, the C runtime's start-up code. |

To record a decision about a function, add a row to `progress/pc/reviewed.csv` with its
binary, its address, the new status and a note. That row overrides the tools on every
later run.

`SWRepublicCommando.exe` is packed: its code is stored encrypted and only unpacks in
memory. It can't be read here, and the port has its own launcher anyway.

## How functions are matched

The two builds came from the same source with the same compiler (Visual C++ 7.1, build
3077), but with different settings. The matcher works in passes:

1. **Names.** The PC DLLs export about 14,000 decorated names. They also keep their
   `guard()` blocks, whose exception handlers report the function's name, which names
   most unexported functions too. These names are compared with the Xbox names in
   `progress/done.txt` and `symbols/`. Overloads are settled by which candidates are
   most alike.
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
  - a float pushed as an immediate versus one loaded from memory;
  - a field reached through a pointer the code moved first.

  Each of these is normalised.
- **Assertions.** Strings that name source files come only from the PC build's
  assertions, so they are ignored.

A pair is `same` when its strings, floats, calls, virtual calls and argument bytes all
agree, and at least 60% of its field offsets and constants do. Destructors and the
constructors `DECLARE_CLASS` makes are judged on their strings and floats alone, since
most of their code is written by the compiler.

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
- Most unnamed `new` code has no `guard()` block. That includes much of the Karma
  physics library, and its PC build lines up less well with the Xbox one.
