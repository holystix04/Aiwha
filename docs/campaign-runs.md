# The whole campaign in one run

What happened when the autopilot played every campaign map in one process, from the prologue to the credits. It is a test of the port, not of the levels: a map that needed a fallback or was skipped may still be playable by a person, and nobody has yet played the campaign through by hand.

## The run

- **Build:** commit `ed4e9eb`, which is main with #161.
- **Date and machine:** 2026-12-21, Linux, without a window or sound device.
- **Command:** `AIWHA_FIXED_STEP=0.0333 python3 tools/smoke_maps.py --campaign --seconds 1500 --grace 0 --max-seconds 1500 -j 1 --save-check 40`. God mode is on and each map gets at most 1500 seconds of game time. The grace, which plays a map on while it still meets goals, is off, because the earlier run below did not have it.
- **Result:** 56 maps, then the main menu, in one process: 4,381 seconds of real time, exit code 0, no crash.
- **55 maps ended by their own travel and 1 was skipped,** `ras_01a`.

**Earlier run.** The same setup on `a791bdf`, earlier the same day, ended 48 of the 56 maps by their own travel. It skipped eight: `geo_01a`, `geo_03a`, `geo_04d`, `geo_05a`, `ras_01a`, `ras_02e`, `ras_03b` and `ras_04c`. It took 10,813 seconds of real time, with other work on the machine.

## Map by map

- **Time** is game seconds, with what the save check's reload repeats.
- **Fallbacks** are what the autopilot did that a player cannot: `ammo` refills a gun, `teleport` moves the player to a goal it did not reach, `kill` removes an enemy or thing it could not, and `event` sets off a script's event by hand. In all there were 232 ammo, 46 teleport, 10 kill and 12 event (earlier run: 270, 42, 21 and 21).
- **Save check:** the game's own quick save after 40 seconds, then its quick load.
- **Lost** counts loose Karma objects that fell out of the world, 70 in all (earlier run: 77). SBD is a super battle droid. Whether each went through a floor or into a chasm is not known from this run. The PC's own code loses parts through floors too ([findings.md](findings.md#parts-that-fall-through-floors)).

| Map | End | Time | Fallbacks | Save check | Lost |
|---|---|---:|---|---|---|
| `pro` | own travel | 165 | - | refused by the game | - |
| `geo_01briefing` | own travel | 53 | - | level ended first | - |
| `geo_01a` | own travel | 829 | 7 ammo, 2 event, 7 teleport | loads back | - |
| `geo_01b` | own travel | 260 | 2 ammo | loads back | - |
| `geo_01c` | own travel | 146 | 2 ammo | loads back | - |
| `geo_03a` | own travel | 545 | 4 ammo, 3 teleport | loads back | 3 bridge pieces |
| `geo_03c` | own travel | 244 | 4 ammo | loads back | 1 elite warrior head, 3 elite warrior wings, 1 elite warrior pelvis, 1 elite warrior leg elbow |
| `geo_03d` | own travel | 503 | 7 ammo | loads back | - |
| `geo_04a` | own travel | 301 | 4 ammo | loads back | 2 falling rocks, 1 warrior pelvis |
| `geo_04b` | own travel | 326 | 8 ammo | loads back | 8 falling rocks |
| `geo_04c` | own travel | 451 | 6 ammo | loads back | 1 warrior hip |
| `geo_04d` | own travel | 948 | 13 ammo, 1 kill, 1 teleport | loads back | 3 falling rocks |
| `geo_05a` | own travel | 515 | 3 ammo, 5 teleport | loads back | - |
| `geo_05b` | own travel | 654 | 9 ammo | loads back | 6 loose props |
| `geo_05c` | own travel | 281 | 3 ammo | loads back | 1 SBD shoulder |
| `ras_01briefing` | own travel | 55 | - | level ended first | - |
| `ras_01a` | **skipped** | 1500 | 5 event, 10 teleport | loads back | - |
| `ras_01b` | own travel | 466 | 2 ammo, 1 kill, 1 teleport | loads back | - |
| `ras_01c` | own travel | 519 | 2 ammo, 1 event, 7 teleport | loads back | - |
| `ras_02a` | own travel | 369 | 1 ammo, 1 event, 1 teleport | loads back | - |
| `ras_02b` | own travel | 286 | 2 ammo | loads back | - |
| `ras_02c` | own travel | 203 | 3 ammo | loads back | 2 ceiling turret parts |
| `ras_02d` | own travel | 252 | 2 ammo | loads back | 2 ceiling turret parts, 1 slaver mask |
| `ras_02e` | own travel | 367 | 4 ammo | loads back | 3 ceiling turret parts, 1 SBD shoulder |
| `ras_03a` | own travel | 321 | 2 ammo | loads back | - |
| `ras_03b` | own travel | 316 | 4 ammo | loads back | - |
| `ras_03c` | own travel | 582 | 3 ammo, 5 teleport | loads back | 1 scavenger wing, 1 scavenger head, 2 pickups |
| `ras_04a` | own travel | 332 | 2 ammo | loads back | 1 SBD shoulder |
| `ras_04b` | own travel | 1079 | 7 ammo, 3 event, 7 kill | loads back | 2 droideka shoulders |
| `ras_04c` | own travel | 702 | 7 ammo, 1 teleport | loads back | - |
| `ras_04d` | own travel | 374 | 6 ammo | loads back | - |
| `yyy_01briefing` | own travel | 49 | - | level ended first | - |
| `yyy_01b` | own travel | 278 | 2 ammo | loads back | - |
| `yyy_01c` | own travel | 178 | 3 ammo | loads back | 2 scavenger wings, 1 scavenger head |
| `yyy_01d` | own travel | 246 | 3 ammo | loads back | - |
| `yyy_01e` | own travel | 295 | 4 ammo | loads back | - |
| `yyy_35a` | own travel | 209 | 3 ammo | loads back | - |
| `yyy_35b` | own travel | 342 | 3 ammo | loads back | - |
| `yyy_35c` | own travel | 299 | 5 ammo | loads back | - |
| `yyy_04a` | own travel | 49 | - | level ended first | - |
| `yyy_04b` | own travel | 298 | 2 ammo | loads back | - |
| `yyy_04c` | own travel | 202 | 2 ammo | loads back | 3 pickups |
| `yyy_04e` | own travel | 159 | 2 ammo | loads back | - |
| `yyy_04f` | own travel | 686 | 10 ammo, 1 kill | loads back | 2 loose props |
| `yyy_05a` | own travel | 113 | 2 ammo | loads back | - |
| `yyy_05b` | own travel | 268 | 4 ammo | loads back | - |
| `yyy_05c` | own travel | 218 | 3 ammo | loads back | 1 SBD hip |
| `yyy_05d` | own travel | 633 | 7 ammo | loads back | - |
| `yyy_05e` | own travel | 301 | 3 ammo | loads back | 1 pickup |
| `yyy_05f` | own travel | 382 | 7 ammo | loads back | 1 SBD hip |
| `yyy_06a` | own travel | 1439 | 11 ammo, 4 teleport | loads back | 2 SBD knees |
| `yyy_06b` | own travel | 726 | 9 ammo | loads back | 1 elite warrior leg elbow, 1 elite warrior knee, 1 elite warrior head |
| `yyy_06c` | own travel | 963 | 12 ammo, 1 teleport | loads back | 2 SBD hips, 3 battle droid heads |
| `yyy07briefing` | own travel | 34 | - | none | - |
| `yyy_06d` | own travel | 1213 | 16 ammo | loads back | 1 warrior hip, 1 dwarf spider droid ankle |
| `epilogue` | own travel | 88 | - | refused by the game | - |

## The skip, and the earlier eight

Seven of the eight maps skipped in the earlier run now end by their own travel. One run each does not show how often they do.

| Map | Now | What it was, and what changed |
|---|---|---|
| `ras_01a` | **skipped** | A limit of the autopilot: the way up to the upper floor is a stair without path nodes, so it teleports and sets events off by hand ([findings.md](findings.md#the-ras-maps-fourth-pass)). From 892 seconds on the player stood in the last scene, about 360 units from the way out, and the scene did not end. The earlier run ended the same way |
| `geo_01a` | own travel, 829 s | The autopilot stayed in a fight at the bacta's marker. #161 limits such a fight. The map still needs 7 teleports and 2 events |
| `geo_03a` | own travel, 545 s | The way out stayed shut because `DemolitionCharge4` was never fired. The autopilot went to it while its shield was up, gave it up, and did not come back once the squad had armed it. The last goal left was `Trigger46`, whose scene only holds the player. Since #151 an armed charge is a goal again. In this run the autopilot gave the charge up in the same way, came back and fired it |
| `geo_04d` | own travel, 948 s | The teleport into `Trigger6` put the player against a thin wall at the back of the exit lift, and the lift went up without it. A standing player clear of that wall is carried up, so the lift itself works. #161 tries spots further out as well, and this run used one. The autopilot still does not walk into the lift by itself |
| `geo_05a` | own travel, 515 s | The way up is by lifts, which #138 taught the autopilot to ride. The map still needs 5 teleports |
| `ras_02e` | own travel, 367 s | The charge at the end is now fired from any distance (#151) |
| `ras_03b` | own travel, 316 s | The player sat in a turret that cannot turn to its mark. #161 passes such a turret over |
| `ras_04c` | own travel, 702 s | The walker's cannon fires once for each press of the key, and the autopilot held the key down. #161 presses it again and again |

No map that ended by its own travel in the earlier run was skipped in this one.

Four maps that ended in both runs took at least 100 seconds longer here: `yyy_01b` (168 to 278 s), `yyy_04b` (175 to 298 s), `yyy_05d` (451 to 633 s) and `yyy_06a` (945 to 1439 s). None of them used one of the new teleport spots. Only `yyy_06a` came near the limit: the autopilot spent about 270 seconds trying to reach a squad member who was down behind a pile of crates, with four teleports. Three more runs of that map alone on the same build took 1003, 706 and 1014 seconds and needed no teleport, so this looks like chance. The other three were not looked into.

The teleport spots that #161 adds were used on two maps. On `geo_04d` they are why the map ends. On `ras_01a` one put the player into `Trigger6` at the first try, where the earlier run needed two; the map is skipped either way.

## Saves

49 maps were saved and loaded back with the player in the same place (within 4 units) and the same health, as in the earlier run. None failed. Of the other seven:

- `pro` and `epilogue`: the game refuses the quick save there.
- The three briefings `geo_01briefing`, `ras_01briefing` and `yyy_01briefing`, and `yyy_04a`: saved, but the level ended before the load.
- `yyy07briefing`: over before the check.

## Memory

The process used 531 MB at the first sample and never more than 628 MB, which is also the last sample (earlier run: 456 MB and 627 MB). The samples are taken every 10 seconds from this run's own process, found by its program's full path. An earlier recorder went by name and once took another run's process for this one.

On the main menu the game's own heap holds steady at 313 MB, measured in a separate run of 35 seconds. A menu opened over a paused level keeps about 7 MB (the menu, its movie and its texture) until 128 destroyed actors are waiting or the next map loads. The rule is `ULevel::CleanupDestroyed`, which matches the PC's. Loading a map closed every old movie.

## Also seen

- **One Karma `SimError`,** with one `BADCHOL`, on `yyy_04f` at 45 seconds, in the fight at the first door. The earlier run had one on `yyy_05b`. This build has #135 and #160, so none was expected. It is the PC's own fault, and #135 only makes it rarer: see [findings.md](findings.md#the-droid-that-breaks-karmas-solver-on-yyy_04f).
  - It is rare and not new with #160: the first minute of `yyy_04f` gave it in 1 of 12 runs on `58949aa`, which is before #160. With #160 (`eed5a76`), 1 of 3 whole runs of the map had it, and 1 of 11 different runs of the first minute.
  - In that last run, which also logged the objects involved, it was a single battle droid falling apart: 12 bodies and 21 constraints, one body spinning at 263 radians a second. The game then removes that droid, as the PC's does, and plays on.
  - That run can be repeated. At a fixed step a run's random numbers come only from the second it starts in, and with the clock held at 1797876620 it gives the same error at 23.7 seconds. Why the droid's constraints fail there is not known.
- **One OpenAL error,** "Invalid Value" before `PlaySound`. In the earlier run it came on `pro`; this time `pro` had none and it came on `yyy_06a`, at about 805 seconds, in a fight. The log does not name the call that left it.
- **No death under god mode.** The earlier run had one on `geo_05a`, most likely from a mover that crushed the player. It did not come back.

## The campaign under AddressSanitizer

A separate campaign run, on the older build `7bfb550`, looked for memory errors only.

- **Result:** all 57 map starts (the 56 maps and the main menu's level), the credits and the menu, in 22,517 seconds. Exit code 0 and no memory error reported. The build stops at the first one.
- **Limits:** leak checking was off. The 39 commits merged between that build and `eed5a76`, and #161 after them, are not covered. Each map got 900 seconds, and 20 maps were skipped at that limit, so their later parts may not have been played.
