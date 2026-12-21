# The whole campaign in one run

What happened when the autopilot played every campaign map in one process, from the prologue to the credits. It is a test of the port, not of the levels: a map that needed a fallback or was skipped may still be playable by a person, and nobody has yet played the campaign through by hand.

## The run

- **Build:** commit `a791bdf`, which is main at `a3ecc32` plus #147. The merges after that (#135, #143, #144, #146, #151 and #138 among them) are not in it.
- **Date and machine:** 2026-12-21, Linux, without a window or sound device.
- **Command:** `AIWHA_FIXED_STEP=0.0333 python3 tools/smoke_maps.py --campaign --seconds 1500 -j 1 --save-check 40`. God mode is on and each map gets at most 1500 seconds of game time.
- **Result:** 56 maps, then the main menu, in one process: 10,813 seconds of real time, exit code 0, no crash.
- **48 maps ended by their own travel and 8 were skipped.**

## Map by map

- **Time** is game seconds, with what the save check's reload repeats.
- **Fallbacks** are what the autopilot did that a player cannot: `ammo` refills a gun, `teleport` moves the player to a goal it did not reach, `kill` removes an enemy or thing it could not, and `event` sets off a script's event by hand. In all there were 270 ammo, 42 teleport, 21 kill and 21 event.
- **Save check:** the game's own quick save after 40 seconds, then its quick load.
- **Lost** counts loose Karma objects that fell out of the world, 77 in all. SBD is a super battle droid. Whether each went through a floor or into a chasm is not known from this run. The PC's own code loses parts through floors too ([findings.md](findings.md#parts-that-fall-through-floors)).

| Map | End | Time | Fallbacks | Save check | Lost |
|---|---|---:|---|---|---|
| `pro` | own travel | 165 | - | refused by the game | - |
| `geo_01briefing` | own travel | 53 | - | level ended first | - |
| `geo_01a` | **skipped** | 1500 | 35 ammo, 5 event | loads back | - |
| `geo_01b` | own travel | 255 | 2 ammo | loads back | - |
| `geo_01c` | own travel | 160 | 3 ammo | loads back | - |
| `geo_03a` | **skipped** | 1500 | 6 ammo, 4 teleport | loads back | 3 bridge pieces |
| `geo_03c` | own travel | 228 | 3 ammo | loads back | 1 warrior head, 1 warrior arm |
| `geo_03d` | own travel | 526 | 6 ammo | loads back | - |
| `geo_04a` | own travel | 307 | 4 ammo | loads back | 2 falling rocks |
| `geo_04b` | own travel | 332 | 7 ammo | loads back | 6 falling rocks |
| `geo_04c` | own travel | 459 | 9 ammo | loads back | 1 SBD elbow |
| `geo_04d` | **skipped** | 1500 | 11 ammo, 1 kill, 1 teleport | loads back | 3 falling rocks |
| `geo_05a` | **skipped** | 1500 | 4 ammo, 3 event, 8 teleport | loads back | - |
| `geo_05b` | own travel | 1218 | 16 ammo, 1 kill, 1 teleport | loads back | 5 loose props |
| `geo_05c` | own travel | 324 | 4 ammo | loads back | - |
| `ras_01briefing` | own travel | 55 | - | level ended first | - |
| `ras_01a` | **skipped** | 1500 | 6 event, 11 teleport | loads back | - |
| `ras_01b` | own travel | 395 | 2 ammo, 2 teleport | loads back | - |
| `ras_01c` | own travel | 497 | 2 ammo, 1 event, 7 teleport | loads back | - |
| `ras_02a` | own travel | 390 | 1 event, 1 teleport | loads back | - |
| `ras_02b` | own travel | 281 | 2 ammo | loads back | 1 scavenger wing |
| `ras_02c` | own travel | 251 | 3 ammo | loads back | - |
| `ras_02d` | own travel | 236 | 2 ammo | loads back | 1 pickup, 1 slaver mask, 1 battle droid head, 3 ceiling turret parts, 1 SBD knee |
| `ras_02e` | **skipped** | 1500 | 4 ammo | loads back | 5 ceiling turret parts |
| `ras_03a` | own travel | 230 | 2 ammo | loads back | - |
| `ras_03b` | **skipped** | 1500 | 3 ammo, 1 teleport | loads back | - |
| `ras_03c` | own travel | 527 | 6 ammo, 5 teleport | loads back | 3 scavenger wings, 1 scavenger head |
| `ras_04a` | own travel | 875 | 6 ammo, 2 event, 6 kill | loads back | - |
| `ras_04b` | own travel | 1414 | 4 ammo, 3 event, 8 kill | loads back | 1 SBD shoulder, 1 SBD head |
| `ras_04c` | **skipped** | 1500 | 6 ammo | loads back | 1 SBD head |
| `ras_04d` | own travel | 407 | 5 ammo | loads back | - |
| `yyy_01briefing` | own travel | 49 | - | level ended first | - |
| `yyy_01b` | own travel | 168 | 1 ammo | loads back | - |
| `yyy_01c` | own travel | 140 | 2 ammo | loads back | 1 scavenger wing, 2 scavenger heads |
| `yyy_01d` | own travel | 244 | 2 ammo | loads back | - |
| `yyy_01e` | own travel | 341 | 5 ammo | loads back | - |
| `yyy_35a` | own travel | 166 | 2 ammo | loads back | - |
| `yyy_35b` | own travel | 443 | 3 ammo | loads back | - |
| `yyy_35c` | own travel | 759 | 9 ammo, 2 kill | loads back | - |
| `yyy_04a` | own travel | 48 | - | level ended first | 1 pickup |
| `yyy_04b` | own travel | 175 | 2 ammo | loads back | - |
| `yyy_04c` | own travel | 191 | 3 ammo | loads back | 2 pickups |
| `yyy_04e` | own travel | 124 | 2 ammo | loads back | - |
| `yyy_04f` | own travel | 712 | 9 ammo, 2 kill | loads back | 4 SBD pelvises, 1 SBD shoulder, 1 SBD hip, 2 loose props |
| `yyy_05a` | own travel | 117 | 1 ammo | loads back | 1 pickup |
| `yyy_05b` | own travel | 355 | 4 ammo | loads back | - |
| `yyy_05c` | own travel | 230 | 2 ammo | loads back | 1 SBD hip |
| `yyy_05d` | own travel | 451 | 7 ammo | loads back | 2 pickups |
| `yyy_05e` | own travel | 337 | 4 ammo | loads back | 2 pickups |
| `yyy_05f` | own travel | 342 | 5 ammo | loads back | - |
| `yyy_06a` | own travel | 945 | 11 ammo | loads back | - |
| `yyy_06b` | own travel | 677 | 10 ammo | loads back | 2 elite warrior knees, 1 elite warrior wing, 1 elite warrior pelvis, 1 elite warrior head |
| `yyy_06c` | own travel | 914 | 11 ammo, 1 kill | loads back | 2 SBD hips, 1 SBD elbow, 1 SBD head, 1 SBD pelvis, 3 battle droid heads, 1 battle droid arm, 1 SBD chest |
| `yyy07briefing` | own travel | 34 | - | none | - |
| `yyy_06d` | own travel | 1279 | 18 ammo, 1 teleport | loads back | - |
| `epilogue` | own travel | 88 | - | refused by the game | - |

## The eight skips

| Map | Why |
|---|---|
| `ras_01a` | A known limit of the autopilot: a stair without path nodes ([findings.md](findings.md#the-ras-maps-fourth-pass)) |
| `geo_01a` | The autopilot stayed in a fight at a squad marker, which has no time limit. Its rules are being worked on |
| `ras_03b`, `ras_04c` | Fights with turrets that the autopilot does not finish. Its rules are being worked on |
| `ras_02e` | The charge rule of #151, which this build does not have. The player stood without a goal for the last 1100 seconds |
| `geo_05a` | The way up is a lift, which #138 taught the autopilot to ride. This run got up to z 9050 and stood before `Trigger58`, to which no path leads |
| `geo_03a` | **Not explained.** The player stood by the jamming device, about 2570 units from `Trigger46`, with a path of nine nodes to it. The teleport fallback then put it into the trigger, and the scene that followed held it until the skip. The same in two other whole-campaign runs |
| `geo_04d` | **Not explained.** The player stopped at the door of the exit lift. The teleport fallback put it at `Trigger6`, from where it fell 587 units to the bottom of the lift's shaft, and the scene that followed never ended. The same in one other whole-campaign run |

`yyy_04f`, `yyy_06d`, `ras_01c` and `geo_05c` were skipped in an earlier run without #147, in which the autopilot stopped refilling its guns after the first maps. They end by themselves here.

## Saves

49 maps were saved and loaded back with the player in the same place (within 3 units) and the same health. None failed. Of the other seven:

- `pro` and `epilogue`: the game refuses the quick save there.
- The three briefings `geo_01briefing`, `ras_01briefing` and `yyy_01briefing`, and `yyy_04a`: saved, but the level ended before the load.
- `yyy07briefing`: over before the check.

## Memory

The process used 456 MB at the first sample and never more than 627 MB, which is also the last sample. On the main menu the game's own heap holds steady at 313 MB, measured in a separate run of 35 seconds.

A menu opened over a paused level keeps about 7 MB (the menu, its movie and its texture) until 128 destroyed actors are waiting or the next map loads. The rule is `ULevel::CleanupDestroyed`, which matches the PC's. Loading a map closed every old movie.

## Also seen

- **One Karma `SimError`,** on `yyy_05b`. #135, which guards against those, is not in this build.
- **One OpenAL error,** "Invalid Value" before `PlaySound`, on `pro` between 100 and 110 seconds. The log does not name the call that left it.
- **One death under god mode,** on `geo_05a` at 32641, 9366, -3112: health exactly 0 and no hit recorded. A mover that crushes a pawn does that, and god mode does not stop it. The log names no mover, so this is likely and not proven.
