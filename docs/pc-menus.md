# The PC menus and settings

What each single-player screen of the PC version does, where its settings are kept, and what the port does with
them. The screens are script classes in `XInterfaceCTMenus.u` and `XInterfaceCommon.u`. Their controls call natives of
`PlayerController` and the audio subsystem, or console commands that the client and viewport answer. On the PC those
were `windrv.dll` (`UWindowsClient`, `UWindowsViewport`), `d3ddrv.dll` (`UD3DRenderDevice`) and `alaudio.dll`
(`UALAudioSubsystem`). In the port they are `UPortClient`, `UPortViewport` and `UPortRenderDevice` in
`src/Port/Common`, and `src/Port/OpenAL/ALAudio.cpp`.

"Checked" below means the screen was opened in the running port, its controls were clicked or pressed with the
`AIWHA_EXEC_SEQ` aids (`CLICK x y`, `KEY k`, `SHOT`), the frames were looked at, and the ini files were read
afterwards. "Restart" means the game was started again and showed the value it saved.

[menu-audit.md](menu-audit.md) is a later pass over every screen and option, with what it found and what it did not reach.

## Where settings are kept

| Kept in | What |
|---|---|
| `Save/Aiwha.ini`, `[PortDrv.PortClient]` (the PC's `[WinDrv.WindowsClient]`) | Window and full screen sizes, `StartupFullscreen`, `Gamma`, texture detail, character detail (`DropLODBy`), shadows, bump mapping, blur, bloom, projectors |
| `Save/Aiwha.ini`, `[PortDrv.PortRenderDevice]` (the PC's `[D3DDrv.D3DRenderDevice]`) | `UseVSync`, the FSAA level |
| `Save/Aiwha.ini`, `[PortDrv.ALAudioSubsystem]` (the PC's `[ALAudio.ALAudioSubsystem]`) | Volumes, `LowQualitySound`, `Use3DSound`, `UseEAX`, `SelectedEAXVersion`, `Channels` |
| `Save/Aiwha.ini`, `[VideoSettings]` | `VideoCard` (the first run's marker) and `DefaultConfig` (the section SET RECOMMENDED uses) |
| `Save/Profile_<name>/User.ini` | Key bindings, mouse sensitivity and inversion, subtitles, prompt text, difficulty, visor and tactical settings, helmet |

The game settings live in the profile, so they are only saved once a profile is loaded, as on the PC.

## First run

The PC exe's `SetInitialConfiguration` (`109040b0`) ran before the engine started. When `[VideoSettings] VideoCard`
did not name the card in the machine, it measured the card's memory and speed, picked one of the
`GraphicsQualityLowest` to `GraphicsQualityHighest` sections, copied its values into the client's section, and kept the
section's name in `DefaultConfig`. A section named after the card, if it had `BloomQuality`, came first.

So the PC never chose a size from the display. The game's `System.ini` has 800x600 for the window and full screen,
`StartupFullscreen=True`, `VideoCard=NotSet` and `DefaultConfig=Generic_64MB` (a section it does not have). The quality
sections have 640x480 (`Lowest`, `Low`, and the two Intel 915G sections), 800x600 (`Medium`, `High`) or 1024x768
(`Highest`, and `Ven1002_Card4A49`, an ATI card). The first start was therefore full screen at 640x480 to 1024x768, by the
card's memory and speed, with the display's mode changed to it. SET RECOMMENDED copies the same section again.

The port does the same in `PortSetInitialConfiguration` (`src/Port/Common/PortVideo.cpp`), with the card named
`Aiwha`: every card that runs OpenGL 4.5 is far past what the highest section needs, so it takes
`GraphicsQualityHighest`, and there is no card test. The full screen size is the desktop's instead of the section's
1024x768, and so is the window's when the section's does not fit on the desktop. Checked: an empty user folder starts
with the highest settings at the desktop size, the graphics menu shows them, and a second start leaves them alone.

## On a wide screen

The PC lays its menus out over the whole view: `UCanvas::Update` (`engine.dll` `103e5500`) gives the canvas the
viewport's size, and `AMenuBase::DrawMenu` (`xinterface.dll` `1070af50`) places every widget in shares of it. So on a
16:9 screen the pictures, the boxes and the text are all a third wider than at 4:3, and nothing moves against its
neighbours. Past 2 to 1 `DrawMenu` stops widening the text and the pictures drawn at their own size, such as the main
menu's logo, while the boxes and backgrounds go on (looked at in 2560x1080). The port does the same
(`UCanvas::PortWholeView`, around each place the engine draws a menu), and the pointer's place on the screen is its
place in the menu. Only the HUD differs from the PC on a wide screen: it keeps its 4:3 shapes, with its parts moved to
the edges or the centre (`FCanvasUtil`'s `Port` functions).

Checked at 1280x720, 1920x1080, 1024x768 and 1280x1024: the start, profile and name screens, the main menu, the four
option screens reached by clicks, the quit question, a briefing, a movie, and the HUD and pause menu in `geo_01a`.

## Screens

### Start and main menu

- `CTStartPCMenu`: plays the logo movies, then goes to `CTMenuMain`.
- `CTMenuMain`: CAMPAIGN (`CTCampaignMenu`), LOAD GAME (`CTLoadGameMenu`), OPTIONS (`CTGameOptionsPCMenu`),
  MULTIPLAYER (`CTMultiplayerPCMenu`), EXTRAS (`CTExtrasMenu`), PROFILE (`XInterfaceCommon.MenuSelectProfile`), and QUIT,
  which asks with `XInterface.MenuQuestionYesNo` and then runs `exit`.
- `CTCampaignMenu`: lists the campaigns and missions the profile has reached (`HasReachedLevel`), sets the progress
  (`SetLevelProgress`), and starts one with `open <map>` (`open PRO` for a new campaign). Checked: draws.
- `CTExtrasMenu`: plays the extra movies (`PlayMovie`), and opens `CTCreditsMenu`. The items a profile has not earned
  are dimmed. Checked: draws.
- `CTCreditsMenu`: scrolls the credits over music, BACK leaves. Checked: draws and scrolls.

### Options

The four option screens share the GAME, SOUND, GRAPHICS and CONTROLS tabs and DONE, and reach each other with
`GotoMenuClass`.

**Game** (`CTGameOptionsPCMenu`). Saved with `SaveConfig` and `SavePlayerInputConfig` into the profile's `User.ini`.
RESTORE DEFAULTS sets the screen's own defaults.

| Control | Calls | Port |
|---|---|---|
| Mouse sensitivity | `SetMouseSensitivity` | Checked, saved |
| Invert mouse | `SetInvertLook` | Checked, saved |
| Subtitles | the HUD's `bShowSubtitles` | Checked, saved |
| Helmet | the player's `bVisor` | Checked, saved |
| Prompt text | the HUD's `bShowPromptText` | Checked, saved |
| Difficulty | `SetDifficultyLevel` (`DifficultyDamageModifier`, `MeleeAimingHelp`) | Checked, saved |
| Auto pull maneuvers | `bAutoPullManeuvers` | Checked, saved |
| Tactical visor mode | `SetVisorModeDefault` | Checked, saved |
| Tactical mode intensity | `TacticalModeIntensity`, `PassOnTacticalIntensity` | Checked, saved |

**Sound** (`CTSoundOptionsPCMenu`). Saved with `SaveAudioConfig`. RESTORE DEFAULTS sets the volumes and sound quality
back, and leaves the options that need a restart.

| Control | Calls | Port |
|---|---|---|
| Voices, sound effects, music volume | `SetVoiceVolume`, `SetSoundVolume`, `SetMusicVolume` | Checked, saved, heard at once |
| Sound quality | `SetUseLowQualitySound` | Checked, saved |
| 3D sound | `SetUse3DSound` (restart) | Checked, saved. On the PC this chose OpenAL's `DirectSound3D` device over `DirectSound`. OpenAL Soft has one device, so it changes nothing |
| EAX | `SetUseEAX`, `SetUseEAXVersion` (restart), offered up to `GetMaxCapsSupportedEAXVersion` | Checked, saved. The port gives EAX's reverb through OpenAL's effects extension |
| Audio channels | `SetNumAudioChannels` (restart) | Checked, saved, restart opens that many sources |

**Graphics** (`CTGraphicsOptionsPCMenu`). Most options apply at once and are saved with `SaveClientConfig` and
`SaveRenderDeviceConfig`. A new size shows APPLY, which sets the client's sizes, runs `setres <W>x<H>`, and opens
`CTAcceptSettingsTimedMenu`: YES keeps the size, NO or the end of its countdown goes back. SET RECOMMENDED copies the
`DefaultConfig` section's values. The quality preset copies one of the `GraphicsQuality...` sections.

| Control | Calls | PC (`d3ddrv.dll`) | Port |
|---|---|---|---|
| Graphics quality | `UsePreset`, from the five sections | | Checked |
| Brightness | `SetNormalizedGamma` (`Gamma`) | A display gamma ramp of 256 steps, `(i / 255) ^ (1 / Gamma)` (`UpdateGamma`, `10016ac0`) | Checked: the same curve applied to the finished frame when it is shown, and to frame dumps. The display's own ramp is left alone. `Brightness` and `Contrast` in the client's section are not read by either |
| Video resolution | `SetWindowedViewport`, `SetFullscreenViewport`, then APPLY | A fixed list from 640x480 to 1600x1200, in the menu's defaults (`Options[2]`), all 4:3 or 5:4. APPLY sets both sizes and runs `setres WxH` in the mode the game is in; full screen, d3ddrv changed the display's mode to it | Checked: apply, YES, NO and the countdown, in a window and full screen. The list keeps the PC's sizes and adds, in order of area, in a window the desktop's size, the wide sizes that fit it and the current sizes; full screen the desktop's size, the usual smaller sizes of its shape and the full screen size. It is made again when the mode or the sizes change, so the menu shows the list of the mode it opens in |
| Texture quality | `SetTextureDetail` (restart) | | Saved. Takes effect on the next start, as on the PC |
| Character detail | `SetCharacterLODLevel` (`DropLODBy`) | | Applied by the engine |
| Bump mapping quality | `SetBumpmappingQuality` | | Applied by the engine |
| Blur effects | `EnableBlur` | | Checked, applied |
| Bloom effects | `SetBloomQuality` | | Checked, applied |
| Projectors, squad shadows | `EnableProjectors`, `EnableShadows` | | Applied by the engine |
| VSync | `EnableVSync` (`UseVSync`) | Only in full screen. A window always waited for the display | Checked, saved. Applied in a window as well |
| FSAA | `SetFSAALevel`, offered when `SupportsFSAALevel` says so and VSync is on | Multisampling, in full screen only | Multisampling with the levels the graphics driver takes (often 2X, 4X and 8X), in a window as well. Takes effect at the next frame |

**Controls** (`CTControlsOptionsPCMenu`, `CTMapKeyMenu`). Two pages of actions (NEXT SET). Clicking an action opens
`CTMapKeyMenu`, which takes the next key or button (Esc, Pause, Tab and the console key cannot be bound), and ACCEPT
binds it with `ChangeKeyBinding`. A key already bound to another action moves, and that action shows `???` in red.
CLEAR unbinds, CANCEL leaves it. RESTORE DEFAULTS runs `UseControllerConfig DefaultCtrl.ini`. Saved with
`SaveInputConfig` into the profile's `User.ini`. Checked: binding, moving a bound key, restore defaults, and the
bindings after a restart.

### Pause and in-game

- `CTPausePCMenu`: QUICK SAVE (`QuickSave`), RESUME GAME, RESTART LEVEL, SAVE GAME (`CTSaveGameMenu`), LOAD GAME
  (`CTLoadGameMenu`), OPTIONS (`CTGameOptionsPCMenu`), END MISSION and QUIT PROGRAM. Restart, end mission and quit ask
  with `MenuQuestionYesNo` first, then run `restartlevel`, `ExitLevel` or `exit`. Checked: draws.
- `CTLoadGameMenu`, `CTSaveGameMenu`: the profile's saves, with BACK, DELETE, SELECT, NEW and OVERWRITE
  (`LoadGame`, `SaveGame <name>`, `DeleteSaveGame`). Checked: draw. Their working was checked with PR #15.
- `CTIncapLoadConfirmMenu`: asks before `LoadMostRecent` when the player is down. Checked: draws.
- `CTSavingMenu`, `CTSavingSettingsMenu`: shown while saving. Checked: `CTSavingSettingsMenu` draws.
- `CTMissingContentMenu`: says a package a server uses is missing. Checked: draws.

### Profiles and boxes

- `XInterfaceCommon.MenuSelectProfile`, `MenuPCNewProfileName`, `MenuProfileWarning`: pick, make and delete profiles
  through the `PROFILE` console commands (`LIST`, `NEW`, `LOAD`, `DELETE`, ...). Checked with PR #15.
- `XInterface.MenuQuestionYesNo`, `XInterfaceCommon.MenuWarning`, `MenuLowStorage`, `MenuMessageBox`: the yes or no
  and warning boxes the other screens open.

## Viewport commands

The PC's windows viewport (`UWindowsViewport::Exec`, `11105ec0`) answers these after the base viewport's own. The
port's viewport answers the same ones.

| Command | What |
|---|---|
| `GETSYSTEMLANGUAGE` | The user's language as two letters |
| `ENDFULLSCREEN`, `TOGGLEFULLSCREEN` | Leave full screen, or switch (Alt+Enter runs the second) |
| `TOGGLEIME` | Nothing in the port |
| `GETCURRENTRES`, `GETCURRENTCOLORDEPTH` | The view's size as `WxH`, and its colour depth |
| `SETRES`, `TEMPSETRES` | `WxH`, then an optional depth after a second `x`, and after it `w` for a window or `f` for full screen. `SETRES` keeps the size as the client's, `TEMPSETRES` does not |
| `SETMOUSE x y` | Put the pointer on a widget |

Full screen in the port is a borderless window over the desktop, not a change of the display's mode. The game draws
at the full screen size into its own frame, and the frame is scaled to the screen with its shape kept, filtered
linearly, with black bars where the shapes differ: a 4:3 size on a 16:9 desktop has bars at the sides. The view, the
frame effects' targets, the camera's wide view and the 2D layout follow the size drawn, and a screenshot is that size.
In a window the pointer is mapped through the same scale and bars; full screen the menus draw their own pointer and
move it by the mouse's motion, as the PC's did, but at the desktop pointer's speed
(see [Mouse](pc-audio-input.md#mouse)). The game starts full screen when the client's `StartupFullscreen` is
set (it is, in the game's ini) and `-windowed` is not given.

## Multiplayer screens

Walked in the port with scripted input on loopback; each of these opens and draws.

- `CTMultiplayerPCMenu`: LAN and INTERNET (`XInterfaceGamespy.GameSpyCreateJoinLAN`, `GameSpyCreateJoinInternet`),
  CONNECT TO IP (`XInterfaceCommon.MenuPCConnectToIP`, which runs `open <address>`), CUSTOMIZE
  (`XInterfaceMP.MenuCustomizeCharacter`) and PROFILES.
- The server browsers send `GAMESPY` commands to the client: `BEGIN_LAN_QUERY`, `BEGIN_INTERNET_QUERY`,
  `SET_QUERY_FILTER_STRING`, `GET_QUERY_STATUS`, `GET_QUERY_COUNT`, `GET_QUERY_RESULTS`, `SORT_QUERY_RESULTS`,
  `GET_EXT_SERVER_QUERY_RESULTS`, `GET_EXT_PLAYER_QUERY_RESULTS`. On the PC `UWindowsClient::Exec` (`11101410`) passed
  them to its `GameSpyMgr`; the port's client passes them to the port's own (see "How the PC game finds and joins
  games" in [findings](findings.md)). The LAN list shows a server's name, map, game, players and ping, and its
  details pane the players and settings; choosing a row and JOIN travels to it. The Internet list shows its
  no-servers message, as there is no master server.
- `MenuCreateGame` and `MenuGameSettings` host a game: BEGIN travels to the map as a listen server, which answers the
  LAN list. With the dedicated option the menu runs `relaunch <url> -server -newwindow -log=server.log`. The PC's
  `RELAUNCH` (core `101737d0`) saved the settings, ran its exe again in its folder with the rest as the command line
  and closed the game; the port's does the same through `GRelaunchHook`, which the launcher fills, so the game
  closes and a server with no window takes its place, writing `server.log` in the user's `Out` folder. The port does not read
  `-newwindow`.
- `CTMultiplayerPausePCMenu`, opened with Escape in a game: RETURN TO GAME, ENTER SPECTATOR MODE, OPTIONS
  (`CTGameOptionsPCMenu`), DISCONNECT and QUIT PROGRAM, the last two asking first with `MenuQuestionYesNo`. DISCONNECT
  goes back to `CTMultiplayerPCMenu`; a host's uplink stops answering then. Closing the menu with Escape logs an
  `Accessed None` for `CurMenu` in `Console.Menuing.KeyEvent`, which does no harm: the game's own script reads the
  menu it has just closed, so the PC version logged it too.
- The scoreboard shows both teams' scores and each player's score and ping, with "You've won the match" or
  "You've lost the match" at the end.

## What the renderer lacks

- The render device's other ini settings are not offered in any menu. The port reads `UseTrilinear`,
  `LevelOfAnisotropy`, `DetailTexMipBias`, `DefaultTexMipBias` and `ReduceMouseLag`; the rest do not apply to
  OpenGL or are off in the release. [pc-renderer.md](pc-renderer.md) lists each and what the PC did with it.
- Brightness changes the shown frame, not the display's gamma ramp, so screenshots taken by the system show it too.
