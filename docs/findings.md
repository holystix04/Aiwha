# Findings

What is known about `Default.xbe` and the game data so far.

## Executable

| | |
|---|---|
| Original name | `XBoxLaunch.exe` (`C:\CT\BuildTemp\XboxShipping\`) |
| Build date | 2005-01-26 |
| Base address | `0x10000` |
| Xbox SDK | XDK 5849 for every library (Visual C++ 7.1) |
| Code (`.text`) | about 2.9 MB, 10,437 functions after analysis |
| Debug info | None. No symbol file, no RTTI for game classes |

### Sections

| Section | Contents |
|---|---|
| `.text` | Game, engine, C runtime and Xbox system code |
| `D3D`, `D3DX`, `XGRPH` | Direct3D 8 and graphics helpers |
| `DSOUND`, `XACTENG`, `WMADEC` | Audio |
| `XNET`, `XONLINE`, `XON_RD` | Networking and Xbox Live |
| `XMV` | Video playback (`.xmv` movies) |
| `XPP` | Controller and memory unit drivers |
| `DOLBY` | Dolby audio encoder data |
| `.rdata`, `.data` | Constants and globals, including the native function table |

Microsoft libraries outside `.text` are already separated by section. Inside `.text`, the C runtime and Xbox system code sit mostly in three ranges near the start and end of the section. `tools/progress.py` excludes them.

## Native function table

The engine keeps a table in `.data` of `{name, exec function, native index}` entries, one block per class. It connects each `native` function in the scripts to its C++ code.

- 737 entries found, 732 matched to a script class (`tools/find_natives.py`, output in `symbols/natives.csv`).
- A class with one native has a one-entry table. These are found by the null entry that ends every table.
- The 5 unmatched entries are network functions (`SendBinary`, `ReadBinary`, `BindPort`, `SendText`, `ReadText`) whose class is not in the shipped scripts.
- The first 717 are named in the Ghidra project as `Class::execName` (e.g. `AActor::execAddToSquadInterest`). The 20 one-entry tables found later are not named there yet.
- The packages declare 752 natives. Every one except `GameEngine.GetLocalizedKeyName` has an entry. That name is not in the executable at all.

## Gameplay scripts

- 21 packages, 1,302 classes, about 153,000 lines once decompiled (`tools/uscript-decompile`).
- Unreal package version 159, licensee 1. UELib detects the build as Republic Commando.
- 12 menu classes have errors in their `defaultproperties`. Function code decompiles cleanly.
- Most gameplay logic (AI orders, weapons, squad commands, menus) is UnrealScript. The C++ side is the engine plus the natives those scripts call.

## Third-party code in the executable

| Library | Notes | Port impact |
|---|---|---|
| Karma (MathEngine) | Physics: `Mdt`, `Mcd`, `Mst` prefixes, about 150 strings | Closed-source middleware. Needs a decomp or a replacement |
| qhull | Convex hull library, used by Karma to build convex meshes. See [qhull](#qhull) | Decompiled. The public source gives names and structure |
| Xbox Live / GameSpy | Online play | Likely dropped for the port |
| XACT, DirectSound | Audio | Replaced by the port's audio |
| Direct3D 8 | Rendering | Replaced by the port's renderer |

## qhull

Karma builds convex meshes with qhull (`0x1d3000` to `0x1fffff`). Its version string reads `version 2.6 1998/8/12`, but the data layouts and most of the code match qhull 3.0 built with float coordinates and with statistics and tracing on.

These parts follow an older qhull instead of 3.0:

- `qh_nextfurthest` picks a random outside point without counting coplanar points, and its error message differs.
- `qh_printsummary` uses the older wording (for example "Number of Delaunay facets") and has no non-simplicial or option-dependent counts.
- `qh_initqhull_globals` has no `GOODvertex`/`GOODpoint` case for `Pgood`, does not set `Qcoplanar` for coplanar output (it warns instead), does not check the random average against an upper bound, and names the exact merge option `_merge-exact`.
- `qh_initqhull_start` leaves `MINdenom_1` at zero.
- `qh_initflags` names options `Error-roundoff` and `FIds`.
- `qh_printfacets` writes a 7 number summary without the non-simplicial count.
- `qh_printvdiagram2` has no `QVn` filter. `qh_produce_output` also prints a 12 byte hash entry size.
- Smaller ones: `qh_projectinput` has no feasible point step, `qh_scalelast` has one error message, `qh_initialvertices` picks random points with `qh_setunique`, `qh_check_points` gives one combined warning, `qh_checkzero` traces less, `qh_collectstatistics` keeps no simplicial counts (the statistics table has two fewer entries), and several messages say "Id" or "qhull" where 3.0 says "ID" or "Qhull".

MathEngine's changes:

- Memory comes from Karma's allocator (`MeMemory`).
- `qh_clock` returns 0, so every CPU time qhull reports is 0.
- `qh_rand` is a Park-Miller generator seeded with 1.
- `qh_new_qhull` resets qhull's memory on every call and always traces to stdout and stderr. Karma calls it as `qh_new_qhull(3, Count, Vertices, 0, "qhull s", NULL, stderr)`.

The PC build (engine.dll `0x105d52b0` to `0x105fc610`), read for the sets, memory, options, statistics, output and error code:

- **What the game reaches.** The option string is always `qhull s` and the output file is always null, so `qh_produce_output` (`0x105ec0c0`) and nearly all of qhull's output code never run. A refused set of points goes through `qh_errexit`, which runs the facet and vertex printers and the precision statistics.
- **Messages.** Port: the PC's `fprintf` for qhull is an empty function (`0x105da050`) and the messages of `user.c` are compiled out, so a PC player's log never has them. Ours prints them to stderr.
- **How the output code was compared.** The PC's functions ran in an emulator with 512 option strings on small sets of points in 2, 3 and 4 dimensions, and the text each side passes to `fprintf` was compared. What differs comes from pointer sizes, from the hull building code, or from the rounding below.
- **Statistics.** The PC remembers where the precision and the Voronoi statistics start in the table (`qhstat.precision`, `qhstat.vridges`) and ours left both at 0. The averages are divided in double.
- **`Qx`.** The option also turns merging on.
- **Rounding in the output.** Port: `qh_detvnorm`, `qh_printhyperplaneintersection`, `qh_printcentrum` and `qh_printpointvect` round to single at each step, where the PC rounds once at the store. Only the last digits of Voronoi and Geomview output can show it, and the game writes neither.

## Leftover source paths

Only a few survive in strings:

- `C:\CT\Code\XboxAudio\Src\XHVVoiceManager.cpp`
- `C:\CT\Code\XBoxLive\Src\FriendsManager.cpp`
- `C:\CT\Code\XBoxLive\Src\xbOnlineTask.cpp`
- `McdFrame.cpp` (Karma)

## Other notes

- `System/` still contains setup files for Epic's internal "UnrealWarfare" test game (`SetupWarfare*.ini`).
- Public UT2004 C++ headers were not found from a legitimate source. Leaked engine source must not be used.

## Engine differences found while decompiling

- **FName** stores a pointer to its `FNameEntry` instead of an index. `NAME_None` is a null pointer. Stock UE2 stores an index.
- **FName lookup modes**: besides find and add, there are two "defining" modes that fix a name's spelling (flag `0x80`). Adding the same name with a different case after that is a fatal error.
- **FNameEntry** layout: `Index`, `Flags`, `HashNext`, then the string, allocated only as long as the string needs.
- **TArray** keeps flags in the top 3 bits of its count and max fields (`(Num << 3) >> 3` everywhere).
- **Link-time code generation**: the game was built with LTCG, so many internal functions use custom register calling conventions. Ghidra's decompiler often drops their arguments. Reading the disassembly (`tools/ghidra.sh Disasm.java <address>`) recovers them.
- **384 hardcoded names**, regenerated by `tools/extract_names.py` into `src/Core/Inc/UnNames.h`.

## Classes and vtables

- Each native class is a static `UClass` built at startup by the UClass native constructor (`0x0009a85b`), called from small initializers near the end of `.text`.
- `tools/find_classes.py` reads all 494 registrations into `symbols/classes.csv`: name, package, parent, size, flags, constructors and vtable. 467 vtables were recovered. The other 27 classes share a placeholder constructor (mostly abstract classes).
- `UObject` is 40 bytes, its constructor is `0x00022c53` and its vtable is `0x003b4e30`.
- Class names in the executable are often the tail of a longer pooled string, so searching for a class name string finds few references.
- In the `FArchive` vtable, `operator<<(UObject*&)` is slot 0x24 and `operator<<(FName&)` is slot 0x28. The port declares them in the other order, which changes nothing at run time.
- The linker merged functions with identical code. The old font character serializer is the same function as `operator<<(FArchive&, FGuid&)` (`0x000b17ef`).

## Function coverage

Ghidra's first pass missed about 15% of the code (functions reached only through vtables and other pointers). `tools/ghidra/FindMissedFunctions.java` created 2,807 more functions, bringing 98% of `.text` into functions. Most of the rest is padding.

## Object system notes

- Objects created without a name get `NAME_InGameTempName` (920) and are never hashed, unless their class is a property, state or function class (`CLASS_UniqueNames`), which get `ClassName123`-style names.
- The `UClass` field at `0xe8` points at the class itself after construction. Defaults are read through it.
- `UStruct::Link` moves every non-property child to the front of `Children`, so `PropertyLink` plus `Next` walks only properties. `Vector` is forced to 12 bytes, `Plane` and `Quat` to 16.
- Replicated properties with byte-identical replication conditions share a `RepOwner` (`UProperty` offset `0x3c`).
- `UPackage::BindPackage` always succeeds on the Xbox (a dummy handle), since all native code is linked into the executable. The port keeps that behaviour.
- Startup order: `FName::StaticInit`, then `UObject::StaticInit`, which registers every native class through `ProcessRegistrants`. The first run of this on macOS registers the 25 Core classes plus the `Core` and `Transient` packages.
- `UObject::PostLoad` sets `RF_PerObjectLocalized` on loaded objects of class `ACTION_ShowPrompt` only, and localizes the objects that have it. `AActor::PostLoad` localizes every placed actor whose class is localized. `LoadLocalized` looks in the file of the package that holds the object, under the object's name: the 20 multiplayer maps have such files (`ctf_engine.int`, `[SMGPickupMP2]`, `PickupMessage`), the campaign maps have none. Both builds are the same (PC `core.dll 1015db60`, `1015d4d0`). An earlier version of this note had the class test the wrong way round, and the port with it.
- `Localize` returns the key unchanged until `GIsStarted` (0x45a738) is set, which the game's main does first thing. A missing key is retried in the `int` files, then logged under `NAME_Localization` and returned as `<?lang?Package.Section.Key?>` unless optional.
- SWRC states keep a 128-bucket hash of their functions, states and structs (`UState+0x90`, chained through `UStruct+0x2c`). `UState::Link` builds it on a copy of the parent's hash; `FindFunction` uses it.
- `UClass::Link` stops the game ("VERIFY: Class %s size problem") when a native class's script size differs from its C++ size.
- `UFunction::Bind` looks up natives without an index by name in their own class's native table, and a miss is fatal. So every native class with script natives needs its table, even before the natives are decompiled. `Commandlet.Main` is in such a table but was missed by `find_natives.py`.
- `UCommandlet::Main` (vtable slot `+0x78`) is a thunk that calls the same slot again, so it never returns if called.
- `LoadPackage` assigns over its "package " context string instead of appending to it.

## Package loading notes

- Version 159 packages add a compact index after each export's package index (`FObjectExport::Unknown0C`). When it is set, `CreateExport` and `Preload` first handle every export from `Unknown0C - 1` up to the current one, so it marks where an export's dependencies start.
- The linker keeps a name only if its flags match the context (`RF_LoadForClient` `0x10000` when `GIsClient`, `RF_LoadForServer` `0x20000` when `GIsServer`). Other names load as `None`.
- From version 158, when a package's first import is another package, the linker opens that package's linker and registers itself as its `ChildLinker`. Core.u's first import is `Core` itself, which skips this.
- `ArSkipObjectRefs` (archive byte `0x17`) also makes name arrays read and discard their contents.
- Core.u: 408 names, 17 imports, 809 exports, one generation. All of its imports resolve inside Core, one of them to the native `Const` class.
- `CreateExport` never creates objects whose class is named `Camera` or `PlayerInput`.
- Package flag `0x20` makes `LoadAllObjects` preload every export with progress updates, and `VerifyImport` searches only the newest linker with this flag before falling back to the import's own package.
- Load flag `0x10` means "only check": `ULinkerLoad::Create` returns `(UObject*)-1` instead of creating, and `GetPackageLinker` skips import verification.
- `ULinkerLoad` offset `0xc4` is set to 1 by `Verify`, but `Preload` also stores the loader's file position there.
- `VerifyImport` accepts native classes with class flag `0x1000000` without looking for them in a package file.
- `GetPackageLinker` checks `CompatibleGuid` for every package except names containing `_Voice` or starting with `DM_` or `CTF_`.
- `Preload` runs a list of timed callbacks unless `GIsLevelLoading` (the value `IsLevelLoading` returns) is set. Nothing in Core adds one.
- `UField` has no `Serialize` of its own; it shares one thunk with `UPackage` that jumps to `UObject::Serialize`. `UStruct::Serialize` stores the `Next` link of every child, so fields never serialize their own `Next`.
- `UStruct::Serialize` ends by taking an MD5 of the script bytecode into 16 bytes at `UStruct` offset `0x68`. On the Xbox the bytecode holds live pointers, so the digest changes from run to run. Nothing in Core reads it.
- `UState` offset `0x88` is the state flags (serialized after `LabelTableOffset`). Offset `0x90` points to a 0x200 byte block that `Serialize` only counts for memory statistics.
- `UClass` offsets `0xbc`, `0xc4`, `0xcc` (defaults) and `0xd4` are four arrays; `~UClass` frees all four. `UClass::Serialize` reads the class dependencies, package imports and hide categories into locals and discards them.
- A class named `<Super>Defaults` (`UClass::IsDefaultsClass`) holds default properties for its parent. Loading it writes its tagged properties into the parent's defaults and renames its subobjects into the parent. Every other class tries `StaticLoadObject("Properties.<Name>Defaults")` quietly after loading its own defaults, unless archive byte `0x16` is set.
- `SerializeTaggedProperties` handles a property named `HSPass` with array index 0 by reading a second full property list into the same object. A byte value stored for a float property is converted. Properties with flag `0x200000` (`CPF_Static`) are only compared against the default when the last argument is set, and a mismatch is logged as "Static property ... legacy value".
- `SerializeBin` skips `LitDirectional` and `DisregardTerrainLighting` of `DecorationLayer` structs in packages older than version 115.
- After every function call in bytecode, `SerializeExpr` peeks at the next token. If it is `EX_DebugInfo` (`0x42`) with version 100, the debug info is read as part of the call.
- Bytecode differences from stock UE2: `EX_BoolVariable` (`0x2D`) has no operand, `EX_DelegateFunction` (`0x43`) is an object and a name with no parameter list, and `EX_DebugInfo` is three ints and a string.
- `StaticLoadObject` returns an existing object at once if it is loaded or waiting to load (`RF_NeedLoad` or `RF_WasLoaded`). Load flag `0x40` skips package files entirely and `0x2000` returns null for a missing object instead of throwing. Inside a nested load, the newest linker with archive byte `0x16` set gets the first try.
- Load errors are thrown as text by `appThrowf` (`0x35205`). `StaticLoadObject`, `StaticLoadClass`, `LoadPackage` and `GetPackageLinker` catch them and report through `SafeLoadError` (`0x22f2e`): a warning, unless the flags ask to pass the error on (`0x8`) or make it fatal (`0x1`). `GetPackageLinker` does not catch errors from an already loaded linker. `ULinkerLoad::Verify` drops the linker and passes the error on, and an error inside `EndLoad` is fatal.
- Each class's destructor calls `ConditionalDestroy` while its own vtable is still in place. `StaticAllocateObject` relies on this when it replaces a native class in place with the copy from a package.
- `UStaticMesh::Serialize` reads vertex colours into a temporary stream and drops them unless `LoadVertexColorInGame` is set. It empties the wireframe index buffer after reading it and sets `UseCollisionForBakedShadowsOnly` to 1 whatever was stored.
- Static mesh collision data before version 133 is in an older format that is read and dropped. From version 148 the collision triangles, nodes and the 12 bytes after them are read with `ArSkipObjectRefs` set, so they are skipped too.
- Static mesh raw triangles always stay in the file until asked for: `GLazyLoad` is forced to 1 around them.
- Normals in static mesh vertices are stored as full vectors and packed into 11, 11 and 10 bits when loaded.
- `USkeletalMesh::Serialize` forces `GLazyLoad` to 1 around the lod models and raw mesh arrays. Each lod model then detaches its four lazy arrays right away, so their data is never loaded in game.
- After loading a lod model, its skin data is rewritten into groups by influence count (`0x50be9`) and its points are reordered to match. The packed data ends with `0x12345678`.
- Skeletal meshes before version 142 store every bone rotation but the root's inverted. Before version 140 the attach aliases are three separate arrays.

## Startup and config notes

- `appInit` (`0x37265`) order: CRC and bit length tables, log devices, names, `appPlatformPreInit`, file manager, version logs (build 139, engine version 2226, compiled Jan 25 2005), `GConfig` from a factory and `Init("System.ini", "User.ini")`, language, `UObject::StaticInit`, `GMem.Init(65536)`, `appPlatformInit` (creates `GSys`, marks the `Suppress` names, seeds the random numbers, then Xbox CPU detection). `-nolinear` turns off `bLinearLoad` and `bLinearSave`.
- `appInit` also allocates a 16-entry pool (`0x359e2`) that nothing but its own cleanup (`0x36831`) touches. The port leaves it out.
- `GConfig` exists before `UObject::StaticInit` because `USystem` loads its defaults from `[Core.System]` when it registers.
- `USystem`'s string and array members are never touched by its C++ constructor (the engine's `FStringNoInit` and `TArrayNoInit`), so the config values copied in by `StaticAllocateObject` survive. Destroying an array frees it and leaves it empty, which the engine relies on when `ExitProperties` and the C++ destructor both destroy it.
- The ini cache keeps a dirty flag per file, per section and per value. Values match case-insensitively, and the same nonzero number written differently (`1.0` and `1`) is not a change.
- `Flush` writes only files that changed, with unchanged values commented out as `;  Key=Value`. `User.ini` goes to the profile's directory (`0x45a808`, empty until a profile is chosen) and other files to `0x45a820`, which starts as `<INVALID>` and blocks saving until the launcher sets it. A new file needs 16 KB free on `U:`.
- Reading `User.ini` or `System.ini` also reads the copy in those directories over the disc's copy.
- Package search (`appFindPackageFile`): a name with an extension is tried as a path and relative to the base directory, then each `Paths` entry (skipping ones containing `Linear` unless `bLinearLoad`), localized `Name.<lang>_ext` before `Name.ext`, then the same paths in the CD directory (`GCdPath`, which nothing sets; the Xbox has a mod's directory there), then the cache when a guid is given. Names ending in `.dll` are never found.
- Log messages are dropped when their event name has flag `0x1000` (set from `[Core.System] Suppress=`).

## Port decisions

- The PC keeps its files relative to `System`: saves, profiles and changed settings in `../Save/` (its `GSavePath` and `GGlobalSettingsPath`), and stats, replays and memory reports in `../Out/` (its `GOutputPath`). The port keeps the same layout in the user's data folder instead (`Save` and `Out` in `~/.local/share/aiwha` or `%APPDATA%\Aiwha`, or in the folder that `USERDIR=` or `[Aiwha] UserDir` in `Aiwha.ini` names), so an installed port leaves the original game's `GameData/Save` alone. The launcher sets `GSystemIniDir`, `GSaveRoot`, `GOutDir`, and `SavePath` and `CachePath` of `GSys` to full paths there. The video settings are the PC's, in the client's and render device's sections of `Aiwha.ini` (see `docs/pc-menus.md`). A save named `X` is `../Save/X/X.cts`: checkpoints are `<profile>_AutoSave`, quick saves `<profile>_QuickSave`, saves from the pause menu `<profile>_<campaign>_<n>` (`Geonosis`, for example), and a profile is `Profile_<name>/User.ini`. The load and save menus list a profile's saves by the prefix `<profile>_`, and deleting a profile in the menu deletes them. The PC's client pads no save (the Xbox padded every save to 0xeffd8 bytes), says yes to every `VerifySave` and `VerifyFile`, and every package saved without conforming gets a new GUID from `appCreateGuid` (`CoCreateGuid`). The Xbox left that GUID unset. The Xbox's drives (`D:`, `T:`, `U:`, `Z:`) are gone, so a Windows path such as `C:\Games\System\` is an ordinary path.
- The launcher protects the game's installation (the folder above `GameData`, or above `System` in another layout): the file manager refuses a write, move, delete or new folder inside it, by the path as spelled and as it resolves through links. Only `Save`, `Out` and `Cache` of the user's folder are writable when that folder is inside the installation, as in a development copy. What the game would otherwise write beside `System` is refused and logged as `Not writing ...`: the entry map for linear loading (`../LinearMaps`), files moved out of the download cache into the package folders, `AutoPatch.txt`, user logs (`AFileLog`) and demo recordings named without a folder.
- The free space natives still pass `U:` to the client, as the PC's do. The port's client ignores it.
- The search of `T:` for downloaded Xbox Live content is gone. The PC's `xgame.dll` has none.
- The network driver uses POSIX sockets in place of the Xbox's Winsock. The calls and messages keep their Winsock names.
- Only the PC version's files are played. The Xbox disc reader, `.xmv` movies, sound banks, controller menus and memory allocators were removed after commit `3b9eb02`. The notes on them here are for comparing with the PC version.
- Hardware shaders use the PC's texts (`VertexShaderText` and `PixelShaderText`), the only ones `d3ddrv.dll` assembles. The files hold Xbox texts as well.
- Karma splits a frame into two steps once the frame takes 0.025 s (`ME_DO_DOUBLETICK_TIMESTEP` in `Aiwha.ini`). That is the engine's compiled default. The game's `System.ini`, the PC's and the Xbox's alike, raises it to about 1/15 s. So above 15 fps every frame is one step of the whole frame, and below 40 fps that step is longer than the engine's default allows. A part thrown at the floor then moves its own thickness in a step: a droid knee thrown down at about 1,150 units a second moves 40 to 50 units per step at 30 fps. Its centre lands below the floor's plane, and the box against triangle test then pushes it down, not up: the contact normal points 30 degrees off straight down, with 37 units of penetration. It falls out of the world. On the PC this only shows at low frame rates.
  - **What the split fixed:** two driven runs each of RAS_04D and GEO_01C at about 30 fps. With the game's value, 7 parts fell out of the world; with the split, 1 did.
  - **What it costs:** Karma took 0.23 to 0.27% of the frame before, and 0.57 to 0.75% after. In the busiest 5 second windows it took 1.4 to 1.6% before and 2.2 to 3.0% after: about 0.5 ms more a frame at 30 fps.
  - **The normals that push down are the PC's own.** The PC's Karma code was run on the same shapes and floors as ours: boxes, cylinders, capsules and hulls sunk to several depths into flat and gridded triangle floors. A hull sunk past its middle gets normals 15 to 30 degrees off straight down on the PC as well. So the shorter step stays the port's answer, and the tests are left as the PC has them.
  - **What it does and does not do.** Above 40 fps and below 15 fps the port steps Karma as the PC does; in between it takes steps half as long, so it loses fewer parts there than the PC. Setting `ME_DO_DOUBLETICK_TIMESTEP` to 0.067 in `Aiwha.ini` gives the PC's own stepping. The PC loses the same parts from the same state: see [Parts that fall through floors](#parts-that-fall-through-floors). Over 90 runs at fixed frame rates, 0.067 lost 4 to 6 times as many parts at 30 fps and the same as 0.025 at 60 and 144 fps, with no difference in how parts come to rest: see [In the game, by step and double-tick](#in-the-game-by-step-and-double-tick).
  - **What it does not fix:** a part that has just become solid gets no level contacts on its first step. It starts with null geometry and gets its real one in `KSetActorCollision`, with no box update until `physKarma` moves it. The PC does the same (engine `0x1058b5c0`).

## Generated native classes

The native classes of every game package and the native layout tables are generated from the packages. Do not edit the output; rerun the generator.

```
dotnet tools/layout-dump/bin/Release/net10.0/layout-dump.dll game/System layouts.json
python3 tools/gen_layouts.py layouts.json                    # check every class against its xbox size
python3 tools/gen_layouts.py layouts.json generate Core Engine Gameplay CTGame CTMarkers IpDrv XGame XInterface XInterfaceLive
```

- Output per package: `src/<Package>/Inc/<Package>Classes.h`, `src/<Package>/Src/<Package>Classes.cpp` and `src/<Package>/Src/<Package>NativeStubs.cpp`. Core gets only `src/Core/Src/CoreStructLayouts.cpp`.
- Loading Engine.u pulls in the other packages: string properties with an object path preload that object, and Engine classes name CTGame classes this way. So every game package with native classes is a module. The Xbox platform drivers (D3DDrv, XboxDrv, XBoxAudio) are left out.
- Each class gets its native function table, in xbox table order, with `IMPLEMENT_NATIVE_TABLE` after the `IMPLEMENT_CLASS` lines. Script binds natives by name when a package loads, and a missing one is a fatal error.
- `<Package>NativeStubs.cpp` has a stub for every native that is not written yet. A native written by hand anywhere else in that package's `Src/` is left out of it on the next run.
- Native classes without script are generated as shells: the xbox parent, flags and within class, and no members. Their members are added in their cpptext file when their code is decompiled.
- Only script structs declared in native classes, or used by their members, are generated. The xbox headers had no others, and two packages declare different structs with the same name in script-only classes.
- Hand-written methods and members for a class go in `src/<Package>/Inc/CppText/<C++ class name>.h`. The generator includes that file in the class body when it exists.
- `CPP_MEMBER_TYPES` in the generator gives the real C++ type of a script placeholder (`Texture.Mips`, `Sound.Data`). `CPP_TYPE_HEADERS` lists the hand-written headers those types need.
- On the xbox, `UClass::Link` checks that a native class's script layout is exactly its C++ size. C++-only members appear in script as `native` placeholders, so script fixes the whole layout. 377 of the 494 native classes match their xbox size this way. The 10 XInterface menu classes do not, because their UI structs are a different size in C++. The other 107 have no script and are written by hand.
- Members are declared in script order. A byte-aligned member that starts a class or follows a bool group is pinned to 4 bytes, and each bool group starts a new word. This matches the xbox compiler, which never packs into a parent's tail padding or a bitfield word.
- Script structs that have a C++ type use its size, so arrays of them step the same way in script and C++.
- On 32-bit targets the generated source asserts that every class without strings or arrays is exactly its xbox size (88 classes). Strings and arrays are 12 bytes in the port and 8 on the xbox.

## Flag meanings confirmed in code

| Flag | Value | Evidence |
|---|---|---|
| `CLASS_Config` | `0x4` | `LoadConfig` returns early without it |
| `CLASS_Localized` | `0x20` | `LoadLocalized` returns early without it |
| `CLASS_PerObjectConfig` | `0x400` | `StaticAllocateObject` loads config per object |
| `CLASS_IsAUProperty` / `IsAUObjectProperty` / `IsAUBoolProperty` / `IsAUState` / `IsAUFunction` | `0x8000` / `0x10000` / `0x20000` / `0x40000` / `0x80000` | single-bit casts throughout |
| `CPF_Config` / `CPF_Localized` / `CPF_GlobalConfig` | `0x4000` / `0x8000` / `0x40000` | config and localization loaders |
| `CPF_NeedCtorLink` / `CPF_HasObjectRef` | `0x400000` / `0x80000` | `InitProperties`, `CleanupDestroyed` |
| `RF_PerObjectLocalized` | `0x100` | `LoadLocalized` |

## 64-bit deviations

- Property placement (`Link`) and struct alignment use each type's C++ alignment via `UProperty::GetLinkAlign`. On 32-bit targets this gives exactly the Xbox offsets.
- The pre-registration auto-register link shares storage with `_LinkerIndex` through a union instead of being stored in an `INT`.
- Element sizes come from `sizeof` the real C++ types, so pointer-holding properties grow on 64-bit.
- `UObject::IsValid` is a member on the Xbox and is called on null pointers. Here it is static, since a null `this` is undefined behaviour.
- Script bytecode keeps object and name references in 4 bytes, so code offsets match the packages: an object is its `GObjObjects` index plus one (0 is null) and a name is its name index. See `ReadScriptObject` and `ReadScriptName`.
- Native classes keep their C++ layout. `FNativeLayout` (UnClass.h) lists, for each native class, the C++ offset of every script property it declares plus the class size and alignment. `UStruct::Link` uses it for those classes and stops with an error if a property has no entry. Script-only classes start after the native size. `Object.ObjectInternal` (six ints for the object header) is placed at 0 and `Subsystem.ExecVtbl` at the `FExec` base. Both are `CPF_Native`, so nothing copies or serializes them. On 32-bit targets the table gives the Xbox offsets. Core's tables are hand-written; Engine's should be generated.
- Bytecode handlers that share one body on the Xbox are split where 4 bytes is not enough on 64-bit: `IntConst`/`ObjectConst`/`NameConst`, `IntZero`/`False`/`NoObject`, and the `IntToBool`/`ObjectToBool`/`NameToBool` casts.
- `Context` and `ClassContext` zero the result with the size stored in the bytecode when the object is None. That size is the Xbox size, so a 64-bit pointer result only gets its low 4 bytes cleared. Callers so far pass zeroed buffers.
- `Let` writes through None into a scratch buffer. It is 8 bytes on the Xbox and 1024 here. Statement and switch buffers clear `sizeof(FString)` bytes, which is the 8 bytes the Xbox clears.
- The script debugger hooks (`0x45a764`) are left out. Nothing in the game sets that pointer.
- The `==` and `!=` natives for ints and objects share one body on the Xbox. They are split here so object pointers compare at full width.
- qhull aligns its short allocations to `max(sizeof(realT), sizeof(void*))`, which is 4 on the Xbox and 8 here.
- Karma's pointer-keyed hash (`HashInt`, 0x189260) takes the key modulo the table size as a signed int. Here the modulo is unsigned, since the low 32 bits of a 64-bit pointer can be negative. Xbox addresses give the same index either way.
- Karma's solver keeps pointer tables for its block matrices in its scratch pool. They are 4 byte entries on the Xbox and pointer sized here, and `MdtKeaMemoryRequired` counts them that way.

## Platform deviations

- `Sqrt` and `appSqrt` use an exact square root. The Xbox inlines an SSE reciprocal square root estimate with one Newton step. That estimate differs between CPU makers, so it cannot be copied exactly.
- `appRand` scales the host's `rand()` into 0 to 32767, the Xbox range, so `Rand`, `FRand`, `VRand` and `RotRand` see the same ranges. The sequences still differ.
- The machine's own address comes from its network interfaces. The Xbox asks `XNetGetTitleXnAddr` for it. Either way the driver binds to any address unless `PRIMARYNET` is given.
- Socket setup always succeeds here. The Xbox reports whether its network stack started.
- Socket error messages print the error number. The Xbox passes the error's name to `%i`, which prints the address of the name.
- The `<<` and `>>` vector-by-rotator natives inline `FCoords` math on the Xbox. Here they use the rotation matrix, which gives the same result up to float rounding.
- `appCycles` counts nanoseconds of the clock `appSeconds` uses, and `GSecondsPerCycle` is 1e-9. The Xbox reads the CPU timestamp counter, which runs at 733 MHz.
- A file name the game makes from what a player typed, such as a profile's folder, is UTF-8 on every host: the game's text is Windows-1252, and its bytes above 0x7f become the characters they stand for. On Linux they used to be written as they were, a name other programs show garbled; a folder made so is still found under its old bytes. Which characters a profile's name can have is the game's: the name box takes letters, digits and spaces only (`MenuPCNewProfileName`, filter 3), and its letters, in `AMenuBase::HandleInputKey` (xinterface `1070bd50`), are a to z, A to Z, Š Ž š ž, and 0xc0 to 0xfe but for Ð, ×, ß, ð and ÷, so `€`, `Œ`, `œ`, `Ÿ`, `™`, `ß` and `ÿ` are refused as on the PC, and `Š`, `ü` and `ø` are kept.
- UDP receives treat both `ECONNRESET` and `ECONNREFUSED` as Winsock's `WSAECONNRESET` (a port unreachable reply). macOS reports `ECONNREFUSED`.

## Bugs kept from the original

- `Invert` (Object.uc) builds a matrix whose fourth row is all zero, so `FMatrix::Inverse` always finds it singular and returns the identity. The three vectors always come back as the unit axes.
- `FQuat(const FMatrix&)` matches the usual conversion only when the trace is positive. In the other three cases the largest component gets 0.25 / root instead of 0.5 * root, and W uses sums instead of differences.
- `UClass::ResetConfig` reads the section from "System.ini" or "User.ini" and writes it back to the class's config name. Both resolve to the same cached file, so it writes the values back unchanged.
- `Disable` warns with "Enable: '%s' is not a probe function".
- `UObjectProperty::ImportText` skips one character after a plain object name, whatever it is, because it steps past the character it checks for a quote.
- `appExit` does not end the program. `UClass::Link` calls it on a size mismatch and keeps going.
- `UTexture::Serialize` reads and drops an old compressed mip array when the package is older than version 84 and bit 10 of the texture's bool word is set. No script bool is bit 10 (`bHasComp` is bit 8) and nothing sets it, so this never happens. The port leaves the branch out.
- `GUglyHackFlags` flag 8 changes how lazy arrays, materials and mips load, but nothing on the xbox sets it.
- The mesh bone serializer reads `XSize` twice and never reads `YSize`.
- The skin data packer counts an entry's influence dwords capped at 3 in its first two passes but skips the uncapped count in the last one. Entries with 4 or more influences would be misread.
- Animation tracks older than version 141 get extra keys for gaps over 255 frames. Each new key is blended from the keys on both sides of it, without checking that the track has that many rotation or position keys. A track with fewer of those keys than times reads past the end of the array.
- `UModel::Serialize` reads the zone count from the package and loads that many zones into a fixed array of 64 without checking the count.
- Karma collision data before version 113 reads the sphere array twice. The second read replaces the first.
- `SetBoneScale` ignores its scale. The scaling place is built from a zero vector, so the bone always shrinks to nothing. Every script call passes 0.
- A bone place given in world space is moved into mesh space with a w of 0, so `SetBoneLocation` in world space does not take off the mesh's translation. `UAnimNotify_BreakJoint` with `DestroyChildren` uses this with a zero location, which puts the bone at the mesh origin.
- A bone director whose turn is cut short by its turn rate or largest angle drops the actor's draw scale for that bone.
- `AActor::KDestroyJointChain` recurses into every bone below the given one, and each of those recurses again, so deeper bones are visited many times.
- `MdtContactGroupDestroy` calls the world's contact group destroy callback, then `MdtConstraintDestroy` calls it again.
- The pair container's remove (0x18a990) checks the slot with "or", so any slot at or after the start of the array passes.
- `KTermLevelKarma` reports each body left in the world as the world's first body.
- `KTermSkeletonKarma` adds the actor back to the collision hash even when it did not take it out.
- The asset xml writer passes each element's attribute text to its element writer as the printf format, so a `%` in a name would be read as a format.
- The partition splitter drops a contact group that would overflow the two groups it joins, and a body whose constraints are all dropped is left out of every partition.
- Karma's space remove (`0x1d2f10`) returns success for an index that holds no model.
- `KSetSkelVel` gives the ragdoll's parts the actor's `Velocity` and ignores `LinVelocity`. With `AddToCurrent` it adds `LinVelocity` to `Velocity`, and reads the root part's body without checking that the ragdoll has started.
- `KGetInertiaTensor` returns the two halves of the tensor in the opposite order to `KSetInertiaTensor`: the first vector gets yy, yz, zz.
- `MstBridgeUpdateContacts` (`0x18d430`) only starts and ends the space's pairs. Its pair handler (`0x1b3500`) takes the space, world and bridge but never tests the staying pairs for contacts. The game never makes a space, so none of this runs.
- The game's aligned allocator for Karma rounds the size up to the alignment but returns an unaligned block.
- The game's Karma message handler sends info, warning and debug messages to the info output, and checks them all against the info level.
- `AController::CanHear` treats a noise past its full-volume range as `(distance - range) * loudness / (max range - range)`, which grows with distance up to the max range.
- `AController::CanHear` tests adjacent zones with a 32-bit `1 << zone` sign-extended to 64 bits. Zones 32 to 63 test the bits of zones 0 to 31, and zone 31 sets all of the upper half.
- `PlaySound` uses only the sound, `Attenuate` and the sound's `Looping` flag. `Slot`, `Volume`, `bNoOverride`, `Radius` and `Pitch` are read and ignored. `PlayOwnedSound` ignores `Slot`, `Volume` and `Attenuate`, and sets flag `0x2000` from `bNoOverride`.
- `UdpLink.BindPort` sets the socket to 0 when binding fails. Later calls then see a socket and fail with "already bound".
- `UVisionMode`'s V size returns the U size of its shader's first texture. Both vtable slots point at the same function.
- `LoadMap`'s timer keeps a second double next to the time that is never set, so the second value of each lap is garbage. The logs only print the first, and the port leaves the second out.
- When an actor stops blocking karma, the ragdoll branch closes the collision pairs of every part except the one on the last bone.
- A ragdoll's self-collision pairs run the inner loop up to `KSkelLastBone` without clamping it to the joint count, unlike the other loops over the parts.
- Karma's sphere against triangle list test stops at 200 contacts but never checks the room left in the contact buffer it was given, which holds 256 contacts shared by every pair in the round.
- The level's triangle generator returns every triangle in its list and ignores the most the collision asked for.
- The collision batch stores a transform for each aggregate part it tests without checking that its table of 1000 has room.
- The box against triangle list test stops at 400 contacts, also without checking the room left in the buffer.
- The capsule against triangle test adds a second contact for a capsule lying over a face. It builds that point from the centre in the triangle list's frame plus the axis already turned into world space, then turns the sum into world space again. The point is only right while the list's transform has no rotation.
- In the same test, when the contact normal's dot product with the axis is exactly 0.00025, the bits of an integer flag (1) are read as the float parameter of the second contact.
- The Karma contact parameter function at `0x18ad70` sets both friction coefficients, but its warning text names `MdtContactParamsSetPrimarySlip`.
- `KPerContactCB` reads the velocity of the contact's first body without checking that it has one.
- `ACTBot.AddScriptedGotoGoal` sends the bot to its own `MoveTarget` when the target actor is not a pawn and has no anchor, and does not check `MoveTarget` for null.
- `UParticleEmitter::Reset`, which `Trigger` calls on emitters set to reset on trigger, clears the emitter's `Owner`.
- `USoundMultiple::GetDuration` returns the first sound's duration without checking that the list has one.
- `AActor::physProjectile` moves the projectile by its velocity times the whole frame time on every pass of its loop, including the passes for the time left after a bounce.
- `ULevel::MultiPointCheck` replaces the level and terrain hits it has collected with the actor hash's result whenever actors are checked. `EncroachingWorldGeometry`, and through it `FindSpot` and `CheckSlice`, only see world geometry actors.
- `McdAggregateGetMassProperties` weights each element's offset from the centre of mass by its share of the mass, but adds the elements' own inertias unweighted.
- `McdCylinderTriangleListIntersect` adds the padding to the cylinder's bounding radius twice when it asks the triangle list for nearby triangles.
- The cylinder's edge clip (`0x1bace0`) does not check that the narrowed range is still non-empty before reporting a hit.
- `KBuildTriList` (`0x8d6d4`) advances the list's normal count by three for each static mesh triangle, though each writes one normal. A list that fills up while adding static mesh triangles returns without popping its memory mark.
- `APawn::Pick3DWallAdjust` treats a trace that hits nothing as blocked when the move target has level geometry, so it gives up on those side steps.
- When `qh_new_qhull` fails, Karma's hull builder returns without freeing qhull's memory.
- Karma's hull builder sizes its edge array from the faces' neighbour counts and finds each vertex's first edge by searching the whole array. A vertex with no outgoing edge would read one past the end. Kept.
- Karma's convex against plane test writes the deepest point as one more contact after the others, even when they already fill the room it was given. The count it returns can then be one more than that room.
- When a capsule's or triangle edge's segment passes exactly through a convex mesh edge, the penetration test (`0x1e5390`) scales the direction across the two lines by 1 / 0 and the normal comes out as NaN.
- The convex mesh against triangle test checks an edge's deepest point with `t > 0 || t < 1`, which is always true. Its other branch only runs for a NaN `t`.
- Karma's box against box test writes every clipped edge point deeper than a hundredth of the depth as a contact, up to 48, without checking the room it was given. Where corners of the two boxes meet, the same point is added once from each box.
- Karma's cylinder against sphere test reports no contact when the sphere's centre is inside the cylinder by more than the sphere's radius.
- Karma's box against cylinder test packs each contact's feature dimensions as the cylinder's shifted left by 2, where every other test shifts by 8. It counts the box's dimension from the normal's components below 1e-4 without taking their absolute value.
- Karma's line minimizer used by the cylinder against cylinder test differs from the textbook routine it follows in a few comparisons: the Brent step accepts a secant step only when the slope times the step is strictly negative, takes a new point as the best only when strictly lower, halves towards the lower end only when the slope is strictly positive, and after 100 steps returns the value at its start point instead of failing.
- `KModelToHulls` drops a leaf's hull as flat unless some point lies more than 0.01 in front of the plane through its first points. Points behind that plane are not counted, so a hull that lies wholly behind it is dropped too.
- Karma's aggregate collision test runs each element's test into a contact buffer of its own and only reports whether they touch. The caller gets no contacts.
- `McdIntersect` warns once about a pair of types with no test, then calls the missing test the next time.
- Karma's convex mesh line test, started inside the mesh, reports where the segment leaves it.
- Karma's capsule line test, started inside the capsule's straight part, reports no distance or normal.
- Karma's cylinder against cylinder safe time sizes both cylinders' boxes from the first cylinder.
- Karma's sphere against plane safe time divides the sphere's height over the plane by its speed along the normal without checking which way it moves.
- `McdError` adds "This message will not be repeated again" when an error's count is 1, but no count is ever lowered from 5.
- Karma's aggregate debug draw counts up to the number of elements in use, so after an element is removed it draws the empty slot as a null geometry and skips the last element.
- The skeletal joint's cone row can take the square root of a slightly negative number and get NaN. The Xbox compare skips the row when its error is NaN. The port must do the same, or the solver turns every row of the partition into NaN.
- `UGOAL_HealOther` stage 1 queues the HealImmobileStop animation as a subgoal and returns Success in the same update, so the goal is deleted and the animation never plays.
- `ACTSquadNative::ReviveOrder` only removes another member's heal order when its index is above 0. An order at index 0 stays.
- `UGOAL_GetBacta::Replan` adds its Goto subgoal and then clears the bot's gesture goals.
- `ACTPlayer::SelectTargetType` and HealOther stage 0 read `Cast<AMarkerReviveOther>(Marker)->Duration` without checking the cast. `GetMemberKilledLine` reads `Killer->Pawn->DownedByCue` without checking the pawn. `UGOAL_Shoot` reads `Weapon->ShotDelay` without checking the weapon.
- `ACTBot::PauseShooting` on a turret toggles the turret's `bIsAuto` bit as its firing flag.
- `ACTBot::FriendlyFireCallback` ignores the ally and the damage type and only pauses shooting.
- `ACTSquadNative::ToggleCautious` sets `bLeapFrog` on every member bot.
- `FStats::SaveHistoryToFile` first builds the name `<map>_fps.csv` and then always replaces it with the first free `<map>_fps_<n>.csv`.

## Other port deviations

- The bone place made from a location (0x426b4) leaves its other rows uninitialized on the Xbox. The port zeroes them. Only the location row is used.
- `qh_option` bounds its 200 byte buffer. The Xbox writes the option text into it unbounded.
- `McdError` bounds its 512 byte message buffer. The Xbox writes into it with `sprintf`.
- `FName::StaticExit` logs memory use from sizes it adds up itself. The Xbox gets them from `FArchiveCountMem`, which asks the Xbox allocator.
- `UDelegateProperty::ImportText` stops its name buffers at `NAME_SIZE`. The Xbox does not bound them.
- `appExit` skips freeing a lock pool and a network lock, because the port's `appInit` does not create them yet.
- `GameEngine.GetLocalizedKeyName` has a stub native entry. The Xbox has none, so binding it would be fatal there.
- Karma's memory stats count a resized block with the size of the old block on the Xbox, which has already been freed. The port asks the new block.
- Karma and engine messages that the Xbox passes as format strings are logged as plain text here.
- Static mesh vertex, colour and UV streams are plain arrays. The Xbox allocates them from a second allocator (`0x430d5c`, likely memory the GPU reads) and locks them while loading.
- `LoadMap` logs a memory watermark of 0 before and after loading. The Xbox reads a peak usage field from its allocator, which the port does not have.
- The port's file managers keep no file statistics, so `LoadMap`'s file load stats lines show zeros. On the Xbox they come from slot `0x40` of its file manager.
- `-SERVER` runs without a client. The Xbox always creates one, and `UGameEngine::Tick` uses it without a null check. The port checks for it before the client parts.
- `ALevelInfo::IsSplitScreen` returns 0 when there is no client. The Xbox reads the client's viewports without a null check.
- `AProjector::Attach` first checks a render global at `0x460af0`. The port has no render device, so it treats the global as null.
- `MdtPartitionOutputCreateInChunk` puts the body and constraint pointer arrays before the integer arrays so they stay aligned with 8 byte pointers. The Xbox order is body starts, body sizes, bodies, constraint starts, constraint sizes, partition info, constraints.
- `ASquad::AddVoiceLine` with a sound leaves the line's `TriggerInterval` unset on the Xbox. The port sets it to 0.
- The BSP line trace reads the crossed node's plane before checking that a node was crossed. The port checks first.
- `KAng3` (stay-upright constraint) and `KConstraintData` are script ints that hold pointers on the Xbox. The port types them as `MdtConstraint*`, like `KarmaData`.
- `KTriList` is a script int that holds a pointer to the ragdoll's triangle lists on the Xbox. The port types it as `KarmaTriListData*`.
- `UAnimNotify_Effect::Notify` stores the owner in the spawned effect's `SkeletalMeshActor` field without checking that the effect is an emitter. The port only writes it after `Cast<AEmitter>`.
- Karma's contact handling, contact culling and triangle list tests allocate their buffers on the stack on the Xbox. The port uses `TArray`s.
- `KTriListGenerator` hands the collision test only the triangles that can reach the part, in their order, and the convex hull against triangle list test skips triangles outside the hull's box grown by the padding. The PC's generator (engine `0x1058ebd0`) hands over every triangle `KTriListQuery` gathered, which is a ragdoll's whole list or whole terrain squares and polygons. Traced on parts that fell through a floor, the floor's triangles were gathered and handed on the step the part went through. On the step before, the PC's query gathered none.
- Karma's aggregate collision test leaves the fields it does not set in its per element pair and result uninitialized. The port zeroes them.
- `ACTBot::ProcessStimulus` picks its dodge points by crossing a local vector that is never set with the up vector, so the side the bot dodges to depends on old stack contents. The port uses a zero vector, which puts both dodge points at the pawn.
- `ACTBot::DoReload` plays the upper body reload with `BlendRate` and `bNoEvents` unset. The port sets both to 0.
- `ANavigationPoint::GetLinkTowards` works out the unit direction to the destination and then scores each link with the unnormalized offset dotted with the end's absolute location. Kept.
- `AActor::GetAnimRootTranslation` calls through a null mesh when the actor's mesh is not skeletal. The port does the same.
- `KInitActorDynamics` scales the start angular velocity from unreal units to karma units like a distance. Kept.
- The Kea solver writes the "partition" line of its input dump to file 0. The dump closes its own file, and its start returns 0 as the handle.
- `AActor::preKarmaStep` and `preKarmaStep_skeletal` read the physics volume's `bWaterVolume` without checking the volume for null.
- `KCheckSimError` reads `bDestroyOnSimError` through `Cast<UKarmaParams>` without a null check.
- Kea, Karma's solver (0x18faa0 and the 0x1c5100 to 0x1ca130 region), is a C++ build with two classes: one for the per step work (vtable 0x3df324) and a block matrix (vtable 0x3df33c). Each partition's rows are packed four to a block, with each constraint's rows placed at their offset within the block, so a block lists every (constraint, body) pair that has a row in it. The matrix J M^-1 J^T plus epsilon and slip on the diagonal is factorised as a block Cholesky, with fill-in blocks taken from the end of the factor's storage. The limits are handled by an active set loop: free rows solve with w = 0 and clamped rows sit at a limit. Each pass either refactorises the free rows or, when few rows are clamped, solves a small system through cached rows of A^-1. The last 30 states of each row are kept as bits, and a repeated state ends the loop with each row set to its majority state.
- With safe time on (`KSAFETIME`, the default), a karma actor whose aggregate parts have a safe time mode cuts its partition's step short: each part's inner ball is swept from the old to the predicted position and the earliest level or terrain hit sets the step, no shorter than the world's 0.001.
- `ACTBot::AdjustAim` aims at a random height between `AutoAimOffset` and `EyeHeight`. With smart shot it aims at the eye when the target is behind low cover.
- Squad members use cue 99 when a player kills themselves.
- `APawn::PostScriptDestroyed` takes the pawn out of the iMUSE music's `mBattleBaddies`, or clears the music's player pawn. Only the Xbox audio subsystem starts iMUSE, so on the server it does nothing.
- `AShadowProjector::UpdateShadow` does nothing for a projector that is already destroyed. The PC (engine `0x104fc230`) has no such test, and neither has `AProjector::Attach`. A pawn whose shadows are turned off destroys its shadow projector but keeps the reference until `ULevel::CleanupDestroyed` clears it. If shadows come back on before then, the pawn's script sets up the dead projector again, and its update attaches it to the level once more. The level's projector list then points at the actor that the cleanup frees, and drawing reads freed memory. On the PC that memory still holds the old actor, so nothing shows. Under the sanitizer it is a use after free, and a crash in the UBSan build. The pawn gets its new projector once the cleanup clears the reference. Turning shadows off and on in the graphics menu and closing it is enough to show it.
- `AEmitter::UpdateParticleProjectors` stops at eight projectors. The PC (engine `0x10479cf0`) has no test: a ninth projector over one emitter is written past the end of the particle material's eight slots. Only the first four are drawn, so nothing looks different.
- `ACTSquadNative::ResetTethers` and `ToggleCautious` skip a squad slot whose pawn is gone. The PC (ctgame `0x10004300` and `0x10004670`) tests neither, and crashes when a member was destroyed while still in the squad.
- The PC clocks about 75 of its functions with the processor's cycle counter, for the times `stat <name>` lists. The port does not carry these clocks, so the times read as nothing: under Render, Node, BSP, DynamicLighting, LightMap, Projector (Render, Attach), Stencil, Visibility (Setup, Traverse, MeshLight), Terrain, DecoLayer, the SkelMesh, StaticMesh and Particles times, and Camera Effects; all times under Physics; all times under Game; and Script, System and Anim. The frame itself is clocked, so `stat fps` and the saved history work. So is the fluid step, which both the PC and the port add to the count of Fluid's Simulate line. A function that differs from the PC's only by such a clock counts as the same.
- `AMenuBase::DrawMenu` puts the mouse on the focused widget by the canvas size, as `FocusOnWidget` does. The PC scales by `NormalToScreenScale`, which is the canvas size only at 800 by 600, so its mouse lands off the widget and its hover takes the focus away.
- On a dedicated server a dying pawn that is torn off gets `LifeSpan = 1` in `Dying.BeginState`, so ragdolls are destroyed after one second.
- `ULevel::GetActorIndex` searches the level's actors from the end. The PC (engine `0x10363390`) searches from the start. An actor is listed once, so the index is the same; from the end it finds actors spawned in play without walking the thousands placed in the map, which it did for every bolt destroyed.
- `ULevel::CompactActors` returns at once for a level that has emptied no actor slot since it was last packed; `DestroyActor` marks the level. The PC (engine `0x10443820`) packs the dynamic actors every tick, about 600 of them in the prologue, on frames that destroyed nothing. The packing itself is the PC's.

## AI natives and pathing

- `AController::execMoveToward` reads its arguments and starts a latent action whose poll ends it on the next tick. The poll asks controller vtable slot 0x224, which returns true in every class. Bots move through CTGame's goals, which call `APawn::moveToward` directly.
- `AController::execPickTarget`: a pawn just short of the best aim only counts when a trace to it is blocked. The tests look inverted, and the code keeps them.
- `AController::LineOfSightTo` ranks the target's cylinder corners by their size in world space, then only tries the first three of the four.
- `FPathHeap` never clears `bOpen` when a node is popped, so a cheaper path found later updates the cost without reopening the node.
- `ASquadMarker::FillParticipants` builds a list of members on cancelable markers in a local array that nothing reads.
- `APlayerController::SetAnchor` (0x100cd7) holds the anchor in `OccupiedNode`. Controllers that are not players do nothing.

## CTGame

- `FMoveMode` objects are static singletons, and `UStateAbstractAttack::CurMoveMode` holds a pointer to one even though script declares an int.
- `ACTBot::MoveWithinRange`: the Y difference uses the pawn's own Y, so it is always zero.
- `DoCornerStep` and `DoCornerReturn`: any direction other than 4 plays the right animation.
- `ACTPlayer::CrossesLineOfFire` compares a squared distance with an unsquared radius, and an unnormalized dot with 0.965.
- `UStateAbstractAttack`: `ComputeMoveMode` leaves `Excluded` unused, and `UpdateSelf` does not recheck `CurMoveMode` before `CanShoot`.
- `ACTBot::SafeToShoot`: the target direction's normalized Z is divided by the distance again before `asin`.
- `UGOAL_GotoSpecial::Replan`: with `bEndInCrouch` and a far goal, the crouch goal is added twice.
- `ACTSquadNative::InitiateMarker` calls marker slot 0x1e0 and ignores the result.
- Missing null checks kept as they are: `IncapReviveSquadLeader` (closest member), `PlayerWentBerserk` (member controllers), `UGOAL_GotoCautious::Replan` and `UStateTether::Plan` (the pawn's squad), Investigate case 6 (the instigator).

## iMUSE

- The library keeps a list of 0x118 byte states, one for each `USoundStreamed` loaded. A file name ending in `_ep` is an episode and `_ol` an overlay. Anything else is a state.
- Only the Xbox audio subsystem starts it (`SetViewport` 0x7564d) and ticks it (`Update` 0x75b00). The channel helpers 0x1a6672 to 0x1a6a17 and 0x1a6cb0 read the subsystem's channels directly, so they are left undecompiled.
- `EndBattle` with a lost battle and no lost music sets the room to none, then falls through to the room path with no room.

## More CTGame

- `ACTBot::DoStandingDodge`: the aim test passes when either yaw or pitch is within `MaxDodgeAngle`. The length is taken with Z, then Z is dropped without renormalizing.
- `UStateWookieeAttack::UpdateSelf`: bit 0x200 of the maneuver mask is always set and never picked, and bit 8 is overridden by every other bit.
- `FindBestIdleCover` tests the radius from the focus to the pawn, not to the node, so every node passes or fails together.
- `FindClosestBactaDispenser` checks `SquadMarker` on the nav spot, not on the dispenser.
- `UStateIdleSquad::EstimateUtility` only seeks cover when `TimeBeforeSeekingCover` is under 0.1.
- `ACTBot::CanStep` measures the right vector with the same sign for both step directions. Only the reach comparison differs.
- The random walk 0xf7107 crashes on a path with no end, and retries forever on a node whose paths all lead back to the previous one.
- Missing null checks kept as they are: the weapon in `UStateSimpleAttack`, the battle droid's `UpdateSelf` and `UStateStationaryAttack::UpdateSelf`; the enemy in `UStateDroidekaAttack::OnActivate`; the instigator in `UStateTurretAttack::ProcessStimulus`.

## Pawn physics and travel

- `APawn::performPhysics` (`0x118cef`) is what walks a pawn. Without it pawns take the actor version and never reach `physWalking`.
- `AController::WantsLedgeCheck` compares a squared distance against half the collision radius, not half of it squared.
- `AActor::execAnimIsInGroup` reads the mesh instance without asking the mesh for it, so it must already exist.
- `AActor::execGetSocketBoneName` keeps looping after a match, so the last matching alias wins. A miss leaves the result untouched.
- The Xbox's `execMoveToward` drops its arguments. CTGame's goals do the moving through `0x102a24`. The latent action only waits on `ACTBot`'s scripted goals (slot `0x224`).
- A bot sent through a door calls `WaitForMover` from script and waits with `bPreparingMove` set until the mover finishes. A door in `TriggerControl` holds it there until the level's trigger fires.
- `UObject::CacheDrivers` reads each `.int` file's `[Public]` section. `Core.*` files with an extension other than `.dll`, `.u` or `.ilk` are registered as languages.
- `startSwimming` takes its vectors by reference. `physWalking` and `physSpider` pass `Velocity` itself as the old velocity, so `Velocity * 2 - OldVelocity` leaves it unchanged for them.
- `findWaterLine` returns without popping its memory mark when it finds water or hits world geometry.
- On GEO_01B, `Commando40Delta0` and `GeonosianWarrior1` are saved in the map with physics 12 (root motion). No code sets it. Every scripted controller on the map starts in `ACTION_WaitForEvent`. Firing `levelstart` by hand ran bot 0's sequence to `DoorTo40Destroyed`; firing that ran it on to `ACTION_TurnTowardPlayer`, which sets physics 1 first and then waits for a player. `Checkpoint` loops in `Saving` until there is a local player pawn. So on a server with no player, the bots wait for events that a player would cause.

## Bugs in the original game

Found while running the port under AddressSanitizer. The port fixes them, with a `port:` comment at each place.

- **Skeletal mesh loading writes past a buffer** (`PackSkinData`, `0x00050be9`). Its two counting passes step over at most 3 influences of a skin entry (`cmp ecx,3` at `0x50c97` and `0x50cdf`), but the pass that writes steps over all of them. An entry with more than 3 makes the counts too high, and the sorted points are copied past the end of their array, by 48 bytes for a mesh in the game's own packages.

## The two releases

The Xbox disc (USA) and the Steam release were built on the same day, 2005-01-26, and share their data:

- All 203 packages both have (`.u`, `.utx`, `.usx`, `.uax`, `.ukx` and `.ka`) are byte-identical. The scripts are the same, so the natives both executables offer them have to agree too.
- Maps differ in form: the disc has them in `LinearMaps`, the PC in `Maps`.
- Music is in `.xwb` and `.xsb` banks on the disc and in `.ogg` files on the PC. Movies are `.xmv` on the disc, `.avi` and `.mpg` on the PC.
- The PC's file names are all lower case while the engine asks for them in mixed case, so a file system that tells case apart needs help.
- The network port is 1000 on the Xbox and 7777 on the PC.
- The PC ships its DLLs twice, in `System` and in `System-Scalar`, the second built without SSE. Only `System`'s run, and every PC address in this project is theirs: see "The two builds of the DLLs" in `docs/pc-ledger.md`.

## Running the campaign maps

Found with `tools/smoke_maps.py`, which starts each of the 57 campaign maps and lets it run.

- When a map has loaded, the game is paused under a `CTLoadingInfo` menu until its button is pressed. `CTPauseHintText` hint screens pause it the same way. `CTTitleCardMenu`, the title cards before a briefing, runs on its own clock, takes about 44 seconds and ignores the keys.
- The briefing maps end themselves: `geo_01briefing`, `ras_01briefing` and `yyy_01briefing` travel to their campaign's first map, `yyy07briefing` to `YYY_06D`, and `epilogue` to `Entry` with the credits menu open.
- `ras_03c` and `yyy_04c` start in the dark. Until low-light vision is turned on (`ToggleHeadlamp`, on X in the PC's `User.ini`) only the helmet, the squad's outlines and the weapon's lights show.
- `UWindowsViewport::Exec` (windrv.dll `0x11105ec0`) answers `GETCURRENTRES` with the view's size as `%ix%i`. The console script asks for it whenever a menu opens or closes, and logs `Couldn't parse GETCURRENTRES result` without it.
- The console script's `Menuing.KeyEvent` uses `CurMenu` again after passing the key to the menu. A key that closes the menu, as the button of the loading menu does, leaves two `Accessed None 'CurMenu'` warnings in the log. The fault is in the game's script, not the port.
- Two `ACTION_SpawnActor` actions, one on `ras_03a` and one on `yyy_04b`, have no actor class in the map file, so each logs `Accessed None` once when its sequence reaches it.
- SDL's `offscreen` video driver gives the port a GL context on the graphics card with no display server. Under Xvfb the same run draws in software at a few frames a second.

## How the PC game finds and joins games

From the PC's `ipdrv.dll`, `gamespymgr.dll`, `windrv.dll`, `system.ini` and scripts. The port has the network driver and the uplink (`src/IpDrv`), and its own `GameSpyMgr` in place of `gamespymgr.dll` (`GameSpyMgr.cpp`, with the packets in `GameSpyQuery.cpp`).

- **Joining by address.** The PC multiplayer menu (`CTMultiplayerPCMenu`) offers Connect to IP, which runs `open <address>` (`MenuPCConnectToIP`). Its test entry opens `127.0.0.1`. A name with a dot in it is looked up on a thread, three tries a second apart; a name without one is taken for a map. The server listens on UDP 7777 (`[URL] Port`, or `PORT=`); a client binds any free port. This is the only way in that works on the PC today, and it works in the port.
- **LAN and Internet lists go through GameSpy.** The menu's other two entries are `GamespyCreateJoinLAN` and `GamespyCreateJoinInternet`. Their browsers send console commands (`GAMESPY BEGIN_LAN_QUERY`, `BEGIN_INTERNET_QUERY`, `GET_QUERY_RESULTS`, `GET_EXT_SERVER_QUERY_RESULTS` and so on), which `windrv.dll` hands to its `GameSpyMgr::Exec`. A LAN query is a GameSpy server browser broadcast to the query port; the list's entry is then joined with `ClientTravel` to its address.
- **The server side is the uplink.** `system.ini` starts `IpDrv.MasterServerUplink` as a server actor with `AdvertiseServer=1`. Its script destroys it when the value is 0, and otherwise calls `GameSpyRegister`, which makes a `GameSpyMgr` and calls `RegisterGame(AdvertiseServer)`. That starts GameSpy's query and reporting on UDP 11138 (`0x2b82`) for the game name `swrcommando`, public on the Internet when `AdvertiseServer` is 2 and LAN only when it is 1. Each tick the script calls `GameSpyThink`, which ticks the manager.
- **Both need GameSpy's servers.** `RegisterGame` and `BeginServerQuery`, LAN or not, first run GameSpy's availability check for `swrcommando` and stop when it fails. With GameSpy gone the PC server answers no LAN query and the LAN list stays empty, so on the PC only Connect to IP is left. The port's `GameSpyMgr` makes no such check: a listen or dedicated server answers queries, and the LAN list finds it.
- **The query packets** (read from `gamespymgr.dll`'s own sending and answering code; no published description was used). A packet to a server is `FE FD`, a type byte and a 4-byte instance the reply echoes, 7 bytes at least. The server (`100078f0`) answers type 0, a query, and type 2, an echo, which it returns as type 5 with up to 32 bytes of what came after the instance. The LAN browse (`1000b540`) broadcasts the echo `FE FD 02 00 00 00 00 00` to 255.255.255.255 on UDP 11138 to 11188 and counts every new address that answers within 2 seconds as a server, then sends each a query `FE FD 00 <instance> FF FF FF`, which asks for all server, player and team keys (an Internet query names the server keys instead: hostname, hostport, numplayers, maxplayers, mapname, gametype, fraglimit, timelimit, numteams and the custom keys 50 `dedicatedserver` and 51 `friendlyfire`). It waits 2.5 seconds for an answer, with at most 10 queries out. The answer (`10007190`) is `00`, the instance, then the server keys as `name\0value\0` pairs closed by `\0`, then players and teams, each a two-byte big-endian count, the key names closed by `\0` and a row of values per player or team; a section with no rows is left out, and nothing past 2 KB is sent. A request whose key lists do not fit gets no answer (`10007480`). The server binds 11138, or the next free port of 100. The port answers and sends the same bytes, so it should find an original PC server on the LAN and be found by an original PC client, if that client got past its availability check; this has not been tried against an original, which does not run here.
- **What a server reports.** Hostname is the replication info's `ServerName`, gamever the level's `EngineVersion`, hostport the game's `GetServerPort`, mapname the level's title, gametype the game's `Acronym` (`DM`, `TD`, `CTF`, `AS`), numplayers and maxplayers the game's, numteams the replication info's `GetNumberofTeams`, gamemode `openplaying`, fraglimit `GoalScore`, timelimit `TimeLimit`, `dedicatedserver` the level's `IsDedicatedServer` and `friendlyfire` the game's `GetFriendlyFirePercent`. Players are the player controllers with a player replication info that are not only spectators, with name, kills as score, deaths, ping and team. `dedicatedserver` is 1 only for the menu's dedicated option, which joins the host as a spectator with `?DedicatedServer=true`; a server started with `-SERVER` alone reports 0, as on the PC.
- **The browser's commands.** The client's `Exec` (`windrv.dll 11101410`) passes `GAMESPY ...` to the manager after `UClient::Exec`, and its `Tick` (`11102ad0`) ticks it after the viewports. The manager's `Exec` (`10002330`) answers the query state as text (`QUERY_ERROR`, `QUERY_NO_BROWSER`, `QUERY_NO_QUERY`, `QUERY_IN_PROGRESS`, `QUERY_NO_RESULTS`, `QUERY_RESULTS_AVAILABLE`), a server as a quoted line ending in `###`, and the extra server and player details with labels the menu's `GameSpyMenuTemplate` localizes. A LAN list is available only when the search is done. The filter string was only sent to the master server, so the LAN list ignores it, on the PC and in the port.
- **The Internet list.** The PC asked GameSpy's master server for the list. The port knows no master server: `[IpDrv.GameSpyMgr] MasterServer` is empty, the port does not contact one, and the Internet list comes back empty. Reporting to a master (`AdvertiseServer=2`) is not written either; such a server is still found on the LAN. What the PC's `gamespymgr.dll` sends and expects is described under "What a master server would have to speak" below, for a later change that adds one.
- **CD keys.** Every 5 seconds the uplink sends each new client a random 8-character challenge (`ClientValidate`) and gives it a GameSpy id. The client answers through the exe's `GameSpyCDKeyResponseInterface::GetResponse`; the server hands challenge, answer and the client's address to `GameSpyMgr::AuthCDKey`. When GameSpy reports a bad key, the uplink tells the player "Your CD key is invalid or in use by another player.", calls `ClientSetBadCDKey`, sends `BADCDKEY` and closes the connection. Keys of clients that left are released with `ReleaseCDKey`. The port's launcher answers every challenge with an empty string, so a port server never asks; when it is asked, the port's `AuthCDKey` accepts at once. Against an original PC server a port client would answer the challenge with an empty string, which GameSpy's check would refuse, but an original server cannot run its check now that GameSpy is gone, so whether it would turn the client away depends on what it does with a check that never answers; this has not been tried.
- **Two servers on one machine.** The PC's network driver (`UTcpNetDriver::InitBase`, ipdrv 0x10711be0) sets `SO_REUSEADDR` on its socket, and so does the port's, so a second server binds 7777 too and clients reach only one of the two, on the PC as in the port; give it its own `PORT=`. The query port moves on by itself.
- **Not used on the PC.** The Epic master server client (`MasterServerClient`, `ServerQueryClient`, `LANQueryClient`) is in `ipdrv.u` but no menu uses it, so `AutoPatch.txt` (written by `WriteAutoPatchFile` into the System folder when such a server answers `UPGRADE`) and `LaunchAutoUpdate` (`Setup.exe autopatch` on the PC) are never reached. `UdpBeacon` is a server actor, but `DoBeacon=False`, and the beacon list (`MenuLanGames`) is the Xbox menu's. `AllowDownloads=False` and there is no HTTP download manager, so a client never downloads a package.

## Multiplayer played on one machine

What the port's multiplayer does, seen with servers and clients on one Linux machine, all on 127.0.0.1 (`AIWHA_SERVERTEST` and `AIWHA_AUTOTEST_MODE=mpclient`, `src/Port/Common/PortNetTest.cpp`, and `tools/smoke_mp.py`). Each comes from the PC's own scripts and code; none of it was changed in the port.

- **Passwords.** With `GamePassword` set, a client whose address carries the right `?Password=` joins; a wrong one is refused with `WRONGPW` and none with `NEEDPW` (`AccessControl.PreLogin`). The PC's menus have no password prompt: `PasswordPromptMenu` is not set in the game's scripts, and its engine never calls the script's `ConnectFailure`, so a refused client goes back to the menus' map with no message. A server with no password lets in a client that brings one.
- **A full server** refuses a joiner with "Server is already at capacity." A client joining from the LAN list stays on the list's menu and shows nothing, as the PC's menus draw no progress message there.
- **Connections that go quiet.** A client killed in the middle of a match is dropped 120 seconds after its last packet: the script's `ServerShortTimeout` sets the connection's short timeout once it is in, and `UNetConnection::Tick` then uses `ConnectionTimeout`; before that it is the 150-second `InitialConnectTimeout`. A refused client's last packets can open a connection on the server again, which times out the same way. A client that leaves with `disconnect` and joins again comes back with a score of 0.
- **The server going away.** When a dedicated server quits, its clients go to `MenuConnectionFailed`. So does a player kicked by the game's `GameInfo.Kick`, which nothing in the PC's scripts or menus calls: there is no admin login or kick command a player can reach, on the PC or in the port.
- **Matches end and the map list goes on.** Deathmatch to its goal score, team deathmatch hosted from the menu, capture the flag and assault each end and travel to the next map of their list, and the clients follow; six travels in a row were played with two clients. A map list is read from `Maps+=` lines, as the game writes it: a plain `Maps=` line, as a person might write by hand, replaces the list with its one map. With the game's own lists, which are empty, `GetNextMap` logs an out-of-bounds read.
- **Every multiplayer map** (`tools/smoke_mp.py`, a dedicated server and two clients, 60 seconds each): the nine `ctf_` maps with capture the flag and the eleven `dm_` maps with deathmatch were joined by both clients and played with kills each way, and every process quit by itself, with no crash or critical error. `1138` and `mpcustom` have one player start each, so a second player cannot spawn while the first stands on it (`Couldn't spawn player`). Neither is meant for multiplayer: the host menu offers only the maps of `System/XMapList.int`, through `xUtil.GetMapList` with the game type's `MapPrefix` (DM, TD, CTF, AS) and `bNetworkOK`, and that list names the nine `ctf_` maps (CTF and AS) and the eleven `dm_` maps (DM and TD), not these two. `tools/smoke_mp.py` plays the maps of that list.
- **Ping.** The ping a client shows for itself is worked out by the client's script from the moves the server sends back, not sent by the server. After the match ends the server sends none, so it climbs to 250, shown as 1000 on the scoreboard (4 times the value); the 876 seen once was that climb. During a match it is a few milliseconds on one machine.
- **Script warnings that come from the game's scripts:** `ProcessServerTravel` reads every player's team in deathmatch, where there is none (`Accessed None`); `MPPawn.DropGameObject` reads a pawn's controller when the pawn has none (`Accessed None`), when a flag carrier is killed; `Menuing.KeyEvent` reads the menu Escape has just closed; `Weapon.BringUp` and `Pawn.ServerChangedWeapon` read the owner and inventory of a pawn killed while it brings up its weapon, which the server test's instant kills cause.
- **Kills on a client are 0, and that is the game's.** `PlayerReplicationInfo.Kills` is in neither the script's replication block nor the native list (`APlayerReplicationInfo::GetOptimizedRepList`, which the ledger checked by hand against the PC's engine.dll 0x103b7f10), so a client never receives it as the match goes on; it learns its kills only from `MPPlayer.ClientSendStats`, when the stats screen asks the server (`ServerUpdateStats`). `Score` and `Deaths` are replicated, and the scoreboard (`DMScoreboard`, `TDScoreboard`) draws those, so it is right on a client; the 0 was the client test reading `Kills`, which it no longer reports. Seen the same with the server test's kills and with real shooting (below).
- **`Accessed None: Game` in `Pawn.Died` on a client after the server quits, also the game's.** The client goes to `MenuConnectionFailed`, and `UGameEngine::UnloadCurrentMap` first destroys the viewport's pawn and controller with `DestroyActor(..., 0)`, as the PC does (engine.dll 0x104185b0 passes 0 for both). On a client neither is the level's to destroy (its role is below authority), so `ULevel::DestroyActor` (PC 0x10443280, judged the same) refuses both. Deleting the net driver then closes the connection, and `UPlayer::Destroy` (PC 0x10498080, the same) destroys the controller with force while it still has its pawn; the game's `PlayerController.Destroyed` then calls `Pawn.Died` with `Suicided`, which runs on the client and reads `Level.Game`, which a client has none of, three times.
- **A match played as a player plays it** (a dedicated server with team deathmatch on `dm_powsmall`, goal score 5, a map list of `dm_powsmall` and `dm_canyon`, and two clients that shoot each other with `AIWHA_MP_FIGHT`; the server test only brought them together, `AIWHA_SERVERTEST_MEETEVERY`, and killed no one). One client joined through the menus: start screen, MULTIPLAYER, LAN, JOIN LAN GAME, the server in the list (map, game type, players and ping, and its keys), JOIN; then the team menu, the wait for other players and the countdown to the start, the kill and death messages and the respawn countdown, the team scores at the top of the HUD, the scoreboard mid-match (`ShowScores`) and at the end with the winner, and the travel to `dm_canyon`, where both clients chose teams again and played a second match to its end. Everything looked and behaved as it should. Seen besides, all from the game's scripts: each client logs `Accessed None: PlayerReplicationInfo` once in `PlayerController.ChooseTeam.BeginState` as it joins a team game, because the server's call that puts it in that state arrives before its replication info has (the server's `ServerTickClients` and `ProcessRemoteFunction` are judged the same as the PC's); and `TDGame.ScoreKill` logs three `Accessed None` for a death with no killer, which costs the player and the team a point, so a team score can go below 0. Those deaths are falls: on `dm_canyon` a fighting client chasing the other walks off the edge and lands on the canyon floor, about 4,000 units below, and the server's pawn dies of `Falling` damage, which has no instigator (three runs of two minutes and more, one or two falls a run; every other death was a weapon's, or the player leaving at the end; plain deathmatch counts the same falls with no warning). For a death with no killer the script takes the point from the victim's team, then names the killer's team to `TeamScoreEvent`, and the killer is None: those are the three warnings, the game's own. The player's own ping on the end-of-match scoreboard is the climb described under "Ping".
- **Changing the map from the host.** The console's `SERVERTRAVEL <url>` is a dedicated server's command: `UGameEngine::Exec` (PC 0x1041c5c0) takes it only where the process is a server and not a client, so a PC listen host ignores it, and so does the port's. A listen host's player has `SWITCHLEVEL <url>` instead (`PlayerController.SwitchLevel`, which acts in single player and on a listen host). On a listen host with one client `SERVERTRAVEL` did nothing, and `SWITCHLEVEL` moved the host and the client to the new map. The script's `Admin` class has a `Switch` command and passes any other to the server's console, but nothing makes a player an `Admin`: `AccessControl.AdminLogin` is never called.
- **A tied match does not end at its time limit.** At the limit the game's script goes into overtime when the scores are equal, and says so once. It then asks again every second and refuses each time while the scores are equal, so the time limit alone never ends a tie. In capture the flag and team deathmatch the match ends when the scores stop being equal (a capture ends it at once) or when no player is left. A match with rounds, as assault has (3 by default), ends with its last round even when tied. All of this is in `DMGame`, `TDGame`, `CTFGame` and `GameInfo`; no native code takes part, so the PC does the same.
- **Script warnings from the order things reach a client.** These are the PC's too: every native function on their way (`ULevel::ServerTickClients`, `UActorChannel::ReplicateActor` and `SetChannelActor`, `UPackageMapLevel::SerializeObject`, `UNetConnection::Destroy`, `UActorChannel::Destroy`) was read against the PC and does the same.
  - `ChooseTeam.BeginState` on a client in a team game, with no player info. The server puts a new player in `ChooseTeam`. The client learns its state from the server's answer to its first move (`ClientAdjustPosition`, unreliable), while the controller's `PlayerReplicationInfo` is a property that can only be sent once the server has opened the player info's own channel. The player info's priority is 0.5 (`AActor::GetNetPriority`, PC 0x103ba720: a tenth of its 5 updates a second), where a mover's is 2.7 and the controller's 3, so on a map with many movers the state comes first. The warning's line only clears the client's copy of the team, which the server sends anyway, so nothing is lost.
  - `MPPlayer.PlayerWalking.ProcessMove` on a client, with no pawn: the client plays its unanswered moves again after a correction (`ClientUpdatePosition`), and one of them was a dodge or a double tap while the pawn is gone or not there yet.
  - `Pawn.Died` on a client, with no `Level.Game`, comes when any level is left with a living pawn, a travel or another join as well as the server quitting (above).
- **Script warnings on the host from the game's own rules.** `ProcessServerTravel` reads the team of every remote player: none has one in deathmatch, and in team games a player still choosing has none. `CTFGame.CheckEndGame` reads the winning team's flag when a match with rounds ends tied and there is no winner. `TDGame.ScoreKill` reads the killer's team when a player dies with no killer, as from a fall.
- **The last kill reaches the scoreboard before the map changes.** The PC sends no final update: `UNetDriver::PreServerTravel` (0x10301a10) is empty. It does not need one, because the old connection goes on until the host unloads the map: `EndTimeDelay` and `RestartWait` (4 and 10 seconds by default) from the end to `ProcessServerTravel`, then `ServerTravelPause` (4 seconds), with the player info sent up to five times a second. The client test saw one scoreboard differ because it compared the client's board of the moment the match ended; it now compares the last board before the client travels.
- **The death camera** is the script's (`MPPlayer.Dead`, `PlayerController.CalcBehindView`): it looks for the longest of 16 views around the body, and each is cut short by a trace from the body, 10 units wide, against the world only. When the body lies too close to a wall the camera keeps its last good place. In three runs with a kill every 3 or 4 seconds (dm_canyon, dm_powsmall, dm_underpass) no death view on host or client had its camera in solid ground, so the one view seen against black in #126 was not explained by it and did not come back.
- **Other ways in.** CONNECT TO IP in the MULTIPLAYER menu takes an address typed in and joins with OK, and `open 127.0.0.1` from the console joins too. A listen host (the map's URL with `?Listen`) with two clients played two whole team matches and both travels, its own player fighting as the clients did.

## Playing the campaign maps to their ends

Found with `tools/smoke_maps.py --drive` and `--campaign`, whose autopilot (`src/Port/Common/PortAutopilot.cpp`) plays each map with the keys.

- What a level waits for is in its `ScriptedController`s: `ACTION_WaitForEvent` sets the controller's `Tag` to the event and ends when anything triggers that event, and `ACTION_WaitForPlayer` ends when the player is near the controller's pawn and can see it. Triggers, use triggers, markers, pawns (on death), counters and factories (`ExhaustedEvent`, once what they made is dead) are what trigger the events.
- `Trigger.IsRelevant` ignores every touch while `bInitiallyActive` is off and lets its `TriggerType` choose who may touch it (player, any pawn, a class, or only shots for type 4). A trigger that fires once turns its collision off.
- The Geonosis maps point the helmet's objective tracker (`UHelmet::ObjectiveActor` or `ObjectivePosition` while `bShowObjectiveTracker`) at where the player goes next, and move it on as the player passes triggers. Some of the scripts that move it wait for their trigger in a loop: each touch shows the tracker again and the script goes back to waiting, so such a wait never ends. That is how the maps are built.
- Many waits are for things a player may never do: lines for going the wrong way, or for standing in a side room. They stay open all map long.
- The game's `QuickSave` does nothing on the prologue map (`PRO`), and every save's name starts with the current profile's name. With no profile loaded the save folder refuses the name, so a map started from the command line writes no checkpoint and no save. The smoke runs make a profile of their own (`AIWHA_SMOKE_PROFILE`).
- The `CTLoadingInfo.Init` and `MenuBase.Init` warnings (`Accessed None: Owner`) are the game's own. The PC's `UConsole::execCreateLoadingMenu` (engine.dll `0x103eb870`) spawns the loading menu in the entry level with every optional argument of `SpawnActor` zero, the owner too, as the port does, and the menu's `Init` reads its owner.
- The `ACTION_StopFactorySpawning.InitActionFor` warning (`Accessed None`, through `SpawnedActors`) is the game's own. With `DestroyFactoryOffspring` the action destroys each actor in the factory's list without passing over an empty slot, and slots are emptied whenever the engine clears the references to destroyed actors (`ULevel::CleanupDestroyed`, which every save forces and which the ledger judges the same on the PC) before the factory's own timer prunes its list.
- The `ScriptedSequence.SetActions` warning ("has a NULL action in slot 4") on `geo_03a` is the game's own. In the map's package, `ScriptedTrigger77`'s `Actions` list has five entries, and the fifth is empty.
- The `Factory.PostBeginPlay` warnings ("has no prototype") on `PRO` are the game's own. `PawnFactory0` and `PawnFactory2` in the map's package set no `Prototype`, and the class has no default for it. `PawnFactory.PostBeginPlay` copies `Prototype` to `InternalPrototype` before the check.
- The `ScriptedTriggerController.Scripting.Tick` warning (`Accessed None: CurrentAction`), once per map start on `geo_01b`, is the game's own. `ScriptedTrigger2` there starts with `ACTION_WaitForEvent`, whose condition (a `TriggeredCondition` with that tag) is already enabled, so the action does not wait. The rest of its actions are instant, and `InitializeFor` runs through the whole list in `PostBeginPlay` and leaves `CurrentAction` empty. The controller's first tick then runs its `Tick` event before its state code. That is the PC's order too: `AActor::TickAuthoritative` (engine.dll `0x1044b890`) calls the event and then `ProcessState`. So `Tick` reads the empty action before `Begin` can destroy the controller. `ScriptedController`'s own `Tick` checks for an empty action, but the subclass's `Tick` does not.
- A quick save is loaded back by opening the map again with the save, and the player put in is the one in the save. In the port that holds only if the profile was loaded before the map was opened. If the profile is made after the map is open, as a run from the command line would do it, the quick load puts the player back at the start of the map. Why has not been looked into. The smoke runs therefore open the map again once their profile is made.
- **"Freezes at the first hint menu" were the test aid's, not the game's or the driver's.** `AIWHA_SMOKE_PROFILE` (which `--drive` and `--save-check` set) makes a profile and then opens the same map again, and waited for the new level. The aid knew a new level by its address and its map's name. The name is the same, and now and then the new `ULevel` is allocated exactly where the old one was; then the aid never saw the map open again, pressed nothing, and the first hint screen kept the game paused for ever while frames went on being drawn. A core of such a run showed it: the main loop's clock was still ticking at 24 ms a frame six minutes later, the aid still waited for the level, and its level pointer was already the game's. One stack from such a run ends in the graphics driver, because every frame does. Other runs met it about once in twenty, but it did not come by itself in 110 starts made to look for it, two at a time beside two to five other games: 50 of the old build on `GEO_01C`, and 12 each of the new one (which logs when a level comes back at the old address) plain, with four busy processes beside it, on `ras_02b`, `yyy_35a`, `geo_01a` and `geo_04a`, without the autopilot, and dumping every 30th frame. So what makes it likelier is not known; vsync was not varied. Making the aid's pointer equal by hand in `gdb` stopped the old build at the first hint, and the new build played on. `UGameEngine::LoadMap` now counts the levels it loads (`GPortLevelLoads`), and the smoke and network aids go by that. A player's game cannot stop this way: nothing in the engine tells levels apart by address.

## What a master server would have to speak

From `gamespymgr.dll`'s own code (Ghidra; no SDK source or published description used). The port contacts no master server and has none of this; a community master server would have to answer what follows for the PC game, and a later change to the port could send it. Every name below is built from the game name `swrcommando`. The game's secret key, which the list's encryption needs, is a string the `GameSpyMgr` constructor (0x100010a0) copies into the manager at offset 0x10, from where `CreateServerBrowser` (0x100014f0) and `RegisterGame` (0x10002e80) pass it on; it is not repeated here.

- **The availability check** (0x100053c0), which both the server and the browser run first: one UDP packet to `swrcommando.available.gamespy.com`, port 27900: the byte 9, four zero bytes, and the game name with its terminating zero. The game waits for an answer and stops when none comes or the answer says the game is not available. The port skips the check.
- **A server reporting itself** (`AdvertiseServer=2`; set up in 0x10007c10, sent by 0x10008280) on its query socket (UDP 11138 or the next free port) to `swrcommando.master.gamespy.com`, port 27900. A heartbeat is the byte 3, the server's 4-byte instance key (4 random bytes chosen at start), then `name\0value\0` pairs: `localip0` to `localip4` (the machine's addresses), `localport` (the query port), `natneg` (0 or 1), `statechanged` with a reason when the state changed, `gamename`, and `publicip` and `publicport` once the master has said what they are; then a zero byte and the server, player and team sections of a full query answer (the layout under "The query packets" above). It goes out every 60 seconds, at once when the state changes (at most every 10 seconds), and with `statechanged` 3 again every 10 seconds while the master has sent no challenge; after 3 of those the game gives up with "No challenge value was received from the master server." (0x100088e0). A keep-alive goes out every 20 seconds. The master's answers arrive on the same socket, beside the queries the server answers; the master sends a challenge that the server must answer before it is listed.
- **The browser asking for the list** (0x1000b350): a TCP connection to `swrcommando.ms<N>.gamespy.com`, port 28910, where N is a hash of the game name, 0 to 19 (0x10009fa0: for each character in lower case, `hash = hash * 0x9ccf9319 + c`, then the remainder by 20). The request is a 2-byte big-endian length of the whole request, the bytes 0, 1 and 3, a 4-byte big-endian set of option flags, the game name twice (the game asked for and the game asking, each ending in a zero), an 8-byte client challenge of printable characters (0x1000a190), the filter string (`SET_QUERY_FILTER_STRING`, at most 256 characters) and the list of keys wanted (at most 256), each ending in a zero, then another 4-byte value, and 4 or 8 more bytes when flags 0x08 (an alternate source address) or 0x80 (a limit on the number of servers) are set.
- **The list that comes back** (0x1000a920): first an unencrypted header, one byte XORed with 0xEC giving the length of random bytes that follow, then one byte XORed with 0xEA giving the length of the server's challenge, which follows. The rest is encrypted with a key made from the game's secret key, the client challenge and the server challenge (set up by 0x1000a3f0, applied by 0x1000d480). Decrypted, it is: the asking client's public address (4 bytes) and the default query port (2 bytes; 0xFFFF means an error message follows instead); a count byte and that many keys, each a type byte (0 text, 1 byte, 2 short) and its name; a count byte and that many common text values, which servers refer to by number; then the servers. Each server (0x1000a800, 0x1000a5e0) starts with a flags byte and its address (4 bytes); flag 0x10 adds a 2-byte port, 0x02 a private address and 0x20 its port, 0x08 an extra 4-byte address, and 0x40 the values of the keys asked for, in their order (a text value is either 0xFF and the text, or the number of a common value). Flag 0x80 marks a server whose full details follow as a key list. The list ends with a server entry whose address is 0xFFFFFFFF. The browser then queries each listed server directly with the UDP query above, as the LAN list does.
- What else the browser sends on that connection (requests for one server's details, NAT negotiation, keep-alives) has not been worked out yet.

## The squad on the campaign maps

Found while looking for why the squad on `GEO_01C` never left where the map starts it. Every squad function on the way (`AssignMovementRoles`, `MakeFreeAgent`, `ResetTethers`, `SetupMemberTether`, `PrepareObjective`, `CheckGotoForCompletion`, `Update`, `GetMember`, `AddToSquad`, `ACTBot::IsAvailable`, `StateChanged`, `MakeDecision`, and `StateIdleSquad`'s and `StateTether`'s utilities, activation and update) reads the same on the PC (`ctgame.dll`, `engine.dll`) as in the port. The fault was in the autopilot, not in the squad.

- **Movement roles.** In each squad, role 0 is a member that is not available (scripted, dead, or the player), 1 is being assigned, 2 is a free agent, and 3, 4 and 5 are the point man and the two behind him, nearest the formation focus first. Only `AssignMovementRoles` with its force flag, which `ChangeStance` and `PrepareObjective` use, turns a free agent back into a mover. A member that takes cover in `StateIdleSquad` makes itself a free agent (`MakeFreeAgent`, squad vtable slot `0x1f0`), and so does one that starts a fight.
- **Search and destroy** (`StanceSearchAndDestroy`, the stance `GEO_01C` starts in) ties the members to the squad's next goto objective (`TetherType` 2, the formation focus). A goto objective is complete when the member with role 3 comes within its radius, or, for `SO_GotoUnlessEvent`, when its event happens. Each completed goto forces the roles again, so the squad moves on to the next one.
- **Why the squad stood still on `GEO_01C`.** The squad's first objective is `PathNode203` unless `WindowDestroyed`. The map's own start script sets the stance while the three commandos are still in their scripted rappel, so `PrepareObjective`'s forced assignment finds none of them available and gives them all role 0. When their scripts end they take cover, which makes them free agents, so no member has role 3 and the goto can only end by its event. `WindowDestroyed` is the `DestroyedState.Event` of `WindowShatter_Test1`, the glass the player has to shoot out. Breaking it also triggers the other props and the two `BlockedPath` nodes tagged `WindowDestroyed`, which opens the squad's way on. The autopilot had walked into the glass and then put the player beyond it with its teleport fallback, so the window was never broken. Once it is broken (by the autopilot shooting it, or by `CauseEvent WindowDestroyed`) the objective completes, the roles are forced to 3, 4 and 5, and the squad fights its way to the breach door on its own.
- **Ordering a marker.** `CTPlayer.Use` orders the squad onto a marker only when the key is pressed while the marker is the player's target (target types 4, order, and 5, cancel). `SelectTargetType` gets a marker either from the trace along the view or from the helmet's marker icons: the icon of the actor that carries the marker, drawn `HUDMarkerIconZOffset` above that actor, has to cover the middle of the screen. A press made before the marker is targeted, and then held, orders nothing; that is why the breach door had stayed locked. The game sets no distance on an order: only the trace or the icon has to find the marker.
- **A marker broken off.** On `GEO_01C` a Super Battle Droid stands by the breach door. Ordered onto the breach while it lives, the squad stacks, then turns on it (`StateSquadAttack`, the stance changed to `StanceEngageTarget`), and the marker goes back to `Enabled` for the player to order again. The squad blows the door once the droid is dead and the order is given again. The attack states that interrupt the marker (`UStateSquadAttack` and the ones it builds on) read the same on the PC.
- **The rest of the squad, marker, state and goal classes** of `ctgame.dll` were then compared function by function. What differed is written from the PC's code; `progress/pc/reviewed.csv` names each. Most were overrides the PC's classes have and ours did not: the Xbox linker keeps one copy of functions with the same code, so a class's own override showed up only under another class's name. The ones that change what the squad does: a cautious goto (`UGOAL_GotoCautious::OnActivate`) plans its way from cover to cover when it starts, and idle members (`UStateIdleSquad::OnResume`) drop their old goals when they come back to idling.
- **A downed player while the squad is on a marker.** A member on a marker stays on it: its marker state has utility 1.0, above the 0.5 of the heal goal the squad hands out by itself, and a fight (0.6) comes before that heal too. So the squad finishes the marker, or breaks it off to fight, and then one of them revives the player. The PC's utilities are the same. Seen on `GEO_01C`: downed 0.2, 2 and 13 seconds after ordering the breach, the player was revived each time, 40 to 70 seconds later: after the breach, or, in the first case, after the fight the squad broke the breach off for. While an enemy is in view nobody comes: with the autopilot mortal, the player lay by the Super Battle Droid for one to four minutes, before this comparison's changes as after them, with the squad in `StateSquadAttack` nearly all that time.
- **The downed screen's orders.** Down and Enter recalls the squad to revive (`IncapReviveSquadLeader`, PC 0x10001a80): the nearest member's marker is cancelled if it may be, and the player's own revive marker is ordered. Up and Enter has the squad carry on (`IncapMaintainOrders`, PC 0x10001a50), which cancels that revive. Both work. On the breach door of `GEO_01C` the recall does nothing: the map gives `MarkerDoorBreach17` `bCanCancelAfterUnderway` False, so nobody can leave it, and the revive marker finds every member busy. The PC makes the same test.
- **Lying downed too long loses the mission.** Once the breach door is open Sun Fac runs for his ship, and if he reaches it the map triggers `MissionFailed`, whose script (`ScriptedTrigger21`) kills the squad and the player to end the level. That comes about 55 seconds after the door opens, and the snipe marker has to be ordered well before. The autopilot often orders it only after 40 seconds, so a run in which it is held up, or has first gone back for the consoles, fails there with god mode on too.
- **The consoles in the strategy room** (`StaticProp7`, `StaticProp8`, whose end triggers `DestroyHolo`) do break under the player's fire. Their mesh stands about 180 units from the actor's `Location`, and the autopilot shot at the `Location`; it now aims at the middle of a prop's box.
- **The `SavedTrigger` warnings of two doors are the game's own.** `BreachDoor.OpenDoor` sends the door to `TriggerControl`'s `Open` label with no trigger, and that code calls `SavedTrigger.EndEvent()` without a test. The other door is counted as triggered before it has a trigger: `Trigger42` calls `OnlyAffectPawns` as the map starts, which touches the two droids already standing in it. The PC's `execOnlyAffectPawns` and `SetCollision` do the same.
- **An idle member flips between `StateIdleSquad` and `StateScriptWrapper`** about three times a second when it has no enemy and nothing to do (seen on Commando07). It follows from the PC's utilities, which the port has, and the port did it before this comparison too.
- **To try a downed player** in a run, `AIWHA_DOWN_TEST=<marker>,<seconds>[,<keys>]` (`PortAiTrace.cpp`) downs the player that long after a marker is ordered, and can press the downed screen's keys.
- The `ACTION_IfCondition.ProceedToNextAction` (`Accessed None: T`) and `ACTION_TeleportToPoint.InitActionFor` (`Accessed None: Dest`) warnings on `GEO_01C`, about 150 of each in ten minutes, are the game's own. `ScriptedTrigger9` loops on a timer through an `ACTION_IfCondition` whose `TriggeredConditionTag`, `ShieldActivated`, no actor in the map has, and through an `ACTION_TeleportToPoint` to `Sunfac`, the tag of the Sun Fac, which is gone once he is killed.

## The bots' code compared with the PC's

`ACTBot`, its goals and goal queues, its states, move modes and local situation (`ctgame.dll`) and the engine's hearing, sight and stimuli were read function by function against the port. `progress/pc/reviewed.csv` names each difference and says whether the source had been misread or an override was lost. What changes how the bots behave:

- **Who hit it.** A bot notices the pawn that last hit it, seen or not, for 6 seconds (`CanSeeOrHear`, PC 0x10011900). On the Xbox it is 0.1 seconds, less than the time between two decisions, so there most hits from out of view went unanswered. The port had 3 seconds for the player's squad and the Xbox's for all others.
- **A melee bot's way to its enemy** also counts when it ends at a node next to the enemy's (`CanPathNear`).
- **The corner move mode** steps out and shoots only on the offensive, and keeps to the corner after a shot. The port also shot on the defensive, and chose a new move mode after every shot.
- **A move mode chosen again begins again.** A squad member chooses how to fight every 3 seconds. When the choice is the one it already had, the PC starts that mode over: a new step, lean, corner shot, grenade or dodge. The port left it as it was until the mode changed (`UStateAbstractAttack::SetMoveMode`, PC ctgame 0x10035d40).
- **Exactly half a turn.** Yaw differences are 16 bits wide, and the size of -32768 in 16 bits is -32768 again. Where both builds keep the size in 16 bits, a bot told to turn exactly half round counts as facing the right way at once (`UGOAL_TurnTo`, `UGOAL_MoveAndRotate`, PC ctgame 0x10034ad0 and 0x10033ee0, as the script's `FinishRotation` does), and an attacker aiming exactly the other way still makes a bot dodge (0x1000e9a0, 0x1000f010). Where they widen it first, a bot exactly half a turn from its enemy has not acquired it (`APawn::startNewPhysics`, PC engine 0x10494170). The port had all five the other way round. No other 16-bit sum in `ctgame.dll` or `ctmarkers.dll` differs.
- **A scavenger droid's jump at the player's head is left to chance.** `StateFlyingAttack` (PC ctgame 0x100386d0) asks the enemy's controller for `ExecutingCriticalGoal` as if it were a bot's. In a player's controller that place holds the first number of the view matrix (`RenderWorldToCamera`), so the answer is a low bit of a number that changes with every turn of the view: in effect a coin tossed each time the droid decides. The port read whatever its own 64-bit layout had there, another number of the same matrix; it now reads the PC's. The jump is offered only while the droid is within the player's field of view, never from behind.
- **A squad member on a snipe or grenade marker** drops its old goals after a reflex, such as a dodge or a pain animation (`UStateMarkerAttack`'s `OnResume` slot holds `UStateObject::ClearGoals`).
- **A destroyed bot** goes through `AActor::Destroy`. The port had it skip to `UObject::Destroy`, because the Xbox function table named 0x0010bcc5 wrongly.
- **`AnswerMelee` is gone.** The port had added it (76600b9, 2026-12-12); no Xbox function does it, nor any on the PC. A member of the player's squad hit from within 300 units decided again at once with the attacker as the enemy to take, and after a second hit within 8 seconds dropped a marker job the player could have cancelled. It stood in for what the PC's 6-second memory of who hit a bot now does. Without it, on GEO_01C, a member with no job still turns on a close attacker: mostly before the first blow lands, as it has seen the enemy come, otherwise within 3 seconds. A member at work on a marker does not. The PC turns a member's combat off once the job is underway (`ACTMarker::UnderwayCallback`, PC 0x10001180), so on a door breach it takes note of the attacker, keeps to the job and is hit until the job is done, it goes down, or the player cancels. With `AnswerMelee` it left the breach at the second blow.

Three things can make a ledger row read "same" while the port differs, as it compares the PC with the Xbox and not with the port's source: an override the Xbox linker folded into another class's copy, source that was misread from both, and a hand check that was itself wrong. `CanSeeOrHear`'s row was one of the last kind.

## The engine's navigation, controller and perception compared with the PC's

240 functions of `engine.dll` were read line by line against the port: path finding and the navigation graph (94), the controller's latent movement and state (73), and sight, hearing, stimuli and the pawn's state and team tests (73). Seven were wrong. In each the PC and the Xbox agree and the port's source had been misread, so the ledger's "same" could not show it. `progress/pc/reviewed.csv` names them.

- **Jumping over a wall.** `PickWallAdjust` lets a stuck pawn try a jump when it has `bCanLedgeFall`. The port asked for `bCanJump`, which commandos, Trandoshans, Geonosian drones and Wookiees do not have.
- **Waiting for a door or lift.** `SetupMoveToward` leaves `bPreparingMove` alone. The port cleared it, so a bot stopped waiting at its next move.
- **An idle gunner.** `GetFocusLocation` follows the pawn's rotation when the controller is focused on its own pawn. The port followed the controller's desired rotation, which may be old. Turrets ask for this point.
- **Flashes and view shake.** `PlayerCanSeeMe` tests the view cone along the player controller's rotation; the port used the pawn's, whose pitch the game limits. In a standalone game most actors only ask when they were last drawn, but every actor starts with `bJustTeleported` set, so an emitter with a bloom or shake makes the full test as it appears (`Emitter.PostNetBeginPlay`).
- **Nothing to see in play:** `FinishAnim` in a controller's state (no script uses it), and `FinishRotation` at exactly half a turn.

This engine has no `FindPathToward`, `FindPathTo`, `FindRandomDest`, `MoveTo`, `StrafeTo`, `SeePawn`, `ShowSelf` or `MakeNoise`. Routes come from `APawn::FindPath` over the levels' region matrices, `MoveToward` only waits for the goals in `ctgame.dll`, and bots hear stimuli.

## The F classes of core.dll compared with the PC's

The 318 functions of `core.dll` that no other reading had were read against the port: the classes whose names start with F (archives, strings, names, vectors, ranges, bit streams, memory stacks) and the 83 functions without a name. Six things differed:

- **A suppressed log event** (`FOutputDevice::Log`, `0x10149240` and `0x10149270`). The PC drops the text when `System.ini` suppresses `Log`, as `Logf` does; ours wrote it.
- **Children of a folded stat record** (`FStatRecord`'s constructor, `0x10169830`). A record made under a parent that already has a child of its name goes below that one with an empty name, and the PC then hangs the record's own children on the one that is shown. Ours hung them on the empty one.
- **The classes `Exporter` and `ObjectExporterT3D`** (registered at `0x1017f9b0` and `0x1017fa30`) are not transient.
- **An identifier as text** (`FGuid::String`, `0x10104d00`) comes in a shared rotating buffer, so two of them can stand in one line. Ours had one buffer.
- **The flags of the empty name** (`FName::GetFlags`, `0x10107950`) are those of `None`, not zero. Nothing asks for them.
- **What the build, the system and the processor are called before the start fills them in** (`0x1017f750`, `0x1017f770`, `0x1017f790`): "No Label", "No OS", "No CPU".

These stay as they are, on purpose:

- **The PC's allocators**: `FMalloc`'s watermark and its tagged `Malloc`, the error allocator that stands in before the real one exists (`0x10102240` to `0x10103990`) and `FFixedPoolAlloc`. The port uses the C library's. The stand-in file manager (`0x10102f90`, `0x10102fb0`) goes with them.
- **What the memory reports count of the stacks and the cache** (`FMemStack::Serialize`, `FMemCache::Serialize`): the port reports zero there, because its allocator is another.
- **`FFileStream`**, a thread that reads files ahead. `core.dll` starts and stops it, but no other binary of the game opens a stream.
- **Reading ahead in the file reader** (`0x1016f3f0`): the C library buffers the port's files.
- **The cycle counters for scripts' natives and for finding and loading objects** (`0x1017fef0`, `0x101821f0`, `0x10182210`): the port times these with its own profiler.
- **`FRange::GetRand`** (`0x10115670`): an empty range gives its value without a roll. The value is the PC's; only the `rand()` call is saved.
- **Functions no call was found to** in the game's binaries, the editor aside: `FOutputDevice::Log` with an event, `FBox::TransformBy` with a matrix, `FBox::ExpandBy` with a vector, `FRangeVector::IsNearlyZero`, the products of `FRange`, `FRangeVector` and `FPlane` with one of their own kind or a number (`0x10115600`, `0x10115b20`, `0x10114aa0`), and `FCoords` times or by a rotation, a vector or a scale. Where the PC's compiler put that code straight into a caller, it was compared there. `UBitMatrix` is registered but never made, and the video card's name (`0x1017f7b0`) is never read.

## The player and the weapons compared with the PC's

The natives of `APlayerController`, `ACTPlayer`, `APawn`, `ACTPawn`, `AController`, the weapons, attachments, projectiles, pickups, turrets, vision modes and `UHelmet` were read function by function. Firing, reloading, zoom, melee, damage and the shields are mostly scripts, which the port runs as they are. Four functions differed:

- **The view no longer sticks to what the crosshair is on.** The Xbox slows the view on an enemy, a squad marker, a panel, a charge or a prop by `XTurnSlowdown` and `XLookUpSlowdown` (`APlayerController::UpdateRotation`, 0x00100891). The PC (0x103f2eb0) has neither, and both read 0 in the PC's settings, so with the PC's data the port stopped the view dead on every such target. Turning with a steady mouse on GEO_01C, the view stopped at the first bacta dispenser and stayed there; now it turns past. The autopilot never showed it, as it sets the view itself. The ledger had paired the function by name only.
- **Which way a pawn is moving** (`APawn::UpdateMovementAnimation`, PC 0x10488910), and so whether it plays the walk forward, backward or to a side, is judged from the way it means to face (`DesiredRotation`), not from the way it faces at that moment. On GEO_01C that chose another animation in 469 of 3,054 frames of moving pawns. A flying pawn turning in place has its pitch limited by its yaw rate.
- **`AHUD::Destroy`** (PC 0x104ed690) ends in `AActor`'s, not `UObject`'s.
- **The jump sound** (`APawn::execPlayJumpSoundOnCurrentMaterial`, PC 0x10484b60) is an owned sound: a server sends it to the other players, and the jumper's own machine plays it itself. The port played it only on the machine the jump ran on. Nothing changes in single player. A first reading passed this one: the two sound calls differ only in their place in the function table.

Measured in the port at 25 to 45 frames a second, against the game's own data (`Properties/properties.u`, laid over the class defaults, and the lengths of the first person animations):

| Weapon | Seconds between shots, data | Shortest measured | Clip | Reload animation | Measured |
|---|---:|---:|---:|---:|---:|
| `DC17mBlaster` | 0.100 | 0.100 to 0.138, held | 60 | 1.500 | 1.495 |
| `SMG` | 0.100 | 0.100 to 0.143, held | 40 | 2.167 | 2.147 |
| `DC15s` | 0.200 | 0.214 | recharges | - | - |
| `DC17mSniper` | 1.500 | 1.502 | 5 | 2.600 | 2.600 |
| `DC17mAntiArmor` | 0.600 | reloads after each | 1 | 1.400 | 1.363 |
| `Shotgun` | 1.100 | 1.110 | 8 | by the shell | by the shell |
| `Bowcaster` | 0.750 | 0.752 | 12 | 1.767 | 1.763 |
| `ConcussionRifle` | 2.000 | 2.011 | 5 | 4.067 | 4.043 |
| `RocketLauncher` | 4.000 | 4.10 | 5 | 1.700 | comes with one clip |

A shot waits for the first frame after its delay, so a held automatic fires a little slower at a low frame rate. The scripts do that on the PC too. `EliteBeam`'s delay is 0.01 seconds, so it uses one round every frame.

- **Zoom** (field of view, 85 unzoomed): `DC17mBlaster` 50, `DC15s` 65, `Bowcaster` 30, `DC17mSniper` 30 then 10. The view moves at least 7 degrees a frame (`PlayerController.AdjustView`), so zooming takes a set number of frames, not a set time.
- **Shields** hold 100 and come back at 20 a second; measured 20.0. The recharge starts 3 seconds after a hit, but the script cuts that time down to a whole second of the level's clock (`Pawn.TakeDamage`), so the wait is 2 to 3 seconds. Measured 2.1.
- **Grenades** leave the hand 0.52 seconds into a throw of 0.97 seconds, at 2,209 units a second: 2,200 along the view and 200 up, as in `GrenadeProj`.
- **Melee** with the `DC17mBlaster` takes 1.13 seconds, its animation's length.

## The rest of the engine's classes, N to Z, compared with the PC's

330 functions of `engine.dll` were read against the port: the ones outside any class, the archive operators, `UViewport`, and every class from N to Z that no other reading had. Two differed:

- **The length based texture of a ribbon** (`URibbonEmitter::RenderParticles`, `0x104e2740`). The PC divides each segment's length by the whole; the Xbox multiplies by one over it, which rounds differently in the last digit.
- **The least number of vertices of a generated level of detail** (`USkeletalMesh::GenerateLodModel`, `0x10518f70`). It is `ULodMesh`'s own field (`0xc4`), the one a vertex mesh reads; ours took a field of `USkeletalMesh`. Only a mesh saved without its levels of detail, from an old package, is generated.

These stay as they are, on purpose:

- **The old renderer's resource classes**: `UVertexBuffer`, `UVertexStreamBase` and its four streams, `USkinVertexBuffer`, `UTexCoordMaterial`, and the operators of `FPosNormTexData` and `FSkinVertex`. Nothing in the game makes one. The port keeps the classes, so that a package naming them loads, without their data.
- **The vertex pools** (`FVertexPool::Serialize`, `UpdateVertexPools`): see `docs/pc-renderer.md`.
- **Functions no call was found to**, in any of the game's binaries: `USkeletalMeshInstance::ActiveVertStreamSize` (virtual, so this is less certain) and the exported event callers `AStationaryWeapons::Activated` and `Deactivated` and `AWeaponAttachment::ThirdPersonEffects`. `AProjector::PostEditLoad` is the editor's.

## Karma's dynamics compared with the PC's

The library inside `engine.dll` was read against `src/Karma`: the world, bodies, constraints, contacts, partitioning and auto-disable (`Mdt`), the Kea solver and the maths they use. The collision side (`Mcd`) and the bridge (`Mst`) are not part of this.

- **Two solvers.** The PC has Kea twice, a plain x87 build and an SSE one, and `MdtWorldCreate` picks by the cpu (0x1059b530). It asks for the names Intel and AMD give their processors as well as for SSE, so any other make takes the plain build. Practically every PC the game runs on today takes the SSE one, so ours follows that. Its factoriser, triangular solves and matrix product are single precision throughout, so nothing in them is kept wider than here.
- **Pivots.** The SSE factoriser takes 1 / sqrt from the processor's estimate and one Newton step, and stores the pivot times that. The result never comes out above the true root, so what is subtracted from the later pivots is a little small and they stay a little large. Ours took the exact root. On made-up matrices of one free body with 4 to 8 contacts, one of them far off and 0.01 on the diagonal (20,000 each), the exact root lost a pivot in 6.6% and the estimate in 4.4% when the largest entry was about 1e6, and 41% against 31% at about 1e7. It fails less often and does not cure a badly scaled matrix.
- **A lost pivot.** Neither build repairs one. The SSE build does not even test for it: the estimate of a negative number is not a number and goes on into the forces. The `BADCHOL!` message is the plain build's. Afterwards `KCheckSimError` zeroes the partition's bodies and logs `SimError!`, as ours does. Port: ours prints the message in either case, since it is the only sign of where the fault began.
- **Order of sums.** The SSE build adds the terms of a dot product in the order of its lanes, and runs the matrix build's sums on from one shared body to the next. It reads only the upper triangle of the world's inverse inertia.
- **Precision outside the solver.** The rest of the library is x87 code, and the game leaves the unit at 53 bits. A sum of products is rounded once, where it is stored, and a value that stays in a register is not rounded at all. Ours rounded at each step. Every such expression is now written with the PC's stores. The compiler also made single precision copies of `MdtBodySetInertiaTensor` and `MdtBodySetMass` for the engine's own calls; those are single here too.
- **Not a number.** Several compares send one the other way than ours did: a mass or inertia clamp gives the most, a stop with a NaN stiffness or overshoot gives no row, a rigid stop with a NaN velocity counts as moving away, a frame axis with a NaN length becomes X, and a cone limit with a NaN angle is within its cone.
- **`MdtAngular3`.** The row that stops two bodies turning about their common axis had two wrong products in its third component. The engine uses this joint for actors that stay upright. When the axes are nearly opposite the PC takes that row's slip from a register left over from a square of the second body's quaternion. Port: with the world as the second body that register is never set, and it is 0 here.
- **The trim of a contact partition.** Port: the PC's searches for the next contact to cut have no bound and ours stop at the end of the list. Contacts of equal depth are sorted as the PC's `qsort` leaves them (`PCQsort`). The game never lowers the most rows a partition may have, so nothing reaches this.
- **The estimate on other processors.** Port: where there is no SSE the exact result is cut to about as many bits before the Newton step.
- **Solver files.** Port: the solver's input dump is made with permissions 0600, where the PC passes the open mode as the permissions, and `MeOpenResource` returns its last failure when no directory has the file, where the PC returns whatever the register held.
- **A car wheel from an asset.** The PC does not give this joint the axes as the asset names them (`MdtConstraintCreateFromMeFJoint`, `0x105ffb00`). Its first axis is the asset's orthogonal axis crossed with the primary one, and its second is the primary. A wheel fixed to the world keeps the asset's axes at the world's end. Ours passed them on unchanged. None of the game's Karma assets has such a joint, so nothing in it changes.
- **Transforms of offset models** (`MeMatrix4TMCompose`, `0x105fba80`) and **world axes of a constraint** (`MdtConstraintBodySetAxes`, `0x10592e40`). The first is summed in doubles and rounded once, and the second rounds both axes before it takes the third from them. Both moved the last digit in ours.
- **Port: messages.** A fatal error of the library opens a message box on the PC. Ours prints it with the others and ends the game the same way. The PC throws the library's debug messages away; ours would print them, but nothing sends one.
- **Port: pools that grow.** The PC has a second set of pool functions, which make each struct as it is asked for. Nothing in the game uses it, and it is left out.

## What only the PC's copy of Karma has

`tools/pc_read.py` counts about 550 functions between `0x10592380` and `0x10625fff` that the Xbox's copy of Karma does not have. Those outside the collision library were read on 2026-12-21, and most of them are not Karma. Ours does the same as every one the game can reach, but for one: the area a contact hull keeps for the point before a new one (`0x105b24e0`), which was given to the reader of the collision library.

- **Karma's own small functions**: how a geometry, an aggregate, a pair and a pool of ids are destroyed (`0x105adef0`, `0x105af7a0`, `0x105b1000`, `0x10625130`), an element's transform, and which draw function a geometry has.
- **The sweep and prune space.** Its destructor (`0x105b2cf0`, `0x105b2ca0`) is not in ours: only `MstUniverseCreate` makes a space, and nothing in the game calls that. The test whether two slots may pair (`0x105b3360`) is in ours and never asked.
- **The C++ library's `std::string` and `std::length_error`** (`0x1060e630` to `0x1060ee30`), and the handlers that clean up a vector's copy when it throws (`0x106147b3`, `0x106147bf`, `0x1061cc53`, `0x1061cc5f`). Only functions that nothing reaches use them, so ours has none.
- **Jumps to `core.dll`**, 87 of them, for the virtual functions a class of `engine.dll` takes over from Core. The 392 exported tables were searched for them: no class of ours declares a function that the PC's class of the same name leaves to Core. 39 of the classes are not in ours by that name.
- **Clean-up pieces of exceptions**: 148 pieces and handlers and 30 entry stubs, each traced through the compiler's tables to its function. But for six handlers of the vectors and strings above, they belong to constructors, destructors, natives and array templates at the start of `engine.dll`.
- **The C runtime**: start-up, 64-bit arithmetic, arrays of objects, and the conversion of a float to a whole number (`0x10621ef4`). That one cuts, whatever the rounding mode, as a cast does. Past 31 bits it keeps the low bits, where ours gives the least number; a turning texture's angle, which grows with the time, does not go through it.

## Karma's collision library compared with the PC's

The PC's functions were run in an emulator and ours natively, on the same random shapes and places, and the results compared number by number. The hull tests came first (GJK, EPA and the clipping of the two faces, engine `0x105ccf90` to `0x105d3010`), then the rest of the library: models, geometry, spaces, contacts, the pair tests, line segments, safe times and mass properties (`0x105ac610` to `0x105d5f00`), and the minimizer and segment helpers at `0x10623b50` to `0x10625000`.

- **The PC computes in double precision.** Karma's code on the PC uses the x87, which Direct3D is asked to leave at 53 bits (see `docs/pc-renderer.md`). A dot product, a length or a transformed point is rounded to a float only when it is stored. Ours rounded each product and sum. GJK works on differences of points at map coordinates, so the rounding decided when it stopped: of 1,500 pairs of hulls, 63 differed from the PC by more than rounding. With the sums in double, none does but where the search gives up, which differs on purpose (below).
- **The order of sums.** With doubles in place the last bit still depends on the order in which three products are added, and the PC's compiler did not use one order throughout. A sum that is stored near zero, such as a contact at the origin, shows it in the digits that are left. Ours now adds in the PC's order everywhere, so results are the same bit for bit and not only close.
- **No difference in logic.** In every pair test, with triangle lists and hulls against triangles included, ours took the PC's branches; only the rounding and the order differed. The parts of bodies that fall through floors are therefore not explained by this library; the PC loses them too (see [Parts that fall through floors](#parts-that-fall-through-floors)).
- **Unset results.** When a segment starts inside a shape, the PC leaves the normal as the caller's memory had it, and the capsule's test leaves the distance too. An aggregate then compares that distance. Port: ours gives zeros.
- **The second round shape's safe time** (`0x105c2870`, `0x105c2e70`). A cylinder or sphere is swept as a box of 2 / (sqrt(2) + 1) times its radius. The first shape of a pair is scaled by the unrounded factor, the second by the factor as a float.
- **qhull's building code.** Its distances, planes and normals are summed in double as well. Three small differences besides: `qh_detroundoff` (`0x105e90c0`) sets `MINdenom_1` (the list above gives the Xbox's start value), `qh_findgood_all` (`0x105dd200`) keeps the last facet good when no facet passes, and `qh_initialhull` (`0x105dda30`) prints the angle of a narrow hull with its own sign. Port: the functions that only other options reach (areas, joggled, scaled, rotated and projected input, Delaunay and Voronoi) keep single precision steps. Karma always asks for `qhull s`.

This one differs on purpose:

- **A contact made from nothing** (`McdConvexDistance`, engine `0x105ce760`, with `McdGJK`, `0x105ce400`). When two hulls overlap and neither GJK nor EPA settles, the PC tries again with one hull pushed along the line between their centres, up to four times. The last push is the sum of both radii, and the tolerance grows with it. That lets GJK stop on its first step, before it holds a single point. The PC takes this for a touch: the normal is the direction every search starts from (0.5, 0.6, 0.6245), and the point lies near the world's origin, thousands of units from the pair. It happened in 90 of the 1,500 pairs, on the PC and in the port alike, and every one of the 90 overlaps. With such a contact the solver loses a pivot, and the engine stops the body or destroys it (`SimError`).
  - **What the port does:** it counts that search as one that did not settle, which leads to the PC's own answer for a pair it gives up on: one contact near the second hull's centre, with the normal along the line between the centres and a separation of 0. The port already stops at crashes and overruns of the original, and a result read from an empty search is of that kind.
  - **What it does not do:** the contact only stops the two from closing in along that line. In all 90 pairs the line ran nearly at right angles to the shortest way out, so it does not push a deeply sunk body out of a floor. It is the PC's own give-up contact, so it stays as it is.
  - **What it costs:** the give-up contact can lie many metres from a small part on a wide floor, and now and then that breaks the solver too. See [The droid that breaks Karma's solver on yyy_04f](#the-droid-that-breaks-karmas-solver-on-yyy_04f).
  - **When it acts:** only when the result would count as touching once the push is taken back out. A pair that is really apart may also stop on the first step; that answer is right, and it stays untouched.

## Parts that fall through floors

Now and then a part of a destroyed droid falls through a floor and out of the world. The PC does this too. Parts that were lost in the port were put into the PC's own code in their recorded state, and that code lost them as well. Nothing in the physics was changed.

**How it was tested**, on 2026-12-21, on main at f30b7fd:

- **Recorded:** a scratch build noted every lost part's body state before each step, the triangles handed to Karma, the contacts found and the state after the step. It kept the first 12 steps of each part and up to 40 steps before and 8 after each of up to four times it crossed a surface.
- **Replayed:** the state went into the PC's `engine.dll` in an emulator: its level set-up (`KInitLevelKarma`, `0x1058f8d0`), collision step (`0x1057d6d0`, with the contact callback at `0x1057fd90`) and world step (`0x10587d30`), in the double precision the game leaves the x87 at. The gathering of triangles (`0x1058ebd0`) was replaced by the recorded list.
- **Step by step:** each step started from the port's recorded state. Only the contact pair was carried over, since friction uses the normal force of the step before. A step agrees when no number of the part's transform differs by more than a millionth (of a metre, for the position).
- **Free run:** only the first state was given, and the PC's code went on by itself. It was handed the port's triangles for each step while the two were within a unit of each other, and all recorded triangles after that.

**Lost by the PC's code from the same state**, with the floor's triangle in the list when the part first touched the floor. The game ran at 30 fps. Five runs start at the part's birth, two (marked \*) at the first later step from which it could be followed:

| Map | Part | Karma step | Steps | Under the floor at the end | Distance from ours |
|---|---|---|---|---|---|
| RAS_04D | `SBDKnee_L` | 1/30 s | 27 | 403 units | 0.1 units |
| RAS_04D | `droideka_hip_B` \* | 1/30 s | 52 | 94 | 0.02 |
| geo_05c | `BattleDroidHead` | 1/30 s | 47 | 529 | 0.02 |
| geo_05c | `SBDChest` \* | 1/30 s | 58 | 955 | 0.01 |
| geo_05c | `SBDHead` | 1/30 s | 68 | 1,266 | 0.002 |
| RAS_04D | `SBDKnee_L` | 1/60 s | 29 | 612 | 0.002 |
| RAS_04D | `SBDKnee_L` | 1/60 s | 29 | 553 | 0.002 |

**Step by step:** 1,093 steps of the 13 lost parts were replayed, 35 of them with contacts. 1,085 agree, 7 differ by at most 0.00003 m, and one differs by 0.16 m. In that one the hull rests on three of its corners, and the PC's code picked another corner than ours. The replay builds the hull again from its corners, and not in the order the game had them: with the corners shuffled, the PC's code picks exactly our three contacts in 22 of 80 orders.

**The last digit:** in 38 steps without contacts that were compared bit for bit, the velocities were the same in all and the rotation in 12. The rotation is stepped by the engine's own `KIntegrateTransforms` (`0x1057cd30`). The PC keeps the inverse of the quaternion's length in double precision there, and ours rounded it. That has no part in the lost parts, and has since been corrected (see [The engine's Karma code to the last digit](#the-engines-karma-code-to-the-last-digit)).

**What happens:** a part thrown at the floor moves its own thickness in one step. The contacts of the next step push it up too little, or push it up first and down later, once it has sunk past its middle. A fast part can also pass the floor without a contact at all. 500 random boxes (sides of 0.2 to 0.9 m, thrown at a flat floor at 6 to 24 m/s) in the PC's code:

| Step | Lost of 500 | At 6 to 12 m/s | At 12 to 18 m/s | At 18 to 24 m/s |
|---|---|---|---|---|
| 1/30 s | 139 | 12 of 167 | 49 of 168 | 78 of 165 |
| 1/60 s | 37 | 0 | 9 | 28 |
| 1/90 s | 15 | 1 | 2 | 12 |
| 1/144 s | 0 | 0 | 0 | 0 |

Of the 139 lost at 1/30 s, 89 were pushed up too little, 38 were pushed up at first and down later, and 12 never touched the floor. Of the 37 at 1/60 s these are 20, 17 and 0.

A thin box the size of a droid's knee (0.45 by 0.35 by 0.3 m), thrown down at 1,150 units a second in a frame of 1/30 s, is lost 197 times of 300 when the frame is one step, and 102 times when it is two. The first is what the game's own setting does on the PC, the second is the port's.

**In the game**, one run each at 30 fps, driven by the autopilot. One run is far too few to compare the two settings by ([more runs below](#in-the-game-by-step-and-double-tick)):

| Map | `ME_DO_DOUBLETICK_TIMESTEP` | Parts made | Parts lost |
|---|---|---|---|
| RAS_04D | 0.067 (the game's) | 175 | 6 |
| geo_05c | 0.067 | 144 | 4 |
| RAS_04D | 0.025 (the port's) | 188 | 3 |
| RAS_04C | 0.025 | 122 | 0 |
| geo_05c | 0.025 | 182 | 0 |

**What this does not cover:**

- Six of the 13 lost parts settle nothing by themselves. For four the record holds no floor crossing. A fifth touches another object in the step after it crosses the floor, so its free run ends there. The sixth is the hull above.
- Steps in which a part shares its solve with another body, or touches something other than the level's triangles, were not replayed. Nor were 14 steps that follow such steps, since the friction's history was missing.
- The PC's own gathering of triangles was read against ours, but not run on these states. For the seven parts above the floor's triangle was in the list, so a missing one is not the cause.

### In the game, by step and double-tick

Karma takes one step a frame, or two half steps when the frame lasts at least `ME_DO_DOUBLETICK_TIMESTEP`. The game's `system.ini` sets 0.067 and the port's `Aiwha.ini` 0.025. Both maps were played with each value at a fixed frame of 1/30, 1/60 and 1/144 s (`AIWHA_FIXED_STEP`). At 1/60 and 1/144 s neither value halves the step, so there the two columns are the same configuration twice.

**How it was run**, on 2026-12-21:

- **Builds:** main at f30b7fd (#154) with a local trace aid for the count rounds; the same with the rest measurement added for three more runs in each 1/30 s cell, pooled with the rest; and main at eed5a76 (#160) with the aid for one more row.
- **Runs:** each is the autopilot playing the map for up to 360 s of game time (234 to 360; a run ends early when the map does). A lost part is a "fell out of the world" line from `KFellOutOfWorld`; the kill height is -10000 on both maps. At a fixed step a run's random numbers come only from the second it starts in, so two runs of one cell started in the same second are one run. Runs within each cell started at least 30 s apart, except two of the eed5a76 row on RAS_04D, which started in the same second and lost the same parts. They are counted once, and that row was given one more run. That makes 90 distinct runs from 91 games, with no `SimError`s and no `BADCHOL`s in any of them.
- **The aid** is a patch to `UnKarma.cpp` that is not in the repository. For each Karma actor (physics 13) it keeps the position every 0.04 s, up to 200 samples (8 s). When one falls out of the world it logs the last sample with the world within 150 units beneath it, what that world was (the level's BSP or a static mesh), the height of the floor, the speed there, and whether the floor is still beneath the next sample. Ragdolls are not tracked.

**Lost parts per run**, with each run in brackets:

| Map | Step | 0.025 (the port's) | 0.067 (the game's) |
|---|---|---|---|
| RAS_04D | 1/30 s | 1.8 (2, 2, 4, 2, 2, 2, 0, 0, 2) | 10.3 (9, 15, 9, 15, 10, 11, 7, 5, 12) |
| RAS_04D | 1/60 s | 1.0 (0, 0, 2, 1, 0, 3) | 1.7 (2, 1, 4, 0, 0, 3) |
| RAS_04D | 1/144 s | 0.3 (1, 0, 0, 0, 1, 0) | 0.2 (0, 0, 0, 0, 1, 0) |
| geo_05c | 1/30 s | 1.1 (1, 1, 0, 1, 0, 2, 2, 1, 2) | 4.7 (2, 9, 3, 4, 12, 5, 3, 3, 1) |
| geo_05c | 1/60 s | 0.5 (0, 0, 0, 2, 1, 0) | 0.5 (0, 0, 0, 0, 0, 3) |
| geo_05c | 1/144 s | 0 (0, 0, 0, 0, 0, 0) | 0 (0, 0, 0, 0, 0, 0) |

With eed5a76, at 1/30 s and 0.025: RAS_04D 2.0 (1, 2, 3), geo_05c 1.3 (0, 3, 1).

**What it shows:** the losses follow the length of the step. At 1/60 and 1/144 s the two columns differ only by chance, which shows how large the chance is. At 1/30 s the port's 0.025 takes two steps of 1/60 s and lands near the 1/60 s row; the game's 0.067 takes one step of 1/30 s and loses about 5.7 times as many parts on RAS_04D and 4.3 times as many on geo_05c. #160 did not move the counts by more than chance.

**Where the lost parts went**, for the 119 lost in the runs made after the aid's classification was corrected (runs 4 onwards of each cell):

| What happened | Parts |
|---|---|
| Went through a floor it was landing on | 90 |
| Went through a floor it was lying on (under 50 units a second at the last sample above it) | 21 |
| Went off an edge (the floor no longer beneath the next sample) | 2 |
| Had no world within 150 units beneath it in its whole kept history (a chasm, or thrown high) | 6 |

- **Speed:** the parts landing on a floor were moving at about 1,100 units a second at the last sample above it (median; 56 to 3,400). Some of those lying on a floor may have been parts just broken off at rest.
- **The floor:** of the 113 with a floor, it was the level's BSP 105 times and a static mesh 8 times. Most went through one floor on each map: 57 of RAS_04D's 77 at a height of -335, 33 of geo_05c's 42 at 992.
- **The classes:** on RAS_04D, the ceiling turrets' retract parts 31, super battle droid parts 30 and battle droid parts 16; on geo_05c, super battle droid parts 35, battle droid parts 4 and `K_GEO5_WallPanelA` 3.

**Rest and creep**, at 1/30 s, three runs a cell, with the aid also logging when a part comes to rest (its positions within 1 unit on every axis over 1 s), when it moves again after resting, and every 10 s how far each tracked part moved over the last second:

| Measure | RAS_04D, 0.025 | RAS_04D, 0.067 | geo_05c, 0.025 | geo_05c, 0.067 |
|---|---|---|---|---|
| Time to rest, median | 3.1 s | 3.4 s | 2.5 s | 2.3 s |
| Time to rest, 90th percentile | 16 s | 21 s | 58 s | 69 s |
| Moved again after resting, per part at rest | 17% | 20% | 27% | 29% |
| Still (under 0.1 unit) at the 10 s samples | 91% | 92% | 99% | 99% |

Creeping parts (0.1 to 5 units) were 0 to 1% of the samples in every cell, and moved 1.4 to 1.8 units on average. No difference in settling or jitter shows between the two values; the only one is the parts lost through floors, four to six times as many at 30 fps with the game's value. So the port's 0.025 stays.

## The engine's Karma code to the last digit

The code of `engine.dll` that runs around Karma's library in a physics step was compared with ours bit for bit, on 2026-12-21, on main at e133467. Before, it differed in the last digit in most places where the PC's code is x87 or adds three or more terms in an order of its own. Now it is the same, and so is the whole step.

**Function by function:** the PC's function in an emulator, with its x87 at 53 bits, and ours compiled for the same emulator, each given the same 1,000 random inputs (500 or 600 for the four slowest). "Same" means every bit of every output:

| Function | Address in engine.dll | Same before | Same now |
|---|---|---|---|
| `KIntegrateTransforms` | `0x1057cd30` | 273 of 1,000 | all |
| `KPredictComTransform` | `0x1057d2c0` | 468 of 1,000 | all |
| `KTriListQuery`: static mesh triangles, BSP, terrain | `0x1058d150` | 0 of 1,000 | all |
| `KPerContactCB` | `0x1057fd90` | 919 of 1,000 | all |
| `FindModelSafetime` | `0x105873e0` | 0 of 500 | all |
| `KInitActorDynamics`: mass, inertia, centre, start velocities | `0x1058f0f0` | 10 of 500 | all |
| `KInitConstraintKarma` | `0x105902c0` | 465 of 1,000 | all |
| `AKConstraint::PostEditMove` | `0x105798d0` | 5 of 1,000 | all |
| `AKHinge::preKarmaStep` | `0x10574c50` | 787 of 1,000 | all |
| `AActor::postKarmaStep` | `0x10580af0` | 788 of 1,000 | all |
| `AActor::physKarmaRagDoll`: the last velocity | `0x1058c9b0` | 723 of 1,000 | all |
| `KFindNearestActorBody` | `0x1057f8f0` | 985 of 1,000 | all |
| `FSphere(Points, Count)` | core `0x101475d0` | 665 of 1,000 | all |
| `FInterpCurve::Eval` | core `0x10146de0` | 733 of 1,000 | all |

These were the same already: `AActor::physKarma`, `preKarmaStep` and `preKarmaStep_skeletal` (gravity, buoyancy, damping), `KBodyIsAwake`, `KU2METransform`, `KME2UTransform` and `UKarmaParams::PostEditChange`. `postKarmaStep_skeletal` came out the same in all 600, but was brought into the PC's order as well.

**Step by step:** the replay of [Parts that fall through floors](#parts-that-fall-through-floors), on lost parts recorded with the old and the new code. The PC's code was given this processor's own estimates of roots, as the game gets them:

| Steps recorded with | Without contacts | Same to the last bit | With contacts | Same to the last bit |
|---|---|---|---|---|
| the old code | 1,058 | 306 | 35 | 11 |
| the new code | 1,494 | 1,494 | 31 | 30 |

Of the steps without contacts at a part's birth, the rotation was the same in 12 of 38 with the old code. It is now in all 174. The one step left has three contacts, which the replay found in another order than the game: it builds the hull again from its corners, and not in the order the game had them. With the corners shuffled, the PC's code gave our order in 29 of 80 tries, and all 29 were the same to the last bit.

**What the differences were:**

- **Order of the terms.** Most of the engine's code is SSE and rounds every operation to a float, as ours does. But the PC's compiler chose an order for each sum of three terms, down to different ones for X, Y and Z of the same corner.
- **Double precision.** Where the code is x87, a length or its inverse stays a double until it is stored.
- **Estimated roots.** Static mesh normals, the last velocity of a ragdoll and the direction of a shot use the processor's estimate of 1 / sqrt with one Newton step. Ours now does the same there (`appInvSqrtEst`).

**Three were more than a last digit:**

- **The last edge of a BSP polygon.** `KAddBSPTriangles` splits a polygon into a fan and marks which edges may collide. The edge back to the first corner was meant to be marked on the last triangle, but the PC tests for one triangle past it (`0x1057f7f5`), so that edge never collides as an edge. Ours marked it. Now it does as the PC does. The polygon's face is not affected. It does not cost more parts: 2,000 random boxes thrown at a tiled floor in the PC's code were lost 531 times with that edge and 509 times without it at 1/30 s, and 117 and 103 times of 1,500 at 1/60 s.
- **The safe time code never ran.** It looks for bodies made of several shapes by the geometry's type, which is one byte with a reference count above it. Ours compared the whole word, so it never found one. No actor in the game's data sets `SafeTimeMode`, so nobody could have seen it.
- **The contact normal's length.** Contacts with a normal shorter than 0.98 are refused. The PC tests the length before it is rounded, which can only matter right at the limit.

**In the game**, driven by the autopilot at a fixed 30 fps:

| Map | Code | Runs | Game time, from start to exit | SimErrors | Parts lost, by run |
|---|---|---|---|---|---|
| RAS_04D | old | 6 | 326 to 420 s | 0 | 0, 0, 1, 0, 1, 1 |
| RAS_04D | new | 4 | 340 to 425 s | 0 | 3, 1, 1, 1 |
| GEO_01C | old | 3 | 131 to 138 s | 0 | 0 |
| GEO_01C | new | 3 | 125 to 139 s | 0 | 0 |

One RAS_04D run of each was still there at 420 s and was sent on by the autopilot. In all others the squad left the map by itself. The runs are too few to compare the parts lost: a fight that throws one part at the floor often throws several. The logs of 6 more runs, 2 of each kind but RAS_04D's old one, were overwritten by later runs, so only their ends are known: they all left the map. The script warnings and the autopilot's fallbacks were as many with either code. The runs were not watched on a screen.

**What this does not cover:**

- The force of `AKConstraint::physKarma` and the direction of a ragdoll's shot were read against the PC's instructions, not run. So were the scaling of shapes and ragdoll limits, which are single products.
- The hulls Karma makes of blocking volumes (`AddConvexPrim`) were read in #140 and not compared again.
- The estimate of a root belongs to the processor. The same step can end in another last digit on another machine, on the PC as well.

## The droid that breaks Karma's solver on yyy_04f

Now and then a `SimError` is logged on `yyy_04f`, in the fight at the first door. It is the PC's own fault. With the PC's contacts the same droid breaks the solver much sooner. Nothing in the physics was changed.

**The case**, on 2026-12-21, on main at eed5a76: a run at a fixed 1/30 s, with the clock held at the second it started in, gives the error every time at 23.7 s. A destroyed battle droid of 12 parts falls apart on a wide floor. In its 130th Karma step, 2.1 s after it was destroyed, a pivot of the solver is lost. The droid's Karma settings ask for it to be destroyed on such an error (`bDestroyOnSimError`), so its wreck disappears.

**The same state in the PC's code:** a scratch build wrote down the droid's bodies, joints and contacts before each of the 130 steps. Each went through the PC's own step (`0x10587d30`) in an emulator, with this processor's own estimates of roots:

- **The rows are the same** to the last bit in all 130 steps, and so are the forces and the bodies after the step, but for the sign of some zeros. In the last step the PC's code logs `SimError` too.
- **The joints are sound.** Their frames and limits are sane from the first step, and after each of the 129 steps before the last the PC's code leaves them exactly as ours do.

**Where the 263 rad/s come from:** from one step, the last but one. The part, at the end of a limb, turned at 1 rad/s before it. Six of that step's contacts lie 12 to 27 m away from the parts they push. Through levers of that length a small correction becomes a large one: the solver's largest result is 1,500 on a joint of this part, which weighs 0.055 of Karma's mass units, and 61 without those contacts. The droid was jerked in the same way 1.0 s and 0.7 s before, to 32 and 61 rad/s, and recovered. With the far contacts taken out, the PC's code solves all 89 steps that have any, and all three jerks are gone:

| Step | Fastest part after it | Without the far contacts |
|---|---|---|
| 70th | 32 rad/s | 5 |
| 90th | 61 | 8 |
| 129th | 263 | 11 |
| 130th | the error | 21 |

**Where the far contacts come from:** the floor here is a wide slab with a hull of its own, about 45 by 40 m and 3 m thick, and a blocking volume of about 39 by 73 m overlaps it. The boxes of the droid's parts sink a little into both.

- **The right answer is refused.** The hull test finds the way out, straight up. `McdEPAValidate` (`0x105d17e0`) then refuses any way out that lies nearly at right angles to the line between the two shapes' origins (less than 0.1 of it along the line, `0x105d1949`). On a wide slab that line is nearly level, so the right answer is thrown away. This came first in 467 of the 470 pairs with a far contact.
- **What the PC takes instead:** after four more tries it gives up or takes the [contact made from nothing](#karmas-collision-library-compared-with-the-pcs). All 470 pairs were put through the PC's own hull test:

| Droid | Far contacts | The PC's | Ours |
|---|---|---|---|
| the one that breaks | 329 | made from nothing, about 400 m away | the PC's give-up contact, 12 to 27 m away |
| another, a little later | 141 | the give-up contact | the same, to the last bit |

The other 4,708 pairs of hulls, boxes and capsules in that run were compared as well. They give the same contacts, but for 15 to 17 pairs where the PC's code kept other corners of the same face. With the hull's corners in another order it gives ours there too.

**What the PC does with its own contacts:** the 89 steps were run once more with the contacts the PC's hull test gives. 78 of them fail with `SimError`, the first one 0.4 s after the droid was destroyed. So #135, which keeps the contact made from nothing out, makes this error rare and does not cure it. On the PC such a wreck should disappear sooner than in the port; nobody has watched for it there.

**Left as it is:** the give-up contact is the PC's own. Leaving it out as well would cure this case, since the floor's triangles hold the parts up without it, but it would be a second departure from the PC.

**What this does not cover:**

- Each step started from the port's recorded state. The droid was not followed through the PC's code with the PC's contacts from step to step.
- A replaced contact got the PC's position, normal and depth, and kept the port's friction and softness.
- Only this one error was followed. The other runs with a `SimError` were not replayed.

## What the end of engine.dll holds that the game never runs

The ledger marks 205 functions between `0x10592380` and `0x10625fff` as reached by nothing. On 2026-12-21 every branch, table and export of `engine.dll` was followed from what the game does run, and every import of the other binaries was read. That bears out 202 of them, and 6 more that the ledger had as `inline`. Each has its reason in `reviewed.csv`. Three are reached:

- **`MdtConstraintSetAxis`** (`0x10592e10`), through two of the functions listed below.
- **Opening a RoQ movie** (`0x1061fa90`, `0x1061fc30`), through `FRoQMovie`'s constructor, which only `d3ddrv.dll` calls. Ours reads the file the same way. The game ships no `.roq` file, and none of its files names one. Port: our render device makes no `FRoQMovie`, so a `.roq` file that someone added would not play.

**NVIDIA's texture compression library** is most of the rest: `0x1060afd0` to `0x1061fa00`, with its windows for mip maps, its registry key and a Fourier transform. The ledger's notes took a part of it for the RoQ movie code. Only `UTexture::Compress` (`0x10551940`) and `UModel::CompressLightmaps` (`0x10468ae0`) use it, and only `editor.dll` imports those two.

**Functions Ghidra does not list.** It makes no function of code that is only pointed at or jumped to. `tools/pc_ledger.py` now finds such code and gives it a row (see `docs/pc-ledger.md`). The game reaches these in `engine.dll`. All were read, and ours does the same:

| PC address | What it is | Reached from |
|---|---|---|
| `0x103aba10` | `IMuseEndEpisode` | the end of a sound (`0x103ac040`) |
| `0x104a5c80` | `FCoronaRender`'s constructor | start-up |
| `0x10428970` | `FConfigCacheIni::Serialize`, behind an entry of 8 bytes that had the row | its vtable |
| `0x10574a40` | the engine's callback for a contact group that goes away | `KInitLevelKarma` |
| `0x10592550` | a constraint's usual SetAxis | the constructors of the joints |
| `0x105984e0` | `MdtAngular3`'s SetBodies | `MdtAngular3Create` |
| `0x105d6040` | `qh_settempfree_all`, which stays a part of `qh_freebuild`'s row | `qh_freebuild` |
| `0x10608e20` | the reader of an asset's `NO_COLLISION` | `ReadAsset` |
| `0x10622850` | `MdtSpring6`'s SetBodies | `MdtSpring6Create` |
| `0x10622970` | `MdtPrismatic`'s SetAxis | `MdtPrismaticCreate` |

The rest of what it finds:

- **`engine.dll`:** three start-up functions that each set a vector of Karma's library (`0x105c90c0`, `0x105c9100`, `0x105c9140`), and seven functions nothing the game runs leads to.
- **The exe:** three of the launcher's windows callbacks: the splash screen's, and two buttons of the safe mode wizard. The port has neither window. The other eleven are D3DX's.
- **`d3ddrv.dll` and `windrv.dll`:** the same nine D3DX functions in each, which it picks when the processor has SSE. `windrv.dll` has one more, which loads a COM type library. The port replaces both drivers.
- **`core`, `ctgame`, `ctmarkers`, `gameplay`, `ipdrv`, `xgame`, `xinterface`, `alaudio` and `gamespymgr`** have none.

The exe's own pointers are read better too. Four of its functions that counted as reached by nothing are reached: `CreateConfigCacheIni` and the constructor it calls, which ours has, and two of the safe mode wizard's.

## Music on Geo_01a

Geo_01a has no music on the PC either, whether it is reached from PRO and the briefing or loaded on its own:

- The level's only music is its battle music (`LevelInfo.BattleMusic`, `GEO_BattleCues.GEO_battle_megamulti`). The map has no `ACTION_SetImuseState`, no `ACTION_PlayMusic` and no music volumes, so it never sets a room state.
- Its one `ACTION_EnableBattleEngine` (in `IMuseTrigger0`) carries no `onOff`, so it is false. The map's name table has no `onOff` at all, while GEO_01B's and GEO_01C's have. The action runs at the map's start and switches the battle engine off. Nothing switches it back on, so `UpdateBattle` returns at once and no battle ever starts.
- The music state is the level's own (`LevelInfo.MusicState`, made in `PreBeginPlay`), and `IMuseStartLevel` stops whatever the level before was playing. So nothing from PRO's states or the briefing carries into Geo_01a. In the PC ledger all of `engine.dll`'s iMUSE functions read the same as the Xbox's.
- With `AIWHA_IMUSE_TRACE=1` the port shows exactly that. On Geo_01a the battle engine goes off at 0.0 s and nothing is switched to. GEO_01B switches to `musGEO_suspensestate06_lp` within half a second of its start.

## Geonosis after GEO_01C, and the menus

Found with `tools/smoke_maps.py --drive --campaign` from `geo_03a` on (god mode on, as in every autopilot run).

- **The menus, round trip.** From the main menu with the smoke profile, LOAD GAME lists the run's `AutoSave` and `QuickSave`. A save is loaded by clicking its row and then SELECT (or by double-clicking it): `CTLoadGameMenu.SaveListOnSelect` only notes the row on the PC, and `SelectCurrentSave` loads only once a row is noted, so SELECT alone does nothing. Both saves load from the menu into `RAS_02C`. The quick save comes back at the position, view, health, progress and inventory the run had when it saved. NEW GAME opens `PRO` and plays its opening. Seen at 1024x768, with no renderer faults in the frames.
- **How each Geonosis map ended** in the runs of 2026-12-20 (god mode on; a skip is the autopilot's `Darman` after 600 seconds, a fallback is where it could not do what the map wanted):

  | Map | Ended by | Fallbacks |
  |---|---|---|
  | `GEO_01C` | own travel | 1 teleport (the sniper ledge) |
  | `geo_03a` | skip, still making progress | 2 teleport, 3 kill, 1 event (`Wave01Dead`) |
  | `GEO_03C` | own travel | 4 teleport, 2 kill |
  | `GEO_03D` | skip | 13 teleport, 3 event, 1 kill |
  | `GEO_04A` | skip | 1 teleport |
  | `GEO_04B` | own travel | 2 teleport, 3 kill |
  | `geo_04c` | skip | 15 teleport, 7 event, 1 kill |
  | `GEO_04D` | skip | 7 teleport, 2 kill |
  | `geo_05a` | skip | 13 teleport |
  | `GEO_05B` | skip | 4 teleport, 1 kill |
  | `GEO_05C` | skip | 4 teleport |

  No map crashed, logged a critical error or hung, and the player was not downed. Every quick save loaded back at the state it was saved in. `geo_04c` waits for factories behind a breach door that counters open (`ActivateDoorBreach02`); the teleports there did not move the player. On `GEO_05C` the autopilot had nothing left that it saw a script wait for from about 125 seconds on; what the end of that map waits for has not been looked into.
- **A campaign in one run played without ammo and god mode after its first long map.** The autopilot's times go by the map's clock, which starts again with each map, but the times of its next look at god mode and at the guns were kept. Left from a map played for 768 seconds, they came due only 768 seconds into the next. On `geo_05c` (after 1044 seconds on `geo_05b`) the guns were empty, the player died, and "load last save" brought the same moment back ten times. A map played by itself never showed it. Both are now cleared with the rest when a map starts.
- **The `geo_03a` intro** holds the player in the `Briefing` state (`PlayerController.PlayerMove` only turns the view) for about 40 seconds, from an `ACTION_Briefing` until one with `bEndBriefing`. The autopilot now waits that out. It also leaves for last a goal whose waiting script goes on to another `ACTION_Briefing` without `bEndBriefing`: taken early, such a goal held the player in place for the rest of the map.
- **Ammo.** The autopilot never picks up ammo, so on `geo_03a` its DC17m ran dry at about 180 seconds. The DC-15s sidearm alone killed nothing, and every later goal stalled until the map was skipped. It now fills a gun running low with the game's own ammo cheat (`CheatManager.Fierfek`, which calls `AllAmmo`), logs `AT: drive ammo`, and takes the gun up again. The negative counts the state lines show for the sidearm (`DC15s:-35`) are not a fault: recharging ammo counts in `Charge`, and `Ammunition.DeductAmmo` still takes one from the unused `AmmoAmount` for each shot.
- **Two deaths on `GEO_03C` under god mode** ("Bleed out: 0.00" from `ACTSquadNative::CheckForSquadDeath`) came in runs where the autopilot cost about a second a frame. They have not come again since it costs under a millisecond, and the autopilot now logs what downs the player (`AT: drive player down`). A downed player ends in the death menu, which pauses the game, and the autopilot's skip counts game time, so such a run waits until it is stopped.
- **Script warnings new on these maps:**
  - `Console.Menuing.KeyEvent` ("Accessed None: CurMenu", "Attempt to assign variable through None"), twice when a key closes a hint menu, is the game's own. The function calls `CurMenu.HandleInputKeyRaw`, which may close the menu, and then sets `CurMenu.LastInputSource` without a test.
  - `LaserWeapon.StopFire` ("Accessed None: AmmoType") once on `GEO_03C`, for a beam Geonosian: the function reads `AmmoType.TracerEmitter` without a test. That it comes from the order in which a dying pawn's inventory is destroyed has not been checked.
  - "Factory FXFactory… has no prototype" on `GEO_03D`, like `PRO`'s: `FXFactory` has no default `Prototype`, so it comes from the map's data. The map's package has not been read to confirm it.
  - "PlayAnim: Sequence 'ActionBreathe' not found" for the meshes `GeoTurret` and `GunshipBall`, and 'CrouchForward' for `BattleDroid`: the scripts ask for sequences those meshes do not have.

## Kashyyyk, and the ending

Found with `tools/smoke_maps.py --drive` on every Kashyyyk map (god mode on, except under "Without god mode").

- **How each map ended**: the newest run of each that got to its end, 2026-12-20 and 21, while the autopilot grew; a later version need not take the same way. A star marks real time, the rest ran at a fixed step of 1/30 s. The fallbacks are what a player would not need: `ammo` fills a gun running low, `kill` clears enemies a script waits for after two minutes without headway, `teleport` puts the player beside a goal, `event` causes the awaited event, `guard` keeps a friend alive.

  | Map | Ended by | Game time | Fallbacks | Squad orders | Revives |
  |---|---|---|---|---|---|
  | `yyy_01briefing` | own travel to `YYY_01B` | 49 s * | none | - | 0 |
  | `yyy_01b` | own travel to `YYY_01C` | 175 s | 1 ammo | 1 Snipe, 1 HackDoor, 1 Demolition | 1 |
  | `yyy_01c` | own travel to `YYY_01D` | 134 s | 1 ammo | 2 Demolition | 0 |
  | `yyy_01d` | own travel to `YYY_01E` | 210 s | 2 ammo | 1 HackDoor, 2 HackTerminal, 1 Demolition | 0 |
  | `yyy_01e` | own travel to `YYY_35A` | 293 s | 3 ammo | 2 DoorBreach, 1 HackTerminal, 2 Demolition | 1 |
  | `yyy_35a` | own travel to `YYY_35B` | 218 s | 3 ammo | 1 DisarmTrap, 1 Demolition | 3 |
  | `yyy_35b` | own travel to `YYY_35C` | 387 s | 2 ammo | 1 SetProximityMine, 9 Demolition | 2 |
  | `yyy_35c` | own travel to `YYY_04A` | 412 s | 3 ammo | 3 Demolition, 1 HackDoor, 1 HackTerminal | 3 |
  | `yyy_04a` | own travel to `YYY_04B` | 49 s * | none | - | 0 |
  | `yyy_04b` | own travel to `YYY_04C` | 172 s | 1 ammo | 1 HackDoor | 0 |
  | `yyy_04c` | own travel to `YYY_04E` | 304 s | 6 ammo | 1 Demolition | 4 |
  | `yyy_04e` | own travel to `YYY_04F` | 110 s | 1 ammo | 1 DoorBreach | 0 |
  | `yyy_04f` | own travel to `YYY_05A` | 455 s | 7 ammo | 3 Demolition | 4 |
  | `yyy_05a` | own travel to `YYY_05B` | 118 s | 1 ammo | 1 Snipe, 1 Demolition | 0 |
  | `yyy_05b` | own travel to `YYY_05C` | 387 s | 3 ammo | 2 HackTerminal | 4 |
  | `yyy_05c` | own travel to `YYY_05D` | 208 s | 2 ammo | 1 DoorBreach, 1 HackDoor | 0 |
  | `yyy_05d` | own travel to `YYY_05E` | 476 s | 4 ammo | 4 Demolition, 1 DoorBreach, 2 HackTerminal | 1 |
  | `yyy_05e` | own travel to `YYY_05F` | 289 s | 2 ammo | 2 HackTerminal, 2 Demolition | 2 |
  | `yyy_05f` | own travel to `YYY_06A` | 342 s | 4 ammo | 1 HackTerminal | 3 |
  | `yyy_06a` | own travel to `YYY_06B` | 918 s | 14 ammo | 2 DoorBreach, 3 Demolition | 3 |
  | `yyy_06b` | own travel to `YYY_06C` | 617 s | 7 ammo | 2 DoorBreach, 1 HackDoor, 2 HackTerminal | 5 |
  | `yyy_06c` | own travel to `YYY07Briefing` | 667 s | 7 ammo | 2 Demolition, 2 DoorBreach | 4 |
  | `yyy07briefing` | own travel to `YYY_06D` | 34 s * | none | - | 0 |
  | `yyy_06d` | own travel to `EPILOGUE` | 1327 s | 15 ammo | 5 DoorBreach, 3 HackDoor | 10 |
  | `epilogue` | own travel to `Entry` | 88 s * | none | - | 0 |

  Only the refills are left. A run is not the same twice: in other runs of the same day `guard` came on `yyy_01e` and `yyy_05f` (the autopilot protects Tarfful worse than a player would). The PRO map and the briefings (`pro`, `geo_01briefing`, `ras_01briefing`, `yyy_01briefing`, `yyy07briefing`) each leave for their next map by themselves, with no fallback, after 32 to 83 seconds of real time.

- **What the fallbacks stood for.** Each `kill`, `teleport` and `guard` of the first runs was looked at: the log now says what the enemy was doing (`PortAiDescribe`: its controller's state and script, its goals, its move target, whether a path leads to anyone) and what stood in the player's way. Each one that could be explained was the autopilot's doing; no enemy was found that the game's code had left unable to fight:
  - **It shot about five degrees off.** A gun's kick turns the view, and `APlayerController::UpdateRotation` springs it back to `Weapon->InitRotation`, which only the mouse moves along. The autopilot set the player's rotation and nothing else, so in long fire the view was pulled back to where it had last been, and things 1500 to 4000 units off were never hit. The engine's code is right. It now moves `InitRotation` along. Barrels at 3900 units break within seconds, and many `kill` fallbacks went with it.
  - **`yyy_01b`**: the three enemies left over stand outside the ramp (`Mover6`) that shuts behind the squad when the trap springs. The path nodes know nothing of it, so the paths say they can be reached. A player leaves through the hole in the wall, as the autopilot now does.
  - **`yyy_01d`**: the way on opens with the console by the first cell, which stays off until the player has looked at the Wookiee in it (`LineOfSightTrigger1`, `GotALiveOne`). The autopilot took the trigger of a door for near, from the room behind the wall. The way out is a window with a sill 96 units high, marked by the end-of-level icon; it is jumped through.
  - **`yyy_01e`**: the way leads up into the tower, where Grievous is seen from the window (`LineOfSightTrigger2`), and out through that window once the squad has blown it open. From the path node at the window its frame hides what has to be seen, so the autopilot found no place to look from and was put into the yard behind. It now also tries a step beside the nodes.
  - **`yyy_35c`**: the squad stayed in the fight by the missile turret, 6000 units back. The one sent to each marker came from there and was shot down on the way, five times. The autopilot now calls the squad (form up) when all of it is far behind a marker. The turret marker that was not carried out in the first runs (`MarkerTurret30`) is closed as long as an enemy sits at the turret (`Turret.IsAvailableFor`) and opens when the gunner is dead.
  - **`yyy_04b`**: it shot at the tree while a script still protected it (`ACTION_MakeInvulnerable`), and then went for barrels behind the fallen tree that nothing needs any more.
  - **`yyy_01c`**: `LineOfSightTrigger0` is for an actor that is hidden, and the trigger only takes what was just drawn (`SeenActor->LastRenderTime`, the same in the PC's code), so it does not go off however long the player looks. Nothing on the way out needs it; the autopilot now leaves such a trigger alone.
  - **`yyy_04c`**: the gunner of `WookieeCannon4` sits behind the cannon, and the player stood before it and shot into the cannon for two minutes. It now steps round a pawn its shots do not hurt.
  - **`yyy_04f`**: the double door behind the first charge opens when the squad has said its lines, some 40 seconds after it goes off. The autopilot jumped past it after 25.
  - **`yyy_05f`**: it left Tarfful alone with the droids.
  - **`yyy_05b`, `yyy_05d`**: barrels a music script waits for, shot at from where they could not be hit.
  - **`yyy_06a`**: `Trigger12`'s middle lies under a slope; and a long walk with fights on it was taken for a standstill. `Mover4` only opens when the spider droid before it is dead, which the paths do not know; what opens a door further along the way is now looked for too.
  - **`yyy_06c`**: the way through `MarkerDoorBreach3` and `MarkerHackDoor4` is taken again, on foot, since a fight that goes on no longer counts as a standstill.
  - **`yyy_06d`**: the trigger where 07 takes his turret (`Trigger38`) also turns the next door on, through a dispatcher. Only a music script waited for its event, so the autopilot left it for last, blew up three tanks from behind a wall (the old `kill` fallback) and jumped on.
- **Without god mode** (`AIWHA_AUTOPILOT_MORTAL=1`, default difficulty). The autopilot plays badly: it stands in the open more than a person would, so these numbers say that things work, not how hard the game is. Its guns were still refilled when they ran low.

  | Map | Played | Outcome | Hurt a minute | Dealt a minute | Squad dealt a minute | Player down / helped up | Mates revived | Bacta | Saves loaded |
  |---|---|---|---|---|---|---|---|---|---|
  | `yyy_01b` | 8.0 min | cut off at the time limit, one life | 357 | 658 | 193 | 8 / 8 | 10 | 1 | 0 |
  | `yyy_01b` | 12.9 min | fifth load used up | 446 | 493 | 262 | 21 / 15 | 3 | 2 | 5 |
  | `yyy_35b` | 8.8 min | own travel to `YYY_35C` | 387 | 620 | 260 | 10 / 7 | 2 | 4 | 3 |
  | `yyy_04b` | 4.0 min | own travel to `YYY_04C` | 201 | 778 | 344 | 2 / 2 | 2 | 1 | 0 |
  | `yyy_06a` | 10.0 min | fifth load used up | 306 | 150 | 611 | 17 / 16 | 0 | 0 | 5 |
  | `yyy_06d` | 10.9 min | fifth load used up | 458 | 322 | 681 | 21 / 19 | 4 | 0 | 5 |
  | `yyy_06d` | 11.6 min | cut off at the time limit | 390 | 300 | 712 | 17 / 14 | 5 | 1 | 2 |

  Seen to work: being hit; going down; asking for help in the helmet's menu; being helped up by the squad, at 100 health; reviving a mate; the shield coming back; bacta to full health; and death, with the game's own menu, "load last save", its question, and playing on from the checkpoint. Nothing is out of line: enemies miss (the Wookiee cannon on `yyy_35b` fires every 0.2 seconds and hit a few times a minute), the squad does its part, and one hit of an anti-armour rocket (400 damage, radius 800, from the PC's `Properties` package) or the missile turret puts anyone down. In early runs many of the player's downs on `yyy_06a` were its own rockets: the launcher fires at the press, along the view as it still is, and the autopilot pressed in the same tick as it turned round from a shut door. It now looks first.
- **A squad member can hang in a fall for ever, on the PC too.** Seen once each on `yyy_35c`, `yyy_04f` and `yyy_06b`: a member stays in `PHYS_Falling` against a steep rock, its speed grows by gravity alone to 12000, it does not move, and it is of no use for the rest of the map.
  - **Why it stays.** It overlaps the rock. A sweep that starts inside a triangle meets it at once (a time between -1 and 0, taken as 0), and the normal is too steep to land on, below 0.7 upwards. `APawn::physFalling` tries the fall, then the slide along that plane, then the way `AActor::TwoWallAdjust` gives, and all three are stopped at time 0. Put on purpose at the place where the one on `yyy_35c` hung (9483, 3676, 1023, inside `StaticMeshActor97`), a member hangs every time: down meets normal (0.69, -0.71, 0.15), up (0.88, -0.47, -0.10), and of six directions only one is free, for 20 units. Nothing in the engine pushes a pawn out of world geometry.
  - **How it gets in.** A member that is late on its link walks on with half its radius (20 for 40) and without blocking others. `UGOAL_FollowLink::Deactivate` gives the full radius back ("Returned cheated collision for Pawn") when the goal ends, for whatever reason it ends: at the link's end, or in the middle when an order or a fight clears the goals. In four such moments traced on `yyy_04f` the member stood 27, 85, 218 and 585 units from the link's end and up to 42 beside its line. There is no test whether the full size fits. On `yyy_06b` one did not: 92 units from the link's end a member that was clear at 20 stood inside `StaticMeshActor986` at 40 in the next tick. It was walking, met an upright wall and was out again after 0.03 seconds.
  - **The PC does the same.** Read against its code: `UGOAL_FollowLink::OnActivate`, `UpdateSelf` and `Deactivate`, what leads into them (`UGoalQueue::UpdateSubgoals` and `Clear`, `ACTBot::GetModifiedDestination`, `APawn::setMoveTimer`, `AActor::SetCollisionSize`), `physFalling`, `TwoWallAdjust`, `ULevel::MoveActor`, and the box walk through a static mesh's triangles. Same sizes, same order, no fit test and no nudge before or after. So the PC can strand a member in the same way, and the port leaves it as it is.
  - **Not settled:** the whole way into a real hang was never caught in the trace: the step above, but in a fall and against steep rock. On `yyy_35c` the log has the size given back shortly before the hang. On `yyy_04f` it has not; the rock there has the tag `FinaleDestroy`, so the map's script may have put it round the member.
  - `AIWHA_HANG_TRACE=1` logs all this ("HANG:" lines), and `AIWHA_HANG_TEST=<pawn>,<seconds>,<x>,<y>,<z>` puts a member somewhere, falling.
- **The squad's rockets that hit the player were the player's own.** A mortal run of `yyy_06d` said 07 had hit the player with the launcher, 8 times for 532. `Pawn.TakeDamage` keeps `LastHitBy` when a pawn hurts itself but does set the damage type, so the autopilot's log put the name of whoever had hit before to the player's own rocket. Traced (`AIWHA_BLAST_TRACE=1`, "BLAST:" lines): the player fires, the rocket goes off 508 units away, the player drops from 115 to 33 in the same tick, and `LastHitBy` still names another. The numbers of the first run fit it too, 66 and 67 a hit with the player firing at a spider droid 795 units off. No squad rocket was seen to hurt the player.
  - The rocket's blast is wider than the scripts say: `AntiArmorProj` has 800 damage and radius 256 there, but the PC's `Properties` package gives it 400 damage and radius 800. The autopilot fired from 400 units on. It now takes the numbers from the game, and a player that can die does not fire where the blast would take half of what it has left. Its log says "itself or nobody" for such hits.
  - What the bots test before they fire was read against the PC all the same (`ACTBot::UpdateFiring`, `ACTBot::SafeToShoot`), and is the same: friends nearer than the target, inside the aim error's cone round the line. The blast radius is not asked for, nor a friend beside or behind the target, so on both a squad rocket can hurt the player.
- **Mission failed, and god mode.** On `yyy_05f` and `yyy_01e` a script waits for Tarfful's death, then says the mission is lost, fades the screen to (230, 242, 255) and hurts the player for 10000 (`ACTION_HurtActor` on `PlayerCommando`). God mode keeps the player alive, so a run goes on behind a screen of one pale colour, with no helmet, to the map's end. That screen is the map's own, not a fault of the renderer. The autopilot now keeps such a friend alive and logs it (`fallback guard`).
- **A line of sight trigger wants the player to look.** On `yyy_01e` two scenes go on only once the player sees Grievous, and then Tarfful, through a window (`LineOfSightTrigger`: `SeenActor` within `MaxViewDist` and `MaxViewAngle`, with nothing between). Standing in the right place is not enough. The autopilot now goes to the nearest place with that view and looks at it.
- **Two scripts that undo each other, round and round.** On `yyy_04f` the last target, a fuel cylinder under the bridge (600 health), can only be hit while the player is at the window it is shot from: `Trigger33` there makes it solid and `Trigger18` below makes it air again, and the scripts behind both go back to waiting. The autopilot took each for a goal and never fired. What such a script waits for now comes last, a trigger touched before the story came to wait for it is touched again, and a thing no path comes near is shot from where it is seen. The rifle's shots hit the window's sill from the floor; from on top of the sill, two rockets from the launcher break it, which is what the squad's line there asks for. A rocket falls on its way (`AntiArmorProj` flies at 3000 units a second in `properties.u` and has `PHYS_Falling`), so it has to be aimed well above a target that far off.
- **The way back that closes.** On `yyy_01c` a crate falls across the way (`BlockLandingPad`) once the whole squad has passed. The autopilot had gone back for the trigger of a searchlight, and was then cut off from the way out. With the change above it leaves such a trigger alone when it can walk to the way out.
- **A trap that wants all four.** The way out of `yyy_01b` is behind a wall the squad blows open. Its marker (`MarkerDemolition4`) stays off until `Trigger10` has the player and all three others in it at once (`TouchThreshold` 4, `bMustExceedCountSimultaneously`); a `Dispatcher` then speaks its lines and sends `AcessHatch`, which turns the marker on. The autopilot did not read a dispatcher's list of events and did not wait for the squad, and was put behind the wall instead; it now does both. A member that was ordered to a turret stays there through "form up" and comes only when the order is taken back (F4, `CancelAllMarkers`).
- **A scene can be broken by being too early.** On `yyy_01e` the way on opens only after a scene behind a window. A player put into that room while the scene plays gets the guard in it killed, and the guard's script is what goes on with the level (`ActTwo`), so nothing is left to wait for. The autopilot now waits a minute before it jumps to a goal no path leads to.
- **The end of `yyy_06b`** (`Teleporter0`, radius 1200) lies behind a pile of crates across the hall. The path network stops in front of them; a player climbs them. The game shows the way with an `EndLevelIconProp` over the crates, and one step crate stands before them. Where no path leads to an exit the autopilot now goes by that icon and jumps, as a player does.
- **The last fight of `yyy_06d`.** At three places the squad member who gets there takes a turret and leaves the squad for good (`ACTION_ChangeSquadMember`), so the squad shrinks to nobody. Then the player mounts the fourth turret (`WookieeHeavyTurret0`; `CTPlayer.TargetType` 12) and shoots three targets on the cruiser, of 10000, 20000 and 15000 health, each made vulnerable when the one before is gone. Rockets then hit the ship, and the map shows its debriefing and leaves for `EPILOGUE`.
- **A squad member destroyed while still in the squad crashed the game there.** `ACTSquadNative::ResetTethers` read `SquadMembers[i].Pawn->Controller` without a test for an empty slot, and the scripts of the finale add new commandos to the squad (`ASquad::AddToSquad`). Seen only when a test put the player at the last turret at once, so that the three had never left the squad. The PC (ctgame 0x10004300) does not test the slot either and would crash too; the port now tests it (see "Other port deviations"). The game's own scripts keep clear of it: the map takes each member out of the squad (`ACTION_ChangeSquadMember`) before it destroys the pawn (`ACTION_DestroyPawn`, `ACTION_DestroyActor`), here and at the one other place where a member goes (`ras_01b`), and a pawn that dies leaves its squad in `Pawn.Died`. A member that is down stays in its slot.
- **A turret's view follows the turret.** In `PlayerManningTurret` the mouse turns the turret (`ChangeAngle`) and `SetRotation` takes the camera bone's angle, so setting the player's rotation does nothing; the autopilot turns the turret's `Yaw` and `Pitch`, no faster than its `Speed`.
- **A charge set by the squad waits for the player** (state `Armed`, target type 9): Use fires it. It never goes off by itself.
- **The ending.** Played in real time from the start of `yyy_06d`, with no level cheat, sound recorded to a file. `yyy_06d` left by its own trigger after 823 seconds, through its debriefing screen (`CTDebriefingInfoYYY`). `EPILOGUE` then plays as a scene in the engine, not as a movie: the gunship's flight with the squad in it, a hologram, lines by the advisor, the squad and Yoda, the land below seen from the open door, a fade, and at 87.7 seconds the credits menu (`CTCreditsMenu`), which stops the level's clock. The credits roll to their end by themselves in about 169 seconds and open the map `Entry` with the main menu (`CTMenuMain`), where `Menu_BG.avi` plays behind the entries. No outro movie is asked for. The recording has sound in every 15 seconds of it, through the epilogue, the credits and the menu, with no silent stretch. The PC was not run beside it.
- **No outro movie should play.** Settled from the game's own data. The game's folder holds eight movies: two logos at the start, the menu's background and five extras. Every other file outside the movie and music folders was searched for movie names in both text encodings, and the only names found besides those eight are two trailers that are not in the folder: one is the engine's attract-mode default, the other belongs to an old debug command. The script action that plays a movie (`ACTION_PlayMovie`) exists, but no map uses it. The credits menu leaves through `ExitLevel`, which opens `Entry` with the main menu, as the run showed. The Xbox disc has the same set plus an attract trailer, and no outro either.
- **"ALAudio: PlaySound: Invalid Value", in bursts** (`yyy_01c`, `01e`, `05b`, `06b`, `06d`), was not `PlaySound`. The voice update gave OpenAL a reference distance below 0, OpenAL kept the error, and the next `PlaySound` asked for it. The sound's smoothed radius swings below 0 for a few frames (-150 to -2 on `yyy_01c`, for a sound of radius 522 or 850) when the way to the listener opens or shuts more than a second after it last did: `FAbstractSource::UpdateRadii` smooths over the time since the last change, and a step longer than a second overshoots. The PC does the same and passes the value on unchecked. No sound is lost: the refused call leaves the distance as it was, and the sound plays on. The port now leaves such a call out, with the same result and no false error.
- **Script warnings that are the game's own**, read in the maps' data and the scripts: `ScriptedSequence.SetActions` "has a NULL action" (empty slots in the `Actions` lists of `yyy_01briefing`, `04a`, `04c`, `04e`, `05a`, `05b`, `05d`, `06d`) and "Accessed array 'Actions' out of bounds" (`05a`, `06d`: the list ends without a last action); `Factory.PostBeginPlay` "has no prototype" (`04f`, `06b`); `ACTION_SpawnActor.InitActionFor` (no `ActorClass` set: `04b`, `05a` to `05e`); `MarkerWeapon.PostBeginPlay` (a snipe marker without an `Anchor`: `05a`, `05b`); `ACTION_AddAmmo.InitActionFor` (it runs before there is a player: `04a`, `35c`); `BreachDoor.UnlockDoor` (a door with no `DoorLeft` or `DoorRight`: `06a`, `06b`); `Mover.TriggerControl` (`SavedTrigger`, as on `GEO_01C`).
- **Warnings not traced to their cause**, which by their script look like the game's own: `Accessory.TakeDamage` and `TrandoshanMercenary.TakeDamage` with no damage type (many weapon classes set no `MeleeDamageType`); `Bowcaster.PostLoadBeginPlay` and `LaserWeapon.StopFire` (`AmmoType`); `StatusEffect_Electrocute.Activate` (`PawnOwner`); `Weapon.DownWeapon.AnimEnd` on the scavenger droid (`Owner`); `Pawn.AddAccessory` on the briefing's hologram; `Mover.MakeGroupReturn` "Label not found" and `ActivateDoor` "State not found". Two more were not looked into at all: `ScriptedController.InitForNextAction` (`SequenceScript`: `01c`, `04e`, `05e`, `06c`) and "Scripted Sequence FAILURE" from `FailAction` for the engineer's `ACTION_PlaySound` (`04c`). None was compared with the PC.

## The RAS maps

Found with `tools/smoke_maps.py --drive --campaign` in the runs of 2026-12-20 and 21 (god mode on; a skip is the autopilot's `Darman` after 600 seconds; a fallback is where it could not do what the map wanted).

- **How each map ended.** "Merged" is a run on the autopilot with the Kashyyyk work (#59) in it, which is the newer; "earlier" is a run before it, given only where no merged run got to the map.

  | Map | Run | Ended by | Fallbacks |
  |---|---|---|---|
  | `ras_01briefing` | earlier | own travel | none |
  | `ras_01a` | merged | skip | teleport 6, event 3 |
  | `RAS_01B` | merged | skip, still making headway | teleport 4, event 1, ammo 1 |
  | `RAS_01C` | merged | skip, still making headway | teleport 3, kill 3 |
  | `ras_02b` | merged | own travel | teleport 1, ammo 3 |
  | `RAS_02C` | merged | own travel | kill 3, ammo 1 |
  | `RAS_02D` | merged | own travel | none |
  | `RAS_02E` | merged | skip | ammo 2 |
  | `ras_03a` | merged | own travel | ammo 3 |
  | `RAS_03B` | merged | own travel | kill 1, ammo 5 |
  | `RAS_03C` | merged | crash at about 80 s (earlier run: skip) | teleport 4 (earlier run: kill 9) |
  | `RAS_04A` | earlier | own travel | teleport 3 |
  | `ras_04b` | merged | own travel | ammo 3 |
  | `RAS_04C` | earlier | own travel | teleport 2 |
  | `ras_04d` | merged | skip | teleport 1, kill 4, ammo 9 |

  Apart from `RAS_03C`'s crash in the autopilot (below), no map crashed, logged a critical error or hung. The player was not downed, and every quick save loaded back.
- **What the skipped maps' ends wait for**, from their own scripts (`AIWHA_AI_TRACE_SCRIPT`, `_EVENT`, `_DUMP`, `_STATE`):
  - `ras_01a`: the exit `Teleporter0` has no collision until `ScriptedTrigger13` has had `SliceUnderway` and `OpenSezMe`, which come from the squad slicing `HackTerminalRAS0`. In the merged run that terminal was `Disabled` with the tag `EndHack`, and it never started. Upstream of it, `Counter0` needs `countforhudcom4` twice, and its only sender is `Trigger11`, where every teleport spot was refused (see below). This is the autopilot's doing: it does not get the player into `Trigger11`. No port fault was found.
  - `RAS_01B` and `RAS_01C`: in the merged run both were still making headway when the skip came, so they ran out of time. On `RAS_01B` the chain to the exit runs through `Trigger2`, which hangs in the air (see below).
  - `RAS_02E`: `ScriptedTrigger30` loops until `JammerDestroyed` (from `DemolitionCharge4`'s `ChargeExplode`) and `NoMoreBadGuys` are both set. Then it sends `EndLevel`, and from there `ScriptedTrigger10` sends `EndThisLevel` to `ScriptedTrigger27`, which runs `ChangeLevel RAS_03A`. The merged autopilot worked on `NoMoreBadGuys` and never went to the charge; the one before #59 set the charge at 530 s. This is the autopilot's doing, because it does not follow `ACTION_IfCondition`.
  - `RAS_03C`: the ship `Prop2` is held invulnerable (`bMakeGod`) until `BothTurretsReady`. That needs both turrets manned: `TurretOccupied`, then `Turret1Ready` and `Turret2Ready`. The kill fallback left it in the state `Prop` with health 3000. This is the autopilot's doing: it does not man turrets for a condition. In the merged run the game crashed at about 80 s with a segmentation fault, after four teleport fallbacks. The backtrace runs from `FAutopilot::Tick` through `ChooseGoal`, `Wanted` and `Waits` into `Providers`, in `PortAutopilot.cpp`. That is the autopilot's goal search, not the game. The frames were read against a rebuild made after the crash, so the exact line is not certain. Two loops there, in `Providers` and `Waits`, walk a script from its `ActionNum` with no lower bound, where `Fails` uses `Max(*At, 0)`. A script whose `ActionNum` is -1 would read before its array. This has not been reproduced.
  - `ras_04d`: the squad finished hacking `MarkerHackTerminal2` by 311 s and was on `MarkerHackTerminal1`, under droid waves, at the skip. Before #59 the autopilot stood guard for 330 s while the marker never finished. This looks like time and squad pace, not a port fault, but it is not proven.
- **A scavenger droid on the head.** A `TrandoshanScav` that reaches the player from outside its view lands on its head (`UStateFlyingAttack`, maneuver `0x200000`). The controller goes to the state `PlayerPossessed`, and the player holds the droid as a weapon (`AttachedScavDroid`) whose `Fire` strikes it; `AnimNotify_ThrowScav` throws it off. Left alone it drills and kills the player six seconds later. Under god mode it cannot, so the autopilot stood possessed for the rest of `ras_01a`, and the squad's hack it ordered there could not start. It now taps fire while possessed, as a player does, and threw the droid off in about four seconds each time.
- **A prop held invulnerable.** `ACTION_MakeInvulnerable` with `bMakeGod` sends each prop with its tag to the state `None`, where `Prop`'s global `TakeDamage` subtracts nothing; with `bMakeGod` off it sends them to `Invulnerable`, whose `BeginState` goes on to `Damagable` while the prop has health. The kill fallback's 1,000,000 damage leaves such a prop whole, and the autopilot's log now says so, with its state (`AT: drive kill left … state … health …`).
- **Ends behind conditions.** Some maps end in a script that loops over `ACTION_IfCondition`s on `TriggeredCondition`s rather than waiting for an event: `RAS_02E`'s `ScriptedTrigger30` sends `EndLevel` once `JammerDestroyed` and `NoMoreBadGuys` are both set, and `RAS_03C`'s `ScriptedTrigger40` sends `BothTurretsReady` once `Turret1Ready` and `Turret2Ready` are. The autopilot follows an event from what triggers it to the scripts that wait for it; it does not follow these conditions.
- **Exits that are shut.** A `Teleporter` with a URL keeps its collision (`PostBeginPlay` turns it off only without one), so a map that holds an exit shut turns its collision off in the editor and on with `ACTION_SetCollision` (`CollideActorTag`). On `ras_01a`, `Teleporter0` (to `RAS_01B#FromA`) is enabled from the start but has no collision until `ScriptedTrigger13` has had `SliceUnderway` and `OpenSezMe`, the squad slicing the hack terminal `HackTerminalRAS0`.
- **Teleports that did not move the player.** A teleport refused at every spot is now logged (`AT: drive teleport found no spot`), and the one taken says how many were refused before it. On `ras_01a` all 25 spots inside `Trigger11` (editor group `01_TorpRoom1Editor`, the only sender of `countforhudcom4` to `Counter0`, which needs two) were refused, standing and crouched alike, and the player walked over the place and fell to the floor below it. On `RAS_01B`, `Trigger2` (on the way to the exit, through `SlaverIntroVO` and `LookAtMe`) is a slab 40 units high that hangs 450 units over the floor beneath it, so no spot in it has ground under it and the teleport puts the player on that floor. What brings a player into either has not been found.
- **Reading the traces.** `DumpProperties` leaves out every value equal to the class's default, so a missing `NumToCount` on a `Counter` means 2, and a missing `bEnabled` on a `Teleporter` means it is on. `Counter.Trigger` runs `--NumToCount` (native 138, the pre-decrement); the decompiled script shows every byte pre-decrement as a post-decrement. The PC's core.dll registers 138 as the pre-decrement (`0x10130570`) and 140 as the post-decrement (`0x10130690`), as the port does. `AIWHA_AI_TRACE_STATE=<actor>` logs an actor's state every ten seconds.
- **Script warnings on these maps** are the ones the Kashyyyk runs found (above): `ACTION_SpawnActor.InitActionFor` on `ras_03a`, and `Accessory.TakeDamage` with no damage type for a `SBDChest` from `RAS_02E` on. Neither comes with the autopilot's kill fallback.

## The RAS maps, second pass

Runs of 2026-12-21 on the autopilot after #66, #93 and #97, with the changes below; a longer limit is the `--seconds` of the run. Counts are the autopilot's fallbacks.

  | Map | Limit | Ended by | Fallbacks | What stopped it before |
  |---|---|---|---|---|
  | `ras_01a` | 1500 s | skip at 1440 s | teleport 11, event 6 | the slice's terminal is turned on only after `FlamingWreckageSeen`, which never came (below) |
  | `RAS_01B` | 1500 s | its exit at 876 s, reached by teleport | teleport 7, event 1, ammo 4 | time, then no path to `Trigger28` or to the exit |
  | `RAS_01C` | 1500 s | skip at 1440 s | teleport 2, event 10, kill 2, ammo 3 | an order the squad refuses (below); 19 teleports before the marker change |
  | `RAS_02E` | 600 s | own travel at 509 s in one run of three; the other two were skipped at 539 s | ammo 4; ammo 5; ammo 5 | the conditions it ends on; then, in the last run, nothing it could find |
  | `RAS_03C` | 900 s | own travel at 607 s, 638 s, and 663 s on main with #76 and #101 | teleport 4, ammo 7; teleport 6, ammo 8; teleport 6, ammo 8 | the invulnerable ship, the conditions, and the crash |
  | `ras_04d` | 900 s | own travel at 528 s | ammo 10, kill 1 | the last terminal's marker, given up on while it was still off |

- **Conditions.** A script that goes round reading `ACTION_IfCondition`s, rather than waiting for an event, now has its unmet conditions followed: the `TriggeredCondition` with the action's `TriggeredConditionTag` is set by its tag (`TriggeredCondition.Trigger`), so what sends that tag is a goal. Such a script is a step on the way, not a switch, so its goals are not put after the rest. On `RAS_02E` this took the autopilot to the jammer's charge (`DemolitionCharge4`, which sends `JammerDestroyed`) as well as to the droid factories behind `NoMoreBadGuys`. On `RAS_03C` it also follows `ScriptedTrigger17`, whose two conditions (`lamp_on`, `TooLateForOMG`) both lead on to `Dragger1`.
- **Invulnerable props.** A prop is hurt only in a state of its own: the props of `ras_01a` that can be shot are in `Damagable`, while `ACTION_MakeInvulnerable` sends one to the state None (`bMakeGod`) or to `Invulnerable`. The autopilot now leaves a prop it cannot hurt out of its kill goals and logs it (`AT: drive leaves … be`). On `RAS_03C` it shot at the Trandoshan ship (`Prop2`) for the rest of the map; now it goes on to the turrets, and the ship goes to `Damagable` when `BothTurretsReady` comes.
- **RAS_03C's turrets.** `ScriptedTrigger40` waits for `TurretOccupied`, then every second reads `Turret1Ready` and `Turret2Ready` and sends `BothTurretsReady`. `ScriptedTrigger39` and `ScriptedTrigger38` set each condition on `SquadOnTurret1` and `SquadOnTurret2` and toggle it back on the turret's release. Each of those events is sent both by the turret's `PlayerControlEvent` (the player takes it) and by its marker's `EventUnderway` (a squad member takes it: `MarkerTurret0` for `TrandoshanMissileTurret3`, `MarkerTurret30` for `TrandoshanMissileTurret0`). Following the conditions, the autopilot ordered the squad onto both markers, and the map ended by its own travel. The scripts' own comment is "tests for any squad on turret", so two squad members on the turrets is a way the map allows; the player taking one itself was not needed. All three runs took a little over 600 s, so with the 600-second limit the campaign runs use, the map is still skipped by a few seconds.
- **RAS_03C's crash** was the autopilot's `Present(nullptr)` matching an empty slot in the level's actor list (#97). Both crashes came just after a quick save that followed the save check's quick load; the core showed `Present(Actor=0x0)` from the line-of-sight branch of `Providers`. With the test in, `RAS_03C` went through three saves and the load back.
- **ras_01a's slice.** The exit waits on `ScriptedTrigger13`, which needs `SliceUnderway` and `OpenSezMe` from the squad slicing `HackTerminalRAS0`. That terminal starts in `Disabled` (its `InitialState`) with the tag `EndHack`, and no event is sent to that tag: `ScriptedTrigger12` takes it out of `Disabled` with `ACTION_GotoState` (`TargetTag` `EndHack`, `State` `Auto`) once `FlamingWreckageSeen` comes, which `Counter2` sends after `ScriptedTrigger9`'s `ScavVsSeeker`, from `Trigger20`. In three 600-second runs the autopilot spent the map on `Trigger0`, `Trigger7` and `Trigger11` and reached `Trigger20` at about 520 s, by teleport, just before the skip, so the terminal was never enabled and the slice never began. No squad member was seen failing a hack. With a 1500-second limit the autopilot got through `Trigger20` and on, but `Counter2` still never counted to two. It counts `WreckageCount` from `ScriptedTrigger9`, after `ScavVsSeeker` and then `DeadScav`, and from `ScriptedTrigger3`, after `CloneCasualties`. Neither `DeadScav` nor `CloneCasualties` ever became a goal: the autopilot found nothing that sends them. `LineOfSightTrigger1`, which would send `FlamingWreckageSeen` too, starts disabled and its tag is its class's name, so nothing turns it on. What should send `DeadScav` and `CloneCasualties` was not found. It is open whether that is the autopilot missing a sender or the game not making one.
- **ras_01a's `Trigger11`.** It is a cylinder of radius 256 and half-height 128 whose bottom (z 1152) is at the height of the upper floor, but it hangs over a shaft, about 276 units past the floor's edge. A trace of the player every tenth of a second shows it walking off the edge at y -774 and falling: at y -929 it is at z 1017, already below the trigger and still outside it, and it lands at z 777 under the trigger's middle. So it never passes through the trigger, and no touch was due. The 25 spots `TeleportInto` tries above the trigger are inside the ceiling: the refusals now say why (`world LevelInfo0, test move fails`, and the lines up and down start in solid). A player would reach it only by jumping off the edge; the autopilot does not jump. Its event fallback sends `countforhudcom4` instead.
- **RAS_01B with a longer limit** got past where it stopped at 600 s, but ended at 876 s by teleporting to the exit: `Trigger28` (which leads to `runVO2`) hangs about 620 units over the floor the player stands on, the nearest path node it reaches is 2012 units off it, and the path edge to `Door4` is blocked; the exit then had no path either.
- **RAS_01C with a longer limit** went back and forth from 839 s on, by teleport, between `MarkerHackTerminal22` beside the exit and `MarkerDoorBreach51` 12,600 units away, and was skipped at 1439 s after 19 teleports. The order at `MarkerHackTerminal22` never took: its icon is drawn (as `UnRender.cpp` draws every marker icon) over the actor that carries the marker, `HackTerminalRAS23`, which stands 4250 units from the marker. The autopilot went and teleported to the marker, from where the icon is out of reach. It now goes to the icon's carrier when that is more than 600 units from its marker. That made the order target (`targettype=4`), but the marker stays `Enabled`. The aid `AIWHA_MARKER_TEST` calls the marker's own `ExecuteMarker`, and it returns 0 as well. The squad refuses this order whoever gives it. Whether the PC refuses it too is not known. It may be the marker standing so far from its terminal, or the squad having no path to the terminal's `SquadMarkerSpot9`. Past it the autopilot's event fallback sends `turretloving2`, and the map then stalls on `Trigger16` (`Beaters`), with no path to the exit.
- **ras_04d with a longer limit:** the squad hacked two of the three terminals by 400 s, and then the autopilot had nothing to do until the skip at 1439 s. `ScriptedTrigger15` turns the last terminal (`HackTerminalRAS0`, tag `FinalSliceTerminal`) on with `ACTION_GotoState` after `FireAtWill`, `IntoControlRoom` and `TurretRoomEmpty`. The objective tracker had sent the autopilot to that terminal's marker before then, while it was `Disabled`. A marker found so went into the autopilot's list of things done, and the tracker's goal was skipped for good once given up on. Now a marker that was off and never ordered is given up on for a minute, as the scripts' goals are, and so is the tracker's goal. The autopilot went back once the script had turned the marker on, the squad completed it, and the map ended by its own travel.
- **RAS_02E after the jammer.** Of three runs, one ended by its own travel at 509 s, and two were skipped at 539 s. In the last run, on the rebased build, the jammer's charge went off at about 360 s, and the factory droids were down by about 430 s. From then on the autopilot wanted nothing, and the level did not change in the 110 s left. Open: whether `ScriptedTrigger30` sent `EndLevel`, and what the change to `RAS_03A` waited for after it. An event trace of `EndLevel` and `EndThisLevel` would tell.
- **Why a teleport spot was refused** is now logged: the world geometry `FindSpot` tests, whether a test move passes (then a pawn or a mover is in the way), and what the lines up and down hit.

## Geonosis faults taken down to the function

Found on 2026-12-21 with the aids below, on our own build only. The autopilot runs had god mode on. Each item names the function that refused, what it was given, and what would have had to be different.

- **GEO_04D's anti-armour attachment (`DC17mAntiArmorWeaponPickup1`): the port gives it.** Two ways to the pickup:
  - **Touch.** With the player put on the pickup (`AIWHA_EXEC_SEQ` `GOTO`), `Pickup.Touch` ran. It called `Pawn.FindInventoryType(DC17mAntiArmor)`, which returned None, and returned there. Touching gives only more of a weapon the pawn already carries.
  - **Use.** With the player standing on it and nothing in its sights, Use went `CTPlayer.Use` → `PlayerController.Use` → `ServerUse`, which walks what the pawn touches. From there: `Pickup.PickupUsedBy` → `ValidTouch` → `GameInfo.PickupQuery`. Each held item's `HandlePickupQuery` let the pickup through, so `PickupQuery` returned True. Then `TriggerEvent` sent the pickup's event, `SpawnCopy` → `Weapon.GiveTo` ran, and the inventory held `DC17mAntiArmor` with 4 rounds. Nothing here differs from how the scripts say it should go, so it was not set against a pickup on another map.

  The autopilot missed it in two ways:
  - It counted the goal reached at 194 units, outside the pickup's 84-unit cylinder. `ServerUse` then found nothing touching: the trace shows `ServerUse` with no call under it.
  - `CTPlayer.Use` gives a press to `ServerUse` only when the player's target is none of the things a press goes to instead. With an enemy targeted (type 7) it orders the squad onto the enemy. `CTPlayer.SelectTargetType` makes a pickup in range target 6, which `Use` passes on.

  The autopilot now walks until the pickup is in the pawn's `Touching` list, looks at it and presses Use. On GEO_04D it took the attachment at 341 s and fired it at the dwarf spider droid, which went from 3468 health to dead by 491 s without the kill fallback. In a second run, after #86, it took the attachment by 230 s, ordered `MarkerHackDoor3` and then `MarkerHackTerminal3` (the last order at about 590 s), and was skipped at 600 s with only the ammunition fallback besides. So GEO_04D now runs out of time rather than into a fault (with a longer limit it ends by its own travel: below).
- **GEO_03D: `APawn::FindPath` from `PlayerStart1` to `PathNode14` gives -1, and no test refuses.** `PlayerStart1` has no link out and none in. The flood over every link, with no test applied, reaches only the start. `PathNode14`'s three links in all come from nodes the start does not reach. GEO_04A's player start has no links either, while 258 of GEO_03D's 260 nodes have links out (the other two are `WarriorPerch`es). So the start's isolation is in the map's paths as loaded; a port that dropped links would not drop them from the start alone. The autopilot had used the player start as "the node nearest" a place when it estimated costs. Its `NodeNear` now passes over nodes with no links.
- **Squad orders that fail at planning, GEO_03D.** `UGOAL_Goto::Replan` returns `GS_PlanFailure` because `AController::GeneratePathingGoals` finds no path. The anchor and the end node are both there. From `PathNode20` (where the squad stands) to `PathNode30`:
  - the shortest chain of links is `PathNode20` → `CombatPoint0` → `SquadMarkerSpot15` → `BlockedPath8` → `PathNode30`;
  - `SearchPath` refuses one link of it, the forced link (flags 0x100) into `BlockedPath8`, whose `bBlocked` is set (tag `EntranceGridDestroyed`);
  - no other chain leads there;
  - `ALevelInfo::Reachable` agrees: of the nodes within 1200 units of the destination, only `SquadMarkerSpot15` is in a region reachable from `PathNode20`.

  In the earlier run where `MarkerHackTerminal2` failed, the member sent there stood with its anchor on `PathNode30`, the far side of that gate from the marker. So these plans cross a gate the map keeps shut until its event, and failing is right. For a plan to succeed, `BlockedPath8` would have had to be open, or the member on the same side as its destination. In a traced 600-second run two members failed this way 1131 times, all towards `PathNode30`, while following the player. With no autopilot they stayed idle and nothing failed. A member comes to stand there by walking through once the gate is open, and the PC's squad asks for the same walks (second pass, below).
- **A squad member anchored on a teleporter, geo_03a.** In a run near the level's end (458 s) `Commando62Delta0` failed twice. Its anchor was `Teleporter0`, and `ALevelInfo::Reachable` from there gives 0 for every node near its destination: `PathNode65`, then `CoverPoint44`, which is 38 units from the pawn. So `GeneratePathingGoals` had no start that leads anywhere. For the plan to succeed the anchor would have had to be a walking node beside the pawn rather than the teleporter; the PC takes the teleporter too (second pass, below). The level ended by its own travel 26 s later, so it cost nothing. The other plan failures in the Geonosis runs are pawns spawned in play (`GeonosianWarrior`s, and pawns whose class the trace did not yet name), not the squad.
- **Squad orders that fail at planning, GEO_05C: not caught again.** Three of eleven earlier runs, untraced and on older autopilots, logged "Marker goal … failed" for `Commando07Delta5`. Since then, six runs with `AIWHA_PLAN_TRACE` caught none, and all six ended by their own travel: four in real time and two at a fixed step of 1/30 s, three of them on the autopilot after #86 (two of those after #122 too). A fixed step does not make it come every run; whether it makes it never come, six clean runs cannot tell apart from a fault that came in three of eleven before the autopilot's changes. The only GEO_05C plan failures traced were `SuperBattleDroid`s'.
- **geo_03a: the player walks off an open edge; it does not pass through anything.** Since #86, two runs ended by their own travel (at 506 s and 484 s, one teleport each) with no deep fall, so geo_03a no longer needs the skip. To see the earlier fall, the player was put at the spot the autopilot last walked before it in an earlier run, and walked east:
  - its base was `StaticMeshActor68` (mesh `New_SpireBalcony`), the floor flat (normal 0.02, 0.01, 1.00);
  - it left the ground at (1242, -6364, 6910) at a walk (velocity 382, -238, 0), with nothing beneath within 4000 units;
  - it fell 14500 units in 6.3 s to the level's floor at z -7592.

  The pawn's own sweep (flags 0xdf, its cylinder) found nothing between its steps on the way down. No actor that blocks a pawn comes within 200 units of the edge besides the balcony itself, and a step past the edge is outside it. A frame from the spot shows the edge open onto a deep chasm, with no rail, and a bridge with enemies across it. A player walking that way falls too, so no collision fault is passed on. The autopilot had walked straight at a barrel to shoot across the chasm. Since #86 it does not step over the edge of a chasm.
- **geo_05a: the walk starts where no walking node is.** The player came to (25260, 8257, -3110) by walking west from (28602, 8551, -3110), where the teleport fallback for `Trigger52` had put it. There `APawn::GetAnchor` finds no anchor. The only navigation points within 2000 units are `FlyPoint`s, 430 to 600 units lower, and each is behind a static mesh or `BlockingVolume35` from where the player stands. So the autopilot's flood (an anchor, or a node in sight within its measure) reaches nothing, and the walk went straight at `MarkerDemolition2` and stuck against the scenery. `SquadMarkerSpot4`, the anchor at the landing, has no links. The level's first stretch, a lift (`Mover7`) up from `PlayerStart1` (which has no links either), has no node in sight until the top. Each later teleport to `MarkerDemolition2` found no spot: the marker stands 4800 units from its charge (`DemolitionCharge2`, at (25208, 8470)), over no floor, while the charge is beside where the walk stuck. Since #122 the autopilot goes to a marker's icon when it is far from the marker. In a run after it, the teleport went to the charge at 363 s and the charge was set. The player then touched `Trigger39` by walking, still with no anchor and no node in reach (the same `FlyPoint`s, now behind the level's own geometry). The next goal, `Trigger45`, which a script waits on, is about 12,000 units above it. The walk stuck against the level's geometry, and the map was skipped at 600 s. How a player reaches that stretch of the map and leaves it, by a walk the path network leaves out or by a lift, has not been found.
- **The three maps that still needed the skip**, on the autopilot after #86 and #122:
  - `geo_03a` ended by its own travel in both runs (506 s and 484 s, one teleport each).
  - `GEO_04D` was skipped at 600 s while ordering its last terminals. With a 1200 s limit it ended by its own travel at 804 s, with one kill fallback (rock cover) and one teleport (to `Trigger6`, by the lift to the exit).
  - `geo_05a` is still skipped, at the climb to `Trigger45` above.

**Aids added for this** (all but `GOTO` with `AIWHA_AI_TRACE` set):
- `AIWHA_SCRIPT_TRACE=<object, class or function>[,...]`: each script call on a match, and every call under it, with its arguments and what it returned. A leading `-` leaves a function out, with all it calls. `AIWHA_SCRIPT_TRACE_MAX` caps the lines.
- `AIWHA_PATH_WHY=<from>,<to>[;...]`: `FindPath`'s answer, and `SearchPath`'s tests on each link of the shortest chain with no test applied, plus the links out of the pawn's reach that refuse it. `player` stands for the node nearest the player.
- `AIWHA_PLAN_TRACE`: each plan `UGOAL_Goto::Replan` gives up on, with its inputs and the classes of the controller and pawn (pawns spawned in play all share one name), and for the nodes near the destination (or the pawn) what `FindBestEndAnchor` (or `GetAnchor`) asks of each.
- `AIWHA_FALL_TRACE=<units>`: a deep fall's last ground, base, floor and take-off; what lies beneath; what blocks near the edge; and each falling step the pawn's sweep finds blocked.
- `AIWHA_EXEC_SEQ` `GOTO <actor>` or `GOTO x y z [yaw]`: puts the player at an actor or a place.

## The RAS maps, third pass

Runs of 2026-12-21 on main after #122 and #86. The traces used #110's aids (`AIWHA_SCRIPT_TRACE`, `AIWHA_AI_TRACE_NAMEREF`) in a local build that was not committed, plus three temporary logs that were not committed either: one in `ASquadMarker::GetMarkerUsability`, one in `ACTPlayer::SelectTargetType` for one item, and one in the squad's marker-goal bookkeeping. Counts are the autopilot's fallbacks.

  | Map | Limit | Ended by | Fallbacks | Before |
  |---|---|---|---|---|
  | `RAS_01B` | 1500 s | own travel at 473 s | teleport 2, ammo 2 | its exit reached by teleport at 876 s |
  | `RAS_01C` | 1500 s | own travel at 264 s | teleport 2, ammo 1 | skipped at 1440 s |
  | `RAS_02E` | 700 s | own travel at 440 s and at 585 s | ammo 3; ammo 5 | two of three runs skipped at 539 s |
  | `ras_01a` | 1000 s, on the build before #122 | skip at 1034 s | teleport 9, event 4 | the same |

On this branch rebased over #110, the three ended by their own travel again: `RAS_01C` at 296 s (teleport 2, ammo 2), `RAS_01B` at 524 s (teleport 2, ammo 3) and `RAS_02E` at 459 s (ammo 5).

- **RAS_01C's terminal.** The player is alone on this map: no other commando is in the level. The marker `MarkerHackTerminal22` stands 4250 units from its terminal `HackTerminalRAS23` from the moment the map loads; every other terminal on the map is about 96 units from its marker. `HackTerminalRAS23` faces -Y (yaw -16384), and its use is from that side.
  - **Which test refuses.** `ExecuteMarker` in state `Enabled` reads `CurrentMarkerAction` (`MA_Activate`) and calls the native `Initiate`. `ASquadMarker::Initiate` refuses because `GetMarkerUsability` returns 1. That function passes `bValidSetup` (True), then the squad, anchor and leader tests (`CTSquad2`, `HackTerminalRAS23`, the player is the leader). It returns 1 at the test for squad members other than the leader: there are none.
  - **Why the marker was used at all.** Standing 187 units from the terminal, inside its `PlayerRange` of 192, the player was behind it, and `ACTPlayer::SelectTargetType` did not offer the terminal (type 8). The terminal was usable, usable by the player, the player had its inventory, and its marker was not active, but the facing test gave 0.84 against `ActivateDotProdMax` 0.00. So it went on to the marker the terminal belongs to and returned type 4, and `Use` sent that to `ExecuteMarker`.
  - **For the PC.** Two questions answer this from the PC's functions: does `SelectTargetType` compare the item's facing with the view against `ActivateDotProdMax` in this way, and does `GetMarkerUsability` return 1 for a squad of one? If both do, the game is right and only the autopilot was wrong. It stood behind the terminal because its nearness test measured to the terminal's own location. It now closes on the terminal's front, and from there it hacked the terminal itself at 100 s.
  - **Read against the PC (after #136):** both match ours. `ACTPlayer::SelectTargetType` takes the dot product of the item's forward direction with the view direction and offers the terminal only when `ActivateDotProdMax` is strictly greater, so a player behind it gets the marker (type 4). `ASquadMarker::GetMarkerUsability` counts the squad members other than the leader and returns 1 when there are none, whatever the marker's required count says. The RAS_01C findings are the game's own behaviour.
- **RAS_01B's door and `Trigger28`.**
  - `Door4` is the path node of `Mover17`, a `TriggerControl` mover tagged `OpenSezMe4`; `bBlockedWhenClosed` makes the node blocked while the mover is shut. `Trigger32` stands at the door and sends `OpenSezMe4`. It is an `OtherTriggerTurnsOn` trigger tagged `FirstDoor`, and nothing on the map sends `FirstDoor`, so it keeps its default and is active from the start; so are `Trigger9` and `Trigger12`, the other two with that tag. The door opens when the player walks up to it. Nothing in the game failed to run: the autopilot's planner took the blocked node for a wall. It now plans through a shut door whose mover's tag is sent by an active trigger at the door, and logs each one (`Door1`, `Door4` and `Door5` on this map).
  - `Trigger28` is on an upper floor (z -827), with `Trigger15` and `Trigger34`; all three send `comintagetcha`, and all three start inactive (`bInitiallyActive` False, tagged `PostSevenDoor`). `ScriptedTrigger15` turns them on (`PostSevenDoor` at its action 13). The way onto that floor is `Mover9`, the droid hall's door (`OpenSezMe2`), which `Trigger12` opens. In a run on merged main the player reached the floor, touched `Trigger28` at 171 s while it was still off, and `Trigger12` opened `Mover9`. With the door change the map ends by its own travel at 473 s. Its two teleports went to `Trigger12` (2111 units off, at 76 s) and `Trigger19` (at 196 s), which are still open.
- **RAS_02E after the jammer.**
  - A correction to the second pass: the run skipped at 539 s did not see the jammer's charge go off at about 360 s. The demolition voice lines in that log were from the first charge, `DemolitionCharge3`.
  - On merged main two runs ended by their own travel. In one, the squad set `DemolitionCharge4`: it went from `Placed` to `Armed` 10 s later (532.7 s to 542.7 s, level time), as `DemolitionCharge3` had (142.4 s to 152.4 s), and it went off 5 s after that. In the other, the charge was blown by damage before it was armed.
  - Of the two runs that stalled, the traced one (900 s) shows the squad placing the charge, the marker reaching `Completed` 11.3 s later, and `NoMoreBadGuys` being set; `ScriptedTrigger30` then kept going round its conditions to the end, so `JammerDestroyed` was never set. That trace left out `Tick` and `Timer` and everything under them, and the charge arms in its `Tick` and goes off from its `Timer`, so it cannot say which of the two did not happen.
  - Open, then, and not reproduced on merged main: why the charge did not go off in those two runs. A run that keeps `Tick` and `Timer` in the trace of `DemolitionCharge4` would tell.
- **ras_01a's senders.** Both hang on the player reaching the upper floor (z 1185), where the autopilot finds no path. Its path search from the start reaches a single node.
  - `DeadScav` is the `PawnEventFromFactory` of `PawnFactory16`: it is sent when the scav that factory makes dies. The factory is `Offline` until `ScavVsSeeker`, which `Trigger20` sends, and `Trigger20` is on the upper floor. In a 1000 s run the teleport fallback touched `Trigger20` at 522 s, both `PawnFactory16` and `PawnFactory6` went `Online`, and `PawnFactory16` made its scav. The scav attacked a seeker droid, perched at z 1850, and was still alive at the limit, so `DeadScav` never came.
  - `CloneCasualties` is sent at action 16 of `ScriptedSequence2`, which `TrandoshanScav0` runs from the start. Its controller stayed at action 2, waiting for `GoGo`, for the whole run, while the scav flew its patrol between `PathNode46` and `PathNode47`. Its moves were not blocked: no hit on any move, and it turns about 45 units short of each node. `GoGo` comes from `Dispatcher2` (after 7 s), or from a clone spawned at `SpawnPoint4` when it reaches `CoverPoint0` on its route. `SpawnPoint4` spawns on `clonetoasties`, which `Trigger4` sends, and `Trigger4` is on the upper floor too. Who triggers `Dispatcher2` was not looked up.
  - No port function was found giving a wrong answer here. Open: how the player is meant to reach the upper floor from the start.

## Geonosis, the second pass: a lift, a gate, a teleporter and the time limit

Found on 2026-12-21 with the aids below, on our own build only.

- **geo_05a's way up is a lift.** The goal the autopilot stuck under, `Trigger45`, sits at z 9000 beside a grate (`Mover116`, tag `CloseGrate`). Touching the trigger closes the grate behind the player, and the grate's `OpenedEvent` is the `checkpoint03Trigger` that `ScriptedTrigger7` waits for. The way up from the second charge's floor is a lift pod, `Mover37` (tag `Lift01`, `TriggerToggle`). It stands at (24608, 9280, -3331) with two keys, the second 12,176 units up, so it carries a rider to z 8845, about 3400 units from `Trigger45`, in 18 s.
  - What sets it off: `Trigger56`, 33 units from the pod's centre, sends `Lift01Lockdown`. `ScriptedTrigger27` waits for that, holds the player (a briefing, invulnerable) and then triggers `Lift01`.
  - No path runs up the shaft, so the autopilot's search for `Trigger45` reached nothing and it walked at the wall below. It did not know that the pod leads there.
  - The autopilot now has a general rule for a goal no path leads to and nothing opens. It looks for a mover that stands within 3000 units of the player (and 600 in height) and has a key that takes a rider much nearer the goal (at least 2000 units nearer, and at least 400 units up or down). It then touches the trigger on that mover, or with none stands on the mover. While the mover it stands on is moving, it lets go of every key, so it rides the lift to the end.
  - Whether a lift is moving is told from its own location over the last second. One of the move flags stays set on the map's first lift (`Mover7`) after it stops, and a hold on the flags kept the player on it for the whole run. Riding the lift closes the step even when someone else set it going: in one run a squad member touched `Trigger56` first, and once up, the teleport fallback took the player back down to it.
  - In two runs after this, the lift (`Mover37`) carried the player to z 9049. `Trigger45` was touched (the last 1200 units by the teleport fallback), and `checkpoint03Trigger` followed. The autopilot then rode the next lift (`Mover3`, tag `Lift03`) by the same rule, ordered `MarkerHackTerminal21`, set `DemolitionCharge6` and touched `Trigger41`. With the time limit's grace it went on to about 810 s.
- **geo_05a's last lift goes back down: the autopilot's fault, not the port's.** The way out (`Teleporter1`, z 17975) is up `Mover4` (tag `Lift04`), set off by `Trigger21` on its pod through `ScriptedTrigger28`. In the driven runs the pod went up and came back down at once, leaving the player at the bottom.
  - The chain, traced with the player put where the autopilot had stood: `Mover.DoOpen` → `InterpolateTo(1, 5 s)`. 0.32 s later, `ULevel::CheckEncroachment` found the player in the pod's way. It pushed the player (`moveSmooth`), and the player was still not clear. So `Mover.EncroachingOn(player)` returned True (`ME_ReturnWhenEncroach`), and `MakeGroupReturn` → `DoClose` took the pod back.
  - What held the player: the lift's cage is three thin `PhysicsVolume`s that the map sets to block players (`bBlockPlayers`; the class default is off). The east one, `PhysicsVolume0`, spans x 26616 to 26632, and the pod spans x 26477 to 26599. The autopilot's teleport fallback had put the player at the centre of `Trigger21` (x 26613), which lies against that wall, so the player's cylinder stood inside the wall. `AActor::IsBlockedBy` (read against the PC, the same) lets such a volume block a player, so it could not be carried up.
  - With the player put beyond the wall, not on the pod, the pod rose normally to z 19050 in 5 s. So the lift itself works, and there is nothing to pass on. A teleport into a trigger now puts the player inside a volume that blocks players only when no spot clear of one is grounded (`FarMoveActor` does not test volumes). Refusing such spots outright kept GEO_04D's player out of its exit lift's trigger, which is inside one, and that map was skipped.
  - In the driven run after that, three spots inside `PhysicsVolume0` were passed over, and the player was put on the pod at x 26565. The pod carried it up, and **geo_05a ended by its own travel** (at 720 s of game time; the time limit's grace played it on past 600 s). A second run ended by its own travel at 675 s. So geo_05a needs the grace but not the skip. GEO_04D still needs it in some runs (above).
  - Three more runs on the branch's last head, after main's #147 and #151 were merged in:
    - One, traced, ended by its own travel at about 849 s.
    - One, traced, went up `Mover37` and `Mover3` and set `DemolitionCharge6` (39 goals met). It was then skipped at 749 s: a fight held it beside `Trigger21`, the last lift's trigger, which no path reaches, and 120 s passed with no goal met.
    - One, untraced, stalled before the first lift, at `MarkerDemolition2`, the charge at the foot of `Mover37` (about 25300, 8470, -3110, the stall the whole-campaign run saw there). The player had been put there by the teleport fallback, well ahead of the squad. It ordered the marker every few seconds for 700 s, and the marker stayed `Enabled` and was never set. Not caught in either traced run after it, so the squad's side of it is not known.
- **The time limit of `tools/smoke_maps.py --drive`.** A map that met a goal (reached or touched one, or ordered a marker for the first time on the map) within the last `--grace` seconds (120) is not skipped at `--seconds` but played on while it goes on meeting them, up to `--max-seconds` (twice `--seconds`). `--grace 0` gives the old fixed limit. With `--seconds 600`, GEO_04D played on from 600 s, with its last goal met 51, 81, 7, 5, 35 and 65 s before each half-minute look, and ended by its own travel at 771 s. A map that stopped meeting goals is still skipped at its time. In two later GEO_04D runs it was skipped all the same:
  - at 839 s, by the teleport refusal described below, now fixed;
  - at 928 s: rock covers held it to 840 s, and on the 23,000-unit way to the exit lift's trigger 120 s passed with no goal met.

  At first an order given again to the same marker counted as a goal met, so the geo_05a run that stalled at `MarkerDemolition2`, ordering it over and over, played on to the 1200 s most. Only a marker's first order on a map counts now.

  So the grace is a start, not a cure, for a slow map with a long walk at the end. GEO_05B (602 s and 713 s) and geo_04c (426 s) ended by their own travel on this branch.
- **GEO_03D: how a squad member comes to be beyond `BlockedPath8`.** It walks there, once the gate is open.
  - The grid is `Prop0` (mesh `PileDoorGrid`, tag `EntranceGrid`), 169 units in front of `BlockedPath8`. `DemolitionCharge2`, beside it, sends `EntranceGridDestroyed` when it goes off. That is `BlockedPath8`'s tag, and `BlockedPath.Trigger` turns its `bBlocked` off.
  - In a traced run, the squad set the charge and it went off by 33 s. The script then logged `BlockedPath8` as no longer blocked. The player walked through between 30 and 40 s, and `Commando40Delta0` followed on foot. Its anchors went `SquadMarkerSpot15`, `BlockedPath8`, `PathNode26`, `PathNode30` within 2 s, at walking pace and with no jump in its position.
  - So no member was teleported, spawned or given an anchor across the gate while it stood on the near side.
  - The six plans the squad failed in that run all came before the gate opened (11 to 30 s), all towards (-12087, 17051) beyond it. `SearchPath` refused the forced link into `BlockedPath8` while it was still blocked, which is right.
  - What asks for those walks, traced in two more runs:
    - The squad is in stance 5 (search and destroy) at objective 2, with `NextGoto` 2.
    - `ACTSquadNative::PrepareObjective` makes that objective's actor, `PathNode30`, the `LatestGotoPoint` and the `FormationFocus`.
    - `SetupMemberTether` gives each member `FormationFocus` as its `TetherTarget` (tether type 2).
    - `UStateTether::Plan` adds a top-level `UGOAL_Goto` to the anchor of that target for a member whose movement role is 3. Its `Replan` then fails at the shut gate every few seconds until the charge goes off.

    So the squad's objective list points beyond the gate while the grid still stands.
  - **The PC's squad asks for the same walk, so this is the game's own behaviour.** Read again beside ours, all of it the same:
    - The map gives the squad objective 0 `PathNode76`, 1 `PathNode20` and 2 `PathNode30` as plain go-to entries: no event to wait for, no radius, not optional. The first entry with an event is the one after them.
    - `PrepareObjective` (ctgame 0x10005980) and `SetupNextGoto` (0x10003160) set up the next entry as soon as the one before is complete, with no test of the way there. `CheckGotoForCompletion` (0x10005030) completes a go-to entry when the squad's leader is within its radius, and an entry without one uses the squad's `DefaultSearchAndDestroyRadius`, 768 units here. `PathNode20` is on the near side of the gate, so walking up to the grid completes objective 1 and starts objective 2.
    - `SetupMemberTether` (0x100048f0), `UStateTether::Plan` (0x10042d10) and `UGOAL_Goto::Replan` (0x1002eb20) then ask for the walk, and ask again after each failure.
    - `APawn::SearchPath` (engine 0x1047fa40) passes over a link whose end is blocked, unless that end is the goal and the caller asked for blocked nodes to be ignored. A shut `BlockedPath` is a blocked node like any other.
  - `APawn::GetAnchor` (0x104e43d0) hands over to a link's end only if `CanBeValidAnchorFor` says yes, and the base class's answer (0x10320510) is "not blocked"; `ABlockedPath` does not override it. `GetLinkTowards` (0x1046e410) has passed over a blocked end before that. So the branch does test `bBlocked`, on the PC and in ours, and a shut gate cannot become an anchor that way.
- **geo_03a: a squad member anchored on a teleporter.** `Teleporter0`, the level's way out, has a collision radius of 600, a height of 100 and no links.
  - In a traced run, at 495 s `Commando07Delta0` stood 586 units (flat) and 64 units (height) from it. `APawn::GetAnchor`'s search over all nodes takes the first node, in `NavigationPointList` order, whose cylinder the pawn is inside, before it sorts the rest by distance (`findStartAnchor`). `Teleporter0` came first. `CoverPoint44`, the nearest node that could be an anchor, was 102 units away but outside its own 60-unit radius, so it was never weighed.
  - The next calls kept the teleporter through the "inside the anchor's cylinder" branch, and every plan from it failed: `ALevelInfo::Reachable` from a node with no links reaches nothing.
  - For the plan to succeed, the anchor would have had to be a walking node with links. Either a teleporter's wide cylinder would not count as being on it, or the node with links nearest the pawn would be taken first.
  - **The PC gives the same anchor, so this is the game's own behaviour.**
    - `APawn::GetAnchor` (engine 0x104e43d0) takes the first node in list order whose own cylinder (its radius, flat, and its height) holds the pawn. It passes over a node that is blocked, that answers `CanBeValidAnchorFor` with no, or that is 1200 units away or more. It does not ask whether a node has links. The sort by distance (0x104e42e0) and the line checks (0x104e3f60) come only when no cylinder holds the pawn.
    - `ATeleporter` does not override `CanBeValidAnchorFor`, so it answers yes while it is not blocked. Only `AFlyPoint`, `APerch` and `AJumpDest` have their own (0x1046e2b0, 0x1046e2d0, 0x1046e290), which ask what the pawn can do.
    - The list is the map's own. `LevelInfo.NavigationPointList` and each node's `nextNavigationPoint` are saved in the map, and neither the PC nor ours rebuilds them on loading. In play only a node spawned while paths are built on the fly is added (0x1046fe10). In both runs below the running level's list was the map file's, node for node.
- **The anchor and the path search, checked by running as well as by reading.** The squad's objectives and tether above were compared by reading only. One driven run of each map with a local logger (not committed) wrote down the node list with its links, and every `GetAnchor` and `FindPath` call with what it was given, to the bit. Each call was then run in the PC's own `GetAnchor` and `SearchPath` in an emulator. An anchor counts as the same only with the same node, the same times written back and as many line checks asked for; a path only with the same cost and the same links in the same order. The line checks' answers were taken from our run, and the pawn had no controller, so the PC's own line checks and the reserving of nodes are not part of this.

  | | `geo_03a` | `GEO_03D` |
  |---|---|---|
  | How the run ended | own travel, 380 s | own travel, 511 s |
  | Nodes in the list | 317, in the map file's order | 260, in the map file's order |
  | `GetAnchor` calls | 28,855 | 40,491 |
  | - of them past the quarter second in which the last anchor is kept | 2,629 | 2,702 |
  | - of them answered with the first node in the list whose cylinder holds the pawn | 268 | 224 |
  | - of those, where that node is not the nearest that could be the anchor | 48 | 36 |
  | **`GetAnchor` calls the PC's code answers otherwise** | **0** | **0** |
  | `FindPath` calls | 2,187 | 1,358 |
  | - of them refused | 1,504 | 156 |
  | **`FindPath` calls the PC's code answers otherwise** | **0** | **0** |

  Both symptoms came up in these runs:
  - geo_03a: at 358.55 s `Commando40Delta0` stood 263 units (flat) from `Teleporter0`, and 64 units from `CoverPoint30`, whose radius is 60. It was given the teleporter in three calls, and its plan to `PathNode65` failed. The PC's code gives the teleporter in the same three calls.
  - GEO_03D: the plan trace logged ten failures by the squad between 11 and 46 s, all to `PathNode30`, before the gate opened (after 50 s). There `ALevelInfo::Reachable` had already said no, so `FindPath` was not asked, and those plans are not among the calls above. So the PC's `SearchPath` was asked for the way to `PathNode30` over the recorded network, from the three nodes the failing members were anchored on (`PathNode20`, `SquadMarkerSpot15`, `CombatPoint19`). It finds none in the state just before the gate opened, and one through `BlockedPath8` from each of them just after. `Reachable` itself (0x104461f0) was compared by reading only.
- **GEO_05C's intermittent marker failure: not caught, and no longer chased.** Six more traced real-time runs (12 traced in all, 2 of them at a fixed step) logged no squad marker failure, and no plan failure by a squad member. All six ended by their own travel, between 308 and 588 s. It came in three of eleven untraced runs on the autopilot before #76, and it has not come since.

**Aids added for this:**
- `AIWHA_ANCHOR_TRACE=<pawn class>[,...]`: each anchor `APawn::GetAnchor` gives such a pawn, with the branch that chose it, its distances against its cylinder and links, and the nearest node that could have been the anchor.
- `AIWHA_NEAR_TRACE=<actor or x,y,z>:<radius>[;...]`: at 2 s and every 10 s after, the actors about a point, with their collision, state, mesh, tag and event; after the first list, only what changed and what went.
- `AIWHA_PLAN_TRACE` now also names the goal queue and the goals that asked for the failed walk, the bot's state, its tether target, and the squad's stance and objective.
- `tools/smoke_maps.py --grace`, `--max-seconds`.

## The RAS maps, fourth pass

Runs of 2026-12-21 on main after #136, with this branch's change for set charges. The traces used #110's aids again in a local build that was not committed, plus a temporary floor probe that was not committed either: at a given time it sent short lines straight down through a grid of points every 200 units and logged each surface that had open space above it.

Every RAS map once more, in three campaign runs from `ras_01a`, `RAS_02D` and `RAS_04A`, with 1000 s of game time a map and a quick save checked 60 s in. "Time" is the game time the map ran, from the run's report; for the last four maps it is the level time at the end, from the log, because that run was stopped once it had left `RAS_04D` and wrote no report. "Parts lost" counts the Karma parts the log says fell out of the world, and "SimErrors" counts Karma's `SimError` lines. Both are only counted here. The runs were on main at #136, before #135 (Karma's hull tests) and #147 (god mode and ammo kept through a campaign run) were merged, so these two counts are from before #135. No map crashed, logged a critical error or hung, and every quick save loaded back.

  | Map | Ended by | Time | Fallbacks | Crashes | Parts lost | SimErrors |
  |---|---|---|---|---|---|---|
  | `ras_01a` | skip | 1030 s | teleport 9, event 4 | 0 | 0 | 0 |
  | `RAS_01B` | own travel | 450 s | teleport 2 | 0 | 0 | 0 |
  | `RAS_01C` | own travel | 348 s | teleport 1 | 0 | 0 | 0 |
  | `ras_02a` | own travel | 399 s | event 1, teleport 1 | 0 | 1 | 0 |
  | `ras_02b` | own travel | 484 s | teleport 1, kill 1 | 0 | 0 | 0 |
  | `RAS_02C` | own travel | 521 s | kill 1 | 0 | 0 | 0 |
  | `RAS_02D` | own travel | 371 s | ammo 2 | 0 | 4 | 0 |
  | `RAS_02E` | own travel | 632 s | ammo 3 | 0 | 10 | 0 |
  | `RAS_03A` | own travel | 403 s | none | 0 | 1 | 0 |
  | `RAS_03B` | skip | 1031 s | ammo 1 | 0 | 0 | 0 |
  | `RAS_03C` | skip | 1025 s | teleport 6 | 0 | 0 | 0 |
  | `RAS_04A` | own travel | 878 s (level time) | ammo 6, kill 6, event 2 | 0 | 2 | 3 |
  | `RAS_04B` | own travel | 483 s (level time) | event 2 | 0 | 0 | 0 |
  | `RAS_04C` | skip | 1000 s (level time) | ammo 2 | 0 | 0 | 0 |
  | `RAS_04D` | own travel | 583 s (level time) | none | 0 | 0 | 10 |

  The three skips other than `ras_01a` were not looked into. What they were doing at the end:
  - `RAS_03B` ended its own travel in the first pass. From about 160 s the autopilot went for the missile turret `TrandoshanMissileTurret0`: `ScriptedTrigger61` waits on `BlastedHoleSwitch`, which comes from `Prop2`'s destroyed state. At the skip the player was still manning it (`PlayerManningTurret`).
  - `RAS_03C` had no goal for its last 450 s. In the first pass its end was found waiting on both turrets being manned (`BothTurretsReady`).
  - `RAS_04C` ended its own travel in an earlier run. At the skip it was working `MarkerDemolition4`, on the way to the walker's cannon (`ATTEWalkerCannon0`), which no path reached.

- **RAS_02E's stall came back, and it was the autopilot's.** Both runs with `DemolitionCharge4` traced, `Tick` and `Timer` included, stalled. In each the squad placed the charge, it went from `Placed` to `Armed` 10 s later (354.5 s and 282.6 s, level time), and it never went off. An armed demolition charge goes off only when the player fires it: the player's hand signal (`StartHandSignal`, then `HandSignal.FireWeapon`) sends `TargetActivate`, which takes the charge to `Explode`. The autopilot did set the goal "use `DemolitionCharge4` because the charge is set": the charge was about 1040 units away, but the walk to it cost about 8250, because the way up to the jammer leads further off first. It then dropped the goal once the player was more than 3000 units from the charge, the furthest the autopilot looked for a set charge. A set charge is now a goal of the script that waits on it, at any distance. With that change, the charge went off at 398.4 s and 348.1 s in two runs, and the map ended by its own travel at 436 s and 386 s. It ended the same way in the table run. The two stalls of the second pass were very likely the same thing; their trace left out `Tick` and could not show it.
- **RAS_01B's two teleports.**
  - To `Trigger12`. From the start, the corridor from `PlayerStart1` (y 10130) to `Trigger12` (y 7790), both at x -4889, has floor all the way at z -896, according to the probe. It has no path node: `PlayerStart1` has one link out, and the search from it reaches two nodes. The autopilot sets off down the corridor, straight for `Trigger12`, and turns back after about 20 s. The goal it chose first gets the extra cost of one that no path comes near. That lets the objective tracker's `Commando07Delta1` take over, since the tracker wins against any goal that costs more than 1.5 times the straight distance to it. But no path reaches the tracker's member either: it is on the lower floor, and the straight line to it runs into the corridor's wall. The walk then goes back to `PlayerStart1`, and the teleport follows. A player simply walks down the corridor. Nothing in the port is at fault: the map has no nodes there. A small rule would stop this: the tracker should not take over from a nearer goal when no path comes near the tracker either. It is not made here.
  - To `Trigger19`, on the lower floor (z -1163). From the upper floor the shortest chain of links goes through `Door5`, `Door1`, `BlockedPath0`, `Door4` and `SquadMarkerSpot0`. `Door5` is `Mover13`, which `Trigger10` opens; `Trigger10` starts off (tagged `PostSevenDoor`, `bInitiallyActive` False) until `ScriptedTrigger15` turns it on. `Door1` is `Mover1`, which `Trigger22` opens, and that trigger is on from the start. `BlockedPath0` is tagged `Crate1`, which `ScriptedSequence3` sends. The crate opens only after the player has gone through `Door1`: `Trigger26`, which stands beside that door and is on from the start, sends `boo1guy`; that brings in `PawnFactory6`'s pawn, which runs `ScriptedSequence3`, the scene that sends `Crate1` and kicks the crate over. `SquadMarkerSpot0` (on the lower floor, at the trap marker `MarkerDisarmTrap0`) is blocked from the start, and nothing was seen unblocking it; both were still blocked at 214 s in one trace. So no whole path reaches `Trigger19` from the upper floor while the player is still on it. In two runs on this branch, the planner counted `Door5` and `Door1` as open at about 90 s, by #136's rule for doors that open when walked up to. With no whole path, the autopilot then walked straight at `Trigger19` and stopped against a wall at about -2410,6290, short of `Door1`; it teleported at 183 s and at 188 s. A player walks on through `Door1`. Nothing in the port was found at fault. The rule this needs is for the autopilot to walk as far as the links go toward a goal no path reaches, then look again; it is not made here.
- **ras_01a: the way to the upper floor is a stair, not a lift.** The player starts alone (the briefing says the squad has split up). The start area has no walking path nodes, only the `FlyPoint`s the scavenger droids fly by and the `PlayerStart`. All 51 `PathNode`s are on the upper floor (z about 1250) or in one room at z 520. The probe shows the way:
  - The torpedo bay, where the player hacks `HackTerminalRAS3`, has its floor at z -384. The hack sends `DoorHackResults`, and 5 s later `TorpedoTubeDoor` opens `Mover4` in the bay's east wall (x -9984, y -7424). In the port it slid its 832 units, to y -6592.
  - Past that door is the torpedo room (x -9600 to -7800, y -5600 to -8000). Its floor is at z -640, a drop of about 250 from the bay, and on it stands `Trigger0` (radius 2048), the next goal the scripts want.
  - Along the room's north wall, the level's own geometry climbs at about 1 in 2. It runs west along y -5600 from z -640 at x -7800 to z 160 at x -9600, then east along y -5400 from z 160 up to z 1152 at x -7600. 1152 is the upper floor's height, and that floor runs on at y -5000 to -5200.
  - `RisingTorp` (`Mover6`) lifts a torpedo only 110 units and is not part of the way. `Mover3` (`TorpBayAccess`) is a door into the bay, which `Trigger18` beside it opens.
  - Everything on the way that moves runs in the port. The autopilot cannot walk it because no path node leads from the bay to the top of the stair: its search from the bay reaches four or five `FlyPoint`s, so it teleports. Walking it would need the autopilot to find a way over the floor itself, with no path network. That is not a small change and is not made here. No port function was found giving a wrong answer. The Geonosis branch (`t3/fault-inputs`) has no rule for riding a mover yet, so nothing here duplicates it.

## The RAS maps, fifth pass

Runs of 2026-12-21. The first part was run on #151's head (22a317a), as merged. The rules after it were run before and after on two trees: "before" is main after #138 (fe0fa82), and "after" is this branch with main after #138 merged in (8591f4f). Each run is a campaign run from the map itself, with a quick save checked 60 s in. The time limits were 1000 s for the RAS maps, 700 s for `RAS_01B` and 900 s for `geo_01a`, with #138's grace for a map still meeting goals. No run crashed, logged a critical error or hung, and every quick save loaded back.

### Why RAS_03B, RAS_04C and RAS_03C did not end by their own travel

None of the three is a regression in the port. In each, the autopilot was at fault; nothing in the game was found behaving differently from the first pass, so nothing was bisected.

- **`RAS_03B`: skipped in 3 runs out of 3** (two on main after #151, one after #138). The way on needs `Prop2`, the grate, destroyed. #59's rule sends the player to the nearest free turret to shoot a prop, and that is the missile turret `TrandoshanMissileTurret0`. That turret turns only a quarter turn each way from where it rests, and `Prop2` lies outside that range. The player stayed in the seat aimed as far round as it would go, never fired, and nothing let it give the turret up while it still had a mark.
- **`RAS_04C`: skipped in 3 runs out of 3.** The regulator `Prop7` has to be shot from the walker's cannon `ATTEWalkerCannon0`. The autopilot held the fire key down, but that cannon fires once each time the key is pressed. One shot hit (2500 health to 1250), and none followed.
- **`RAS_03C`: own travel in 2 runs out of 3** (675 s and 690 s), and skipped in the third. In the skip, the squad was busy attacking and never took the two turret markers, `MarkerTurret0` and `MarkerTurret30`. The player manned the two turrets in turn, stepping down from each after 20 s with nothing to shoot. The map needs both turrets manned at once. This is the autopilot and chance in how the fight went; no rule is made for it here.

### Rules, before and after

Three runs each on both trees. Karma's lost parts and `SimError` lines were counted as in the fourth pass, and only counted. On `RAS_04C` 4, 7 and 4 parts were lost before and 5, 9 and 5 after, and on the other maps no more than one in a run. There was one SimError line in a run of `RAS_04C` before, 20 and 10 in two runs of `geo_01a` before, and none in any run after.

- **The objective tracker does not take over from a nearer goal when no path comes near the tracker's own thing either** (`RAS_01B`, `Trigger12`). Where no chain of links leads near the goal, the walk goes straight on instead of back to a node that is further from the goal (here `PlayerStart1`, the corridor's only node).
- **Where no path reaches a goal, the walk goes as far as the links go towards it, and the goal is looked at again from there** (`RAS_01B`, `Trigger19`). The links are followed whether or not anything blocks them for now, since what blocks them may open when the player comes near.

  | `RAS_01B` | Teleports | Time |
  |---|---|---|
  | before | 2, 2, 2 (`Trigger12` and `Trigger19` each time) | 509 s, 427 s, 466 s |
  | after | 0, 0, 0 | 375 s, 401 s, 412 s |

- **A turret is chosen only if it can turn to the thing to be shot; its fire key is pressed again and again, not held; and a mark it has not harmed in 60 s is let go**, so that #59's 20 s step-down follows. On `RAS_03B` the after runs pass over the missile turret, and the player walks to `Prop2` and shoots it by hand. On `RAS_04C` the cannon brings `Prop7` down.

  | Map | Before | After |
  |---|---|---|
  | `RAS_03B` | skip, skip, skip (1024 s, 1024 s, 1025 s) | own travel, own travel, own travel (444 s, 374 s, 429 s) |
  | `RAS_04C` | skip, skip, skip (1024 s, 1024 s, 1024 s) | own travel, own travel, own travel (607 s, 630 s, 647 s) |

  Two of the three "before" runs on each map are the main-after-#151 runs from the first part.

- **A fight after a squad order holds the goal for 90 s at most** (`geo_01a`). Until now, every tick the player had a target after ordering a marker counted as the fight after the order, with no limit. That kept the goal alive, kept off the lack-of-headway clock, and set the order off again and again. On `geo_01a` the player is alone and the bacta's marker is ordered with nobody to carry it out; in the whole-campaign run it shot at droids 3300 to 4300 units away until the 1500 s ran out. 90 s is how long the autopilot already waits for a marker the squad is carrying out (`bWaiting`).
- **A fight at long range that kills nothing is no headway** (`geo_01a`). A fight that goes well on the way still holds off the lack-of-headway clock for up to 180 s. It now counts only while the player or its squad hurts an enemy within 1500 units, or has killed one in the last 30 s. With only the 90 s limit (a build of this branch without this rule), none of three runs stuck at the bacta. But in one, the player stood 800 units short of the bacta's marker from 195 s to 440 s, hitting droids 2000 to 2600 units off that the level kept sending, and all three ran out of time.

  | `geo_01a` | Orders of the bacta's marker | Ended by | Time |
  |---|---|---|---|
  | before | 72, 5, 1 | skip (at the bacta until the skip), own travel, own travel | 935 s, 835 s, 835 s |
  | 90 s limit only | 3, 10, 13 | skip, skip, skip | 937 s, 935 s, 945 s |
  | after | 12, 5, 1 | skip (still walking to `Trigger6`), own travel, own travel | 945 s, 899 s, 596 s |

  The rest of the map's time goes to `Trigger43`, which no path reaches: it takes two teleports and an event fallback in every run, before and after. Then the walk to `Trigger6` is long. The skip in the after runs came while the player was still getting nearer to `Trigger6`.

**How the 90 s limit sits with #138's "only a marker's first order counts".** Both answer a marker ordered over and over, but they act on different things. #138's rule decides only what counts as a goal met for the time limit's grace. The first order of a marker counts; a second order of the same marker does not, so ordering it again cannot stretch the map's time. The 90 s limit acts on the autopilot's own goal. Once the player has been at the marker for 90 s, a fight no longer keeps the goal from ending, no longer holds off the lack-of-headway clock, and no longer sets the order off again. Neither undoes the other. The orders again come from the fight after the order, so the 90 s limit makes fewer of them; the grace did not count them before and does not now. In the after runs on `geo_01a` the bacta's marker was ordered at most 12 times, and the map's time was not stretched by it.

### Left as they are, and one taken from the campaign agent

- **`ras_01a`'s walk without path nodes stays unmade.** It is an autopilot limit: the way from the torpedo bay up the stair to the upper floor has no path nodes (fourth pass), so the autopilot teleports there.
- **Notes from the campaign agent.** Of these, only the teleport ring in the `geo_04d` note is taken; the rest are not made here.
  - On `geo_03a`, `SetCharge()` never lets a charge it has given up on come back, unlike the goal choice, which lets a give-up expire after 60 s. An armed charge that had been given up on was then never fired. On main it did not happen in three runs.
  - On `geo_04d` the map hung, and more time did not cure it.
    - In two runs of 1500 s, the teleport into `Trigger6` put the player at the back of the exit lift (`Mover29`). That spot overlaps `PhysicsVolume3` by 11 units. The volume is a thin wall there that blocks players. The lift went up without the player, who was left at the bottom of the shaft until the skip.
    - With the player put on the lift and left alone, the lift carried it up from three spots clear of that wall, one of them only 2 units clear.
    - `TeleportInto()` tried rings out to three quarters of the trigger's radius. One more ring, at the full radius, reaches the lift's floor clear of both volumes. With that ring, on main at eed5a76, two runs of 1500 s ended by their own travel (793 s and 887 s). Without it, one run in five did.
    - Those runs are the campaign agent's. The ring is taken into this pass, but it was tried on no other map. On a map where today's inner rings find no spot, it can change where the player lands. The before and after runs above were not made with it.
    - Not made here: the walk still pushes against the wall beside the doorway instead of lining up with the opening, so the teleport is still needed. #138's grace counts goals met, not getting nearer to the goal, but changing that alone would not have saved these runs.
  - On `yyy_04f`, one run in the campaign agent's runs was skipped. The fuel cylinder `StaticProp5` was down to 40 health when the autopilot marked it as not hurt by its shots and left it. After that the only triggers listed were `Trigger18` and `Trigger33`, both as loops, and the player stood without a goal. The player very likely passed `Trigger18` (which makes the cylinder air again) and never went back to `Trigger33` (which makes it solid). This was read from the goal list and not traced. In three more runs the cylinder was destroyed and the map ended by its own travel, so it is an occasional miss: one run in four so far.
