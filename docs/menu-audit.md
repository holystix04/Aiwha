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

## Second pass

The same method, on `main` at `d91cc0b` (#47, before #46: the render device's `Flush` still keeps the textures it
has uploaded). Up to three runs went at once, each from its own run copy with its own user folder.

### New campaigns and difficulty

NEW GAME asks for no difficulty: it starts PRO at once with the one set in Options › Game. `STATE` now logs the
difficulty in force on the player (`DifficultyDamageModifier`, `MeleeAimingHelp`).

| Difficulty set | In force in PRO after NEW GAME |
|---|---|
| EASY (left once from MEDIUM) | damage modifier 0.25 |
| MEDIUM (the default) | 1.0 |
| HARD (right once) | 1.75 |
| Right again from HARD | goes round to EASY, 0.25 |

`MeleeAimingHelp` is a byte, and was 0 at every level. The game's ini gives it as 0.75, which a byte reads as 0; that
is the game's data, the same on the PC.

### Saves

| Control | Result |
|---|---|
| SAVE GAME: NEW | Works: each press writes a new save named after the campaign and a number, listed with its date |
| SAVE GAME: Enter on the autosave | Refused with a warning box, as the screen means it to be |
| SAVE GAME: OVERWRITE | Asks first (NO focused); YES rewrites that save, and its date changes |
| SAVE GAME: DELETE | Asks first; YES removes that save's folder and nothing else |
| LOAD GAME (main menu): DELETE | The same |
| LOAD GAME: pick a row by mouse, SELECT | Works: that save loads, and `STATE` reads the player back where it was saved |
| LOAD GAME: Up and Down | Works, as the PC's script does; what this row first saw was the pointer resting over the first row. See the third pass |
| Dates in the lists | The save file's time. A copy made without keeping times shows the copy's time |

### Profiles

| Control | Result |
|---|---|
| DELETE on the active profile | Refused with a warning box |
| DELETE on another profile, YES | Works: `Save/Profile_<name>` goes; nothing else in the user folder changes (the other profile and its saves stay) |
| `PROFILE NEW` | Makes the new profile the active one, so the profile screen's pick has to come after it |

### In a level

| Control | Result |
|---|---|
| RESTART LEVEL, YES | Works: the map loads again (`?restart`), the player at the start |
| END MISSION, YES | Works: back to the main menu; LOAD GAME and a save put the player back in the map |
| QUIT PROGRAM, YES | Works: the game exits with status 0 |
| QUIT (main menu) | Asks first: NO stays, YES exits with status 0 |
| Pause menu layout | Its entries move down when the map shows a heading at the top of the screen, as well as when QUICK LOAD is added |
| Options › Graphics: resolution | Works as in the menus: APPLY, YES; the view becomes 1152x864 and is saved |
| Options › Graphics: texture quality | With a level loaded the change shows APPLY, and DONE asks with the countdown; YES saves every `TextureDetail*` key (HIGHEST to MEDIUM saved `Normal`), and the countdown running out puts the old level back. Whether the textures shown change was not judged on this build (before #46) |
| Options › Controls: rebind | Takes effect at once: `PLAYER KEYBINDING K` answers MoveForward and `KEYBINDING W` nothing, right after DONE |
| Options › Sound: music volume | Steps to 0 and saves, as in the menus |

### SET RECOMMENDED and the presets

Graphics quality stepped left from HIGHEST shows HIGH, MEDIUM, LOW and LOWEST, and stops at LOWEST. The values each
shows (size, texture detail, character detail, bloom, blur, projectors, squad shadows) are those of the
`GraphicsQuality*` section of that name in `Aiwha.ini`, which the menu's script copies; changing any row after shows
CUSTOM. SET RECOMMENDED puts back the section `[VideoSettings] DefaultConfig` names (`GraphicsQualityHighest` in the
port), size included, and DONE then asks with the countdown.

Saving the graphics screen also writes `Gamma=1.1` when it was 1.0. The screen shows brightness as the normalized gamma
in tenths, rounded, and writes that back; both natives (`GetNormalizedGamma` `103ec6f0`, `SetNormalizedGamma`
`103ec7b0`, `engine.dll`) are reviewed as the same as the PC's, so the PC did the same.

### Multiplayer screens

| Screen | Result |
|---|---|
| MULTIPLAYER | LAN, INTERNET, CONNECT TO IP, CUSTOMIZE, PROFILES and BACK draw and open |
| LAN | CREATE LAN GAME and JOIN LAN GAME draw |
| CREATE LAN GAME (the map list) | The game type, the server name box (typed into), the available and selected map lists, ADD ALL and CLEAR ALL by keyboard, and BACK, SETTINGS and BEGIN draw and take focus |
| SETTINGS (the host options) | Time limit, score limit, max players (goes round from 8 to 2), game speed, respawn delay and the dedicated server option step by keyboard; CANCEL, RESTORE INITIAL and DONE draw. BEGIN and the dedicated server were driven with #26 and #42 |
| CUSTOMIZE | Each part steps and the model shown changes (a skin step changed it at once); APPLY and BACK draw |
| Player name and team | The player's name is the profile's (`Name=` in the travel URL); the team is picked in the match's own team menu, which `teamhost` and `teamclient` drive (#26) |

### Full screen

| Control | Result |
|---|---|
| Alt+Enter | Works: from an 800x600 window to full screen at the desktop's size, and back to 800x600 (`EndFullscreen`), on the offscreen driver |
| Start full screen, first run | Works: an empty user folder on a 3840x2160 desktop starts full screen at 3840x2160 (the port's first run takes the desktop's size) |
| `PLAYER SETRES 1024x768x32f` | Works: the frame becomes 1024x768 and is shown in the middle of the 16:9 screen with black bars at the sides; the size is saved |
| Alt+Enter both ways | Works, as a real key press: full screen at 1920x1080 or 1024x768 to a 1280x720 window and back, at the full screen size each time; in a window the menu's list is the window's, full screen the full screen one |
| Video resolution full screen, APPLY, YES | Works: from 1024x768 to 1280x720, which then fills the 16:9 screen; saved |
| Video resolution full screen, the countdown runs out | Works: 1152x864 is shown with bars, then the view goes back to 1280x720, and 1280x720 stays saved |
| Movies, main menu, Options, a briefing and a map (`GEO_01A`) | Right at 1920x1080 and at 1024x768 full screen on the 3840x2160 desktop: the 16:9 size fills the screen, the 4:3 size has bars at the sides, nothing is stretched |
| The pointer in a window, over bars | Works: the window fills the screen (sway tiles it), and a click on Blur's right arrow and Bloom's left arrow changes them, with the frame at 1920x1080 (scaled by 2) and at 1024x768 (scaled by 2.8125, with bars of 480 pixels) |

The hidden compositor is sway with its headless backend and one 3840x2160 output, in its own runtime folder, with
`SDL_VIDEO_DRIVER=wayland`; `grim` takes its screen. Keys were sent with `wtype` (it must wait a moment after starting,
or the game has no keyboard yet when the key comes, and Alt must be pressed as a key, `-P Alt_L`), and the pointer with
a small client of the wlr virtual pointer protocol. sway sends no motion from such a pointer to a window that has
locked the pointer, so full screen, where the game holds the mouse, the menus were driven by keys: Up from the first
row goes round to DONE, which applies a new size.

`AIWHA_KEY_SEQ` now gives the keys it presses the Alt modifier while a scripted `0x12` is held, so
`0x12@37-38.5,0x0d@37.5-37.8` is Alt+Enter; before, a scripted Enter never carried Alt.

## Third pass: the bindings in play, the lists' keys, texture detail and melee help

On `main` after #53 and #54, on `geo_03a.ctm?Name=Audit` with the profile loaded, from about 60 s in (the player is
free once the opening scene ends). `AIWHA_EXEC_SEQ` gained `HOLD`, `RELEASE` and `LOOK` for this (see the README), and
`STATE` logs the pitch, the weapon, crouching, the field of view and the pawns player controllers hold.

### A held key moves the player

It does. W held for three seconds, from `AIWHA_KEY_SEQ` or `HOLD`, moved the player about 480 units on `geo_03a`. The
held W that did nothing before was pressed on `GEO_01A` during its opening ride, when the player has no control.

### Every default binding

The bindings are the PC's `System/user.ini`, section `[Engine.Input]`. A new profile's `User.ini` only overlays that
file, and it binds no key of its own. "Seen" comes from `STATE` (position, yaw and pitch in engine units, the weapon,
ammunition, field of view), from the log, or from a frame.

| Key | Command in `user.ini` | Pressed | Seen |
|---|---|---|---|
| W, Up | `MoveForward` | held 3 s | about 480 units forward |
| S, Down | `MoveBackward` | held | backward |
| A, Left / D, Right | `StrafeLeft` / `StrafeRight` | held | sideways |
| Shift | `Walking` | held with W for 1 s | about 176 units, against about 420 without it |
| Space | `Jump` | pressed | up about 91 units, then down |
| C | `Duck` | held | crouched while held (lower view), up on release |
| PageUp / PageDown | `TurnRight` / `TurnLeft` | held | yaw turns |
| Insert / Delete | `LookUp` / `LookDown` | held | pitch changes |
| Home / End | `CenterView \| ACTOR ALIGN SNAPTOFLOOR ...` | pressed | pitch back to 0 |
| Mouse X / Y | `Axis aMouseX` / `aMouseY` | `LOOK 200 0`, `LOOK 0 -150` | yaw turned about 18,100; the view pitched up |
| (mouse, inverted) | `InvertLook` typed, then `LOOK 0 -100` | | pitched down by 9,066, as much as it pitched up before |
| (mouse, sensitivity) | `SetSensitivity 9` typed (default 3), then `LOOK 100 0` | | turned 27,197, three times the 9,066 at 3 |
| 1, NumPad1 | `SwitchWeapon 4` | pressed | DC15s in hand |
| 2, NumPad2 | `SwitchWeapon 1` | pressed | DC17m back in hand |
| 3, 4, 5 | `SwitchWeapon 2`, `3`, `5` | pressed | no change: those groups are empty this early in the level (NumPad3 to 5 not pressed) |
| Wheel up / down, Slash | `NextWeapon` / `PrevWeapon` | turned, pressed | the weapon changes |
| Tab | `ToggleWeapon` | pressed | no change. In a lone game the PC's script switches to group 5, or from 5 back to 1, and group 5 is empty here |
| Left mouse | `Fire \| onrelease StopFire` | held | the ammunition count drops (300 to 292) |
| R | `ForceReload` | pressed | the reload is played |
| E | `AltFire` | pressed | the melee strike is played |
| Right mouse | `ThrowGrenade` | held 0.3 s, and 1 s | a thermal detonator thrown each time (2 to 1); the log has the enemy it killed and the squad it hurt |
| Q | `SwitchGrenade 6` | pressed | the grenade shown on the HUD changes |
| Z, middle mouse | `fov 0` | pressed twice | field of view 85, 50, 85 |
| X | `ToggleHeadlamp` | pressed twice | low-light vision on, then off |
| F, Enter | `Use \| onrelease StopUse` | pressed with nothing to use in reach | no change; not tried on a door or a panel |
| F1 | `SetStanceOffensive` | pressed | the hand signal, and the voice line `D38_SearchAndDestroy` |
| F2 | `SetStanceDefensive` | pressed | `D38_FormUp` |
| F3 | `SquadEngage` | pressed | the hand signal, `D38_SecurePosition` |
| F4 | `CancelAllMarkers` | pressed | the hand signal, no voice line: the squad's `CancelAllMarkers` (ctgame `10002a90`, reviewed same) calls out only when a member holds a marker, and none did |
| F5 | `QuickSave` | pressed | `Audit_QuickSave` written |
| F9 | `QuickLoad` | pressed | the quick save loaded, the player where it was saved (see below) |
| Ctrl | `ShowGameStats` | pressed | no visible change. In a lone game the PC's script only flips the HUD's current-objective flag (`ToggleCurrentObjective`) |
| Backslash, Equals, Minus | `ChangeHud`, `GrowHUD`, `ShrinkHUD` | pressed | no change. The PC's scripts have no command of these names, so the PC does nothing either |
| LeftBracket / RightBracket | `InventoryPrevious` / `InventoryNext` | pressed | no visible change: they select a powerup, and there is none to select |
| V | `SpeechMenuToggle` | pressed twice | no menu; the script logs that the player has no voice type, its own way out in a lone game |
| T / Y | `Talk` / `TeamTalk` | pressed | nothing: the PC's console script opens a chat line only in a network game |
| F7 | `SwitchTeam` | pressed | no change in a lone game |
| F8 | `ToggleSpectatorMode` | pressed twice | no change in a lone game |
| PrintScrn | `shot` | pressed | `ScreenShots/Shot00000.png` written beside the copy's `System` folder |
| ~ | the console key | pressed, then Escape | the console opened over the top half, and closed |
| Escape, Pause | `ShowMenu` | pressed, then Escape | the pause menu opened, and closed. Closing it with Escape logs a script warning, `Console.Menuing.KeyEvent` reading a menu that is gone (not compared with the PC) |

A quick load gives the player back. The engine script's `GameInfo.Login` hands a loaded save's player controller back
only when the pawn's `OwnerName` is the `Name=` in the URL. A map started from the command line without `?Name=` is
owned by "Player", so a quick load as "Audit" got a fresh player at the start. With `?Name=Audit`, as the menus start
the campaign, the player came back where it was saved, with the same yaw and health.

### The lists' Up and Down

| List | Result |
|---|---|
| LOAD GAME | Works. With AutoSave, `Geonosis_0` and `Geonosis_1` listed, Down three times, then Up, then Enter loaded `Geonosis_0`. The PC's `CTLoadGameMenu` takes its PC path (`IsOnConsole`, core `10137300`, is 0 on the PC). With nothing selected, Down focuses the first row; it moves from the row drawn as focused; from the last row it goes to SELECT. The first pass saw no movement because the pointer was resting over the first row, which keeps the focus there |
| SAVE GAME | The same script and natives as LOAD GAME |
| Profiles | Works: Down moves through the profiles |
| Multiplayer: servers, maps | `MenuLanGames`, the GameSpy browsers, `MenuCreateGame` and `MenuSelectMaps` have no Up or Down of their own (the browsers' key handler takes R, J, F and S only), so the keys reach the scroll area's native (`xinterface.dll` `10710530`) and the native focus walk, all reviewed same. The map lists moved by keyboard in the second pass; the server list was not run, as it needs a server |

The new profile's name screen: Enter after typing the name. The name box has no select handler of its own. The edit
box's native (`1070fd50`, same) moves the focus down with `FocusOnNextWidget` (`1070e190`, `1070f260`, same). BACK
and OK sit mirror-placed below the box, equally far from it, so the nearest one is a tie and rounding picks it. At
1024x768 the first Enter lands on OK and the second makes the profile. At 1280x720 it lands on BACK, and a second Enter
leaves without making one. The PC runs the same widget walk on the same coordinates, so this is not a difference in
the port.

### Texture detail in a level

Changed from HIGH to LOWEST in the pause menu's Options › Graphics, then DONE, which asks, and YES. All five
`TextureDetail*` keys were saved as `Lower`. The textures did not change at once: frames of the same still view before
the change and after YES match, and a sharpness measure (the spread of a Laplacian over the same crop) read 0.0402
both times. After the same map was opened again they were plainly softer, and the measure read 0.0266. So on the port
a texture change shows at the next map.

In the PC's `CTGraphicsOptionsPCMenu`, texture quality is an option that is applied (it shows APPLY). It is not one of
the two options (4 and 8) that raise the notice saying the game must be restarted for the change to take effect. So
the menu presents it as taking effect when applied. The change goes through `SetTextureDetail` (engine `103edfb0`,
reviewed same), which only stores the new levels on the client, and nothing in the menu's scripts asks the renderer
to drop its textures. Whether the PC's Direct3D device reloads its textures at once on its own was not checked.

### Melee aiming help

`MeleeAimingHelp` is a config byte on the player in the PC's Engine package, and the game's ini gives `0.75`. A byte
property reads its text with `UByteProperty::ImportText` (core `10167da0`, reviewed same), which takes the leading
digits as a whole number, so `0.75` becomes 0. The PC reads 0 at every difficulty too.

## Not done

A click with a real pointer full screen (see "Full screen": the compositor used gives no motion to a locked
pointer), and the multiplayer screens' BEGIN and dedicated server again (driven with #26 and #42). Use on a door or a
panel. The server list's keys with a server listed.
