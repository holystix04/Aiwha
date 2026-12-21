# Our source against the Xbox functions its comments name

The PC ledger (`docs/pc-ledger.md`) compares the PC's DLLs with the Xbox executable. It does not look at our source, so a function read wrongly from both builds passes it. `tools/source_check.py` compares our source with the Xbox: each function whose comment starts with its Xbox address (`// 0x0004a330`) is checked against the Xbox function at that address. The comment may sit on the definition or on the declaration.

## Running it

```
~/.cache/aiwha/venv/bin/python tools/source_check.py                      # counts per file
~/.cache/aiwha/venv/bin/python tools/source_check.py --by module          # or kind, function
~/.cache/aiwha/venv/bin/python tools/source_check.py --list --files src/CTGame
~/.cache/aiwha/venv/bin/python tools/source_check.py --list --functions '^(AController|APawn)::'
~/.cache/aiwha/venv/bin/python tools/source_check.py --list --kind constant callee --files Engine/Src/UnPhysic.cpp
```

What it needs:
- the Xbox executable at `~/.cache/aiwha/xbox/Default.xbe`, or under `$AIWHA_CACHE`, as `tools/setup_env.py` puts it;
- the python environment `tools/pc_ledger.py` uses (capstone).

It does not need the PC binaries. It takes about 40 seconds.

It reads, without changing them:
- `progress/functions.csv`, `progress/done.txt` and `symbols/*.csv`, for the Xbox's functions and names;
- the source tree under `src/`, or another checkout's with `--src`.

What it writes:
- Every row goes to `~/.cache/aiwha/source-check.csv`, or to `--report PATH`. That file quotes the Xbox executable's strings, so it stays out of the repository.
- With `--summary`, it also writes `progress/source/summary.md`: the counts per module and per file, with no strings.
- It writes no other files.

`--list` prints one row per line, sorted by file, line and kind:

```
<file>:<line>  <function>  <xbox address>  <kind>  <side>  <value>  (<detail>)
```

`side` is `xbox` for what the Xbox function has and ours lacks, and `ours` for the reverse.

## What it compares

| Kind | Compared |
|---|---|
| `string` | The string literals in our body (literals joined by whitespace are one string, as the compiler joins them) against the strings the Xbox function loads. |
| `callee` | The functions the Xbox function calls, by our name for the address or the Xbox tables' name, against the names in our body. In the other direction, the functions our body calls by qualified name or as free functions with a known address, against the Xbox's callees. A call on a named class (`UObject::Destroy()`) must match the Xbox's callee's class. |
| `constant` | Integer and float literals in our body against the Xbox function's immediates and float constants. Floats are compared both ways; integers only from our side. |
| `address` | A comment whose address is not the start of an Xbox function, or a second address line above the one nearest a function in the same comment, which is a comment left behind when a function moved. |
| `duplicate` | One address on two of our functions whose strings or constants differ. The Xbox linker folds identical functions, so the same address on alike bodies is expected. |

It allows for what the compiler and the inliner do:
- **Inlining, one way.** A name, string or constant the Xbox has counts as present when a function our body calls has it, up to three calls deep. Only names defined at most four times are followed.
- **Inlining, the other way.** What ours has counts as present when an Xbox callee has it, up to two calls deep.
- **Macros** are expanded, so `P_GET_INT` names `Step`.
- **Named constants.** A `const` at file scope with a literal value (`const FLOAT MinNodeSize = 100.f;`, `const FPlane RootNodeBounds(0.f, 0.f, 0.f, 262144.f);`) answers the Xbox's constants in a body that names it. It is not one of ours to find on the Xbox, as the compiler may read it from memory.
- **Calls through `Super`.** `Super::N` is the parent class's `N`. A call on a class matches the Xbox's call to the nearest class above it that has `N`, so `Super::PostLoad` in an `AFluidSurfaceInfo` matches the Xbox's `AActor::PostLoad`. A definition's own qualified name in its head is not a call.
- **Helpers spelled another way.** The Xbox's `ZeroBox` is our `FBox(0)`.
- **Names made into strings.** A string that is an identifier in our body counts as present, as the replication lists and `UnNames.h` make strings of names. A header included inside a body is read.
- **Rewritten constants.** A constant matches its compiler forms:
  - n−1 and n+1 for a compare;
  - the count shifted by its packed flags;
  - a power of two made a shift;
  - the multiplier MSVC divides by;
  - a squared distance, below 1e5;
  - 1/x;
  - a product or quotient of two of our own constants.
- **Copies.** A comment naming several Xbox copies ("0x... and 0x...") reports only what differs from all of them. A copy that only calls another is a wrapper and is left out.
- **Excluded callees.** Callees of under 20 bytes are not compared: the linker folds every such accessor into one, so the name says nothing. Neither are names our source does not define.
- **Common values.** An Xbox-only string or float that 8 or more functions lack the same way comes from a macro or a helper, and is dropped.
- **Address-like integers.** An integer inside the executable's address range is skipped. The disassembly takes such immediates for data references.

**What it cannot see:** branches and conditions, operators, which field a value goes to, the order of things, and functions with no address comment. Its silence is not a verdict.

## Recall: the misreads #51 and #56 found by hand

The check was run on the source as it was before each PR: 8ece100 for #51 and b30a2cd for #56. The tables of Xbox functions were today's.

| PR | Function (Xbox) | Misread | Found as |
|---|---|---|---|
| #51 | `AssignStackingRole` (00203017) | 1e10 for 1e20 | constant |
| #51 | `ReviveOrder` (00204db5) | the goal made in the outer, not the transient package | not found: the Xbox calls a 6-byte getter (0x00022fca) no table names |
| #51 | `UStateSquadAttack::OnActivate` (00224b45) | the wrong goal queue cleared | not found: a field |
| #51 | `RemoveVoiceLinesRegardingSubject` (000f8657) | `Sound` cleared for `TimeMustPlayBy` | not found: a field |
| #56 | `DoMeleeAttack` (0020bfee) | a second, misread copy (`DoMeleeAnim`) | not found: the copy had no address comment |
| #56 | `ULocalSituation::Update` (00225435) | 1000 for 1024 | constant (1e6, the 1000 squared) |
| #56 | `ULocalSituation::Update` (00225435) | the stimulus posted from the bot, not the enemy | not found: an argument |
| #56 | six node searches (00209f97, 0020d5d3, 0020a204, 0020a1ac, 0020d3ba, 0020a495) | 1e10 for 1e20 | constant, in all six (0020a1ac's is inline in 0020d3ba's) |
| #56 | `ACTBot::Destroy` (0020f536) | `UObject::Destroy` for `AActor::Destroy` | callee |
| #56 | `HasPathTo` (00206d24) | `Reachable` alone, without `GetReachableNeighbor` | callee |
| #56 | the corner move mode (002258e7) | shoots on the defensive too, decides after every shot | not found: conditions |
| #56 | the stack move mode (002259d2) | goes on without a node | not found: a condition |

The 16 functions hold 12 distinct misreads.
- **Found:** 10 of the 16 functions, which are 6 of the 12 misreads.
- **Missed:** the other 6 misreads are fields, arguments, conditions or a function with no address. The check is not built to see those.

In practice, the check replaces hand reading for wrong constants, strings and called functions, and leaves logic and fields to a reader.

## Settling rows

When a reader has settled a row, they add it to their area's file in `progress/source/settled/`, for example `collision.csv` or `squad.csv`. Each reading area has its own file, so two readers' PRs never edit one file:

```
address,kind,side,value,note
0020f536,callee,xbox,AActor::Destroy,"read: ours calls it now"
```

- `value` is one of:
  - the row's value as `--list` prints it;
  - for a string, its `key` from the report (`sha1:...`);
  - for a duplicate, the value without its line numbers: `PlaneFromPoints (src/Engine/Src/UnRenderLevel.cpp)`. A value that still carries them matches as well, so the row does not go stale when that code moves;
  - `*`, for every row of that kind and side on the address.
- `side` may be `*` too.
- Each file's rows are sorted by address, kind, side and value. `--sort-settled` sorts every file, and a run reports a file that is out of order or has a malformed row.
- Settled rows are left out of the report and the summary. A settled row that no longer matches anything is printed with its file, so it can be removed.

## Merging

- **`settled/<area>.csv`:** files of different areas never conflict. If two PRs of one area do conflict, keep both sides' rows and run `--sort-settled`.
- **`progress/source/summary.md`:** this is generated and gives the same text for the same source and settled rows. When it conflicts, take main's copy, then run `tools/source_check.py --summary` on the merged tree.

## Failing

`--strict` exits 1 while anything is left: a row shown, a settled file's problem, or a stale settled row. With `--files`, `--kind` or `--functions`, only the rows shown count, plus the stale settled rows on addresses the chosen files claim. So once a reader's area is triaged, they can run, for example, `--strict --files Engine/Src/UnOctree.cpp Engine/Src/UnModel.cpp` before each PR, while other areas still have rows. CI cannot run it, because it needs the Xbox executable.

**The rule:** the whole report is settled. So a PR that touches `src/` runs `tools/source_check.py --strict` with no filter before it is handed back. Its author settles the PR's own rows: they fix the code, move the comment, add an extents line, or add a settled row with its reason. They also remove the settled rows the PR made stale. A row from someone else's area that turns up after a rebase is that area's to settle; name it in the PR.

## The functions table itself

The rows come from the Xbox functions as `progress/functions.csv` gives them, so a wrong start or size there makes false rows: a body read short misses its own constants and callees, and a start in the middle of a function reads someone else's. `tools/functions_check.py` checks the whole table against the executable in about 30 seconds.

- It decodes every entry and flags bytes of code between entries (`gap`), an entry running into the next one (`overlap`) or over its own end (`straddle`).
- It also flags calls and jumps from one entry that land inside another, either on its instruction boundaries (`inside`) or between them (`midway`).
- `--list <kind>` (or `--list all`) prints each flagged entry once, with its first case.

On e8a0a64 it flags 588 of the 13275 entries: 529 gaps, 16 overlaps, 47 inside and 1 midway. Our source comments name 211 of them. Readers had already found three by hand: `UEngine::UpdateGamma` starts at 0x000a3b24, not 0x000a3b29, and 0x0021ff40 and 0x00202024 run on past their sizes. All three are flagged, and all three now have extents lines.

The table itself is not corrected. It is upstream's, and the Xbox build is reference only. Moving starts and sizes would churn `progress/done.txt`, the source comments and the PC ledger's pairs, and the port would gain nothing.

### Extents

Instead, `progress/source/extents.csv` gives the real extent of each function the table has wrong. The check reads that file and uses those extents in place of the table's:

```
address,start,size,note
000a3b24,000a3b24,18,"UEngine::UpdateGamma: the table starts it 5 bytes in, at 0x000a3b29, and leaves its last ret out"
```

- **`address`** is the address our comments name. It is usually the same as `start`.
- **`start` and `size`** are the real extent: from the function's entry to the end of its last instruction, padding left out.
- **A function the table lacks** gets a line with its own start, so it is compared like any other function, not reported as an `address` row.
- **A table entry inside an extent** is a piece of that function, not a function of its own, and drops out of the table.
- **Adding a line:** when you meet a function the table cuts, merges or leaves out, and our comments name it, add a line here, not a settled row. Find its extent with `tools/xbe_disasm.py`, and with `tools/functions_check.py`'s decode (its last instruction should be a `ret` or `jmp`, followed only by padding before the next function). Then remove the settled rows that only worked around the table, which the next run reports as stale.

`--list` adds `table?` to a row whose Xbox entry `tools/functions_check.py` flags and which has no extents line. Check that function's extent before trusting the row. The other flagged entries do not need lines: only those our comments name matter, and only when they make a row. This makes `--list` run the functions check, which adds about half a minute.
