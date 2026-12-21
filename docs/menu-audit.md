# Menus and settings: the pass of 2026-12-20

One pass over the PC menus and their settings on `main` after #48 (the frame effects at the screen's own size), driven
with scripted input and checked by looking at the frames and reading the ini files afterwards. It complements
[pc-menus.md](pc-menus.md), which says what each screen calls and where each setting is kept.

## How it was checked

- A run copy of the Steam data (`tools/make_port_ini.py --user-dir ..`), so every profile, save and setting went into
  the copy's own `GameData/Save` and nothing touched the user's folder or the game's.
- `SDL_VIDEO_DRIVER=offscreen` (the real GPU, no window, an offscreen desktop of 1024x768), `ALSOFT_DRIVERS=null`, or
  `wave` into a file where sound was measured, and `StartupFullscreen=False`, `CaptureMouse=False` in the copy's
  `Save/Aiwha.ini` so the pointer is where `CLICK` puts it.
- `AIWHA_EXEC_SEQ` with `CLICK x y`, `MOVE x y`, `KEY k`, `TYPE text`, `SHOT`, and `PLAYER <command>` for the viewport's
  commands (`SETRES`, `TOGGLEFULLSCREEN`, `GETCURRENTRES`). `AIWHA_DUMP_DIR` with a large `AIWHA_DUMP_EVERY`, so only
  the `SHOT`s are written. Every step was followed by a frame, and the frames were looked at; none is kept.
- Settings were read back by diffing `Save/Aiwha.ini` and the profile's `User.ini` before and after, and by starting
  again and looking at the screen.
- Sound was measured as the RMS of each second of the `wave` recording.

"Works" below means it was seen working that way; "not done" means this pass did not reach it.

## Start, profiles and the main menu

| Control | Done | Result |
|---|---|---|
| Start screen | Logo movies, then Enter on its one button | Works. A profile is asked for on every start, also when one exists |
| Select profile: NEW | Enter on it | Works: opens the name screen |
| Select profile: NEW | Clicked | Only focuses the row; Enter then opens it. The list's own behaviour, not judged against the PC |
| Edit profile name | `TYPE`, then OK clicked | Works: `Save/Profile_<name>/User.ini` is made and the main menu opens. A `KEY` press (not a typed character) adds nothing, as expected |
| Select profile: pick | Down, Enter | Works |
| Select profile: DELETE | | Not done |
| Main menu | Hover with `MOVE`, Up/Down, click | Works: hover and the arrows move the highlight, a click opens the item |

## Options: Game

Every row was stepped once with its right arrow by mouse, then the first two by keyboard (Right on the focused row,
Down, Left), then DONE.

| Control | Result |
|---|---|
| Mouse sensitivity | Works. The menu shows twice the ini value (6 is `MouseSensitivity=3`); 8 saved as 4 |
| Invert mouse | Works by click and by keyboard; saved as `bInvertLook` |
| Subtitles, helmet, prompt text | Work; saved as `bShowSubtitles`, `bVisor`, `bShowPromptText` |
| Difficulty | Works: MEDIUM to HARD saved `DifficultyDamageModifier=1.75`, `MeleeAimingHelp=0` |
| Auto pull maneuvers, tactical visor mode, tactical mode intensity | Work; saved as `bAutoPullManeuvers`, `VisorModeDefault`, `TacticalModeIntensity` (the menu's 3 is 0.3) |
| Persistence | Works: after a restart the screen shows every changed value |
| RESTORE DEFAULTS | Works: the defaults are shown and saved |
| Escape | Leaves the screen and saves, as DONE does |

Saving the profile writes the whole of each class's config into `User.ini` (every key name, the empty ones too, and
the controller settings), not only what changed. That is how `SaveConfig` works; it was not compared with a file the
PC wrote.

## Options: Sound

| Control | Result |
|---|---|
| Music volume | Works at once: stepped from 7 to 0, and the recording's level fell to silence within the second of the clicks. Saved as `MusicVolume=0` |
| Voices, sound effects volume | Work; saved. Not measured on their own |
| Sound quality | Works; `LowQualitySound=True` |
| 3D sound | Works; turning it off also turns EAX off and dims the EAX row; saved `Use3DSound=False`, `UseEAX=False` |
| EAX | Dimmed with 3D sound off, as the screen means it to be |
| Audio channels | Works; the right arrow on 32 goes round to 16; saved `Channels=16` |

## Options: Graphics

| Control | Result |
|---|---|
| Graphics quality | Shows CUSTOM as soon as another row changes. The presets themselves were not stepped in this pass |
| Brightness | Works; 3 to 5 saved `Gamma=1.5` |
| Texture quality | Works; HIGHEST stepped right goes round to LOWEST; the five `TextureDetail*` keys saved |
| Character detail | Works; `DropLODBy` saved |
| Bump mapping, blur, bloom, projectors, squad shadows | Work and save. Projectors off dims squad shadows |
| VSync | Works; turning it on makes FSAA selectable, as the PC's screen does; `UseVSync` saved |
| FSAA | Works at once: the log shows the frame drawn with 2 samples after the click. `FSAA=2` is saved by DONE |
| Video resolution, APPLY, YES | Works: the view becomes 1152x864 and the size is saved |
| APPLY, NO | Works: back to 1024x768 |
| APPLY, the countdown runs out | Works: back to 1024x768 |
| DONE with a new size not applied | Works: DONE applies it and asks with the same countdown |
| A wide size (`PLAYER SETRES 1280x720w`, `1920x1080w`) | Draws at that size, and is right since the fault below was fixed. The offscreen desktop is 4:3, so the list itself offers no wide size here |
| Full screen (`PLAYER TOGGLEFULLSCREEN`) | Works: full screen is the desktop's 1024x768, and toggling back returns to 1920x1080 in a window |
| SET RECOMMENDED | Not done |

## Options: Controls

| Control | Result |
|---|---|
| Bind (MOVE FORWARD, a new key K, ACCEPT) | Works: the action's keys become K alone; saved |
| A key bound elsewhere (MOVE BACKWARD to F, which USE had) | Works: F moves, and USE shows `???` in red; saved |
| CANCEL after pressing a key | Works: nothing changes |
| Escape in the reassign screen | Works: nothing changes |
| CLEAR, CANCEL with the mouse while it waits for a key | The click is taken as the new key (L MOUSE), as the screen asks for any button. The buttons are clicked after a key has been taken. Script behaviour, not judged against the PC |
| NEXT SET | Works: the second page and back |
| Persistence | Works: after a restart the bindings are those saved |
| RESTORE DEFAULTS | Works: every default binding is back and saved |

The key names show in mixed case (`PageDown`, `Shift`) beside upper case ones (`L MOUSE`); that is the game's own
names and font, not judged.

## Extras

| Control | Result |
|---|---|
| The two movies offered | Work: each opens through FFmpeg with sound (`PortMovie: ... with sound`), shows its frames, and Escape or Enter stops it and returns to the screen |
| The three locked items | Dimmed, as a profile with no campaign finished should have them |
| VIEW CREDITS | Works: the credits scroll; Escape returns |
| BACK | Works |

## Multiplayer

| Control | Result |
|---|---|
| CONNECT TO IP | Typing works. The first Enter moves the focus from the address box to OK, the second presses it (`Browse: 127.0.0.1/...`). That is the PC's behaviour, not a fault: the screen gives its address box no select handler, and the edit box's Enter (`AMenuBase::HandleInputKeyRaw(FMenuEditBox*)`, `xinterface.dll` `1070fd50`, reviewed as the same as the port's code in the PC ledger) then moves the focus on |
| The other multiplayer screens | Not done in this pass; [pc-menus.md](pc-menus.md) lists what was walked with #26 and #42 |

## In a level: the pause menu

Started on `GEO_01A.ctm` with the profile loaded (`PROFILE LOAD DEVICE=0 NAME=<name>`).

| Control | Result |
|---|---|
| Escape opens the pause menu | Works |
| QUICK SAVE | Works: `Save/<profile>_QuickSave` written; the map's own autosave is there too |
| QUICK LOAD | Appears once a quick save exists (the entries below it move down one). Works: the quick save loads, and the map's briefing screen shows again |
| SAVE GAME, LOAD GAME lists, delete, overwrite | Not done in this pass (PR #15 checked them) |
| RESTART LEVEL, END MISSION, QUIT PROGRAM | Not done |
| Options with a level loaded (a size or texture change, a rebind) | Not done |

Closing the pause menu with Escape logs `Accessed None: CurMenu` from `Console.Menuing.KeyEvent`, as
[pc-menus.md](pc-menus.md) already notes for the multiplayer pause menu.

## Faults

1. **The menus at a wide size came apart** (engine, the 2D layout of `UCanvas::Update` in
   `src/Engine/Src/UnCanvas.cpp`; fixed since). Steps: in the menus, `PLAYER SETRES 1280x720w` (or `1920x1080w`), open
   OPTIONS. The main menu still looks right, but on the option screens the pieces of one widget land in different
   places: the tabs' highlight bars start to the right of their labels (the first letter of GAME sits outside its
   bar), the panel's fill shows darker vertical bands near both sides and a band outside its right edge, and the value
   boxes stand away from their arrows. At 640x480 and 1024x768 (4:3) every screen is right. The fault was older than
   #48: the port moved touching pieces of 2D in blocks, which suited the HUD but not a screen whose panels and tabs
   all touch. The menus now stretch over the whole view, as the PC's do ([pc-menus.md](pc-menus.md), "On a wide
   screen").

No fault in the port's own code (`src/Port`) was found in what this pass reached.

## Changed with this pass

- An `AIWHA_EXEC_SEQ` item that nobody answers now logs a warning (`ExecSeq: the engine did not answer ...`), and a
  `PLAYER` item the viewport does not answer logs one too. Before, a viewport command given without `PLAYER`, such as
  `SETRES` or `AA`, did nothing without a word. The README's development part says so, and that the sequence's times
  are real seconds where `AIWHA_AUTOTEST` counts game seconds.

## Not done

New campaigns at each difficulty, the load and save menus with several saves, deleting a profile, RESTART LEVEL, END
MISSION and back in, options changed with a level loaded, SET RECOMMENDED and the quality presets, the multiplayer
option screens (player name, customize, host settings), and full screen in a hidden compositor. A next pass can start
from the method above.
