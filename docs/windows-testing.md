# Testing the Windows build under Wine

There is no Windows machine on the project, so the Windows build is run under Wine on Linux. This is how, and what it does and does not show. The last pass was on 2026-12-20 with Wine 11.23.

## The recipe

**The program** is the one CI built, not a local cross-build:

```
gh run list --workflow build.yml --branch main --limit 1
gh run download <run> -n aiwha-windows-msvc -D <folder>       # game/aiwha.exe and its DLLs
gh run download <run> -n aiwha-windows-msvc-pdb -D <folder>   # aiwha.pdb, for a crash's offsets
gh run download <release run> -n windows-archive -D <folder>  # the zip a player gets
```

**The game** is a copy that may be written to, never the player's own installation. The smoke tools make their own.

**Wine** runs in a prefix of its own and on a display nobody sees. `tools/wine_test.sh` does both:

```
tools/wine_test.sh prefix     # the prefix, with empty folders where Wine links to your Documents, Desktop and so on
tools/wine_test.sh display    # a headless sway with Xwayland, which draws on the graphics card
tools/wine_test.sh run <folder>/game/aiwha.exe 'BASEDIR=Z:\<copy>\GameData\System' -windowed
tools/wine_test.sh shot screen.png
tools/wine_test.sh stop
```

Without `display` programs run in Xvfb, which draws in software at a few frames a second: enough for a server, too slow to play. Sound goes to no device. `AIWHA_WINE` names another folder for the prefix, and `AIWHA_WINE_GPU` another card.

**The smoke tools** take the script as their program, with the Windows one in `AIWHA_EXE`:

```
export AIWHA_EXE=<folder>/game/aiwha.exe
tools/smoke_maps.py --exe $PWD/tools/wine_test.sh --campaign pro --until geo_01c --save-check 40 --seconds 900 -j 1
tools/smoke_mp.py --exe $PWD/tools/wine_test.sh ctf_hangar
```

**Real keys and mouse** matter. `AIWHA_KEY_SEQ`, `AIWHA_EXEC_SEQ` and the autopilot hand their input straight to the game, past Windows and the window: the first pass used only those and did not see that no key reached the game. `tools/wine_input.py` sends input as a keyboard and mouse do, with the Python from the release zip:

```
tools/wine_test.sh run <zip>/python/python.exe tools/wine_input.py "key enter; sleep 500; text Tester; key alt+enter"
```

## What to check

- **Installing:** put a copy of the game in a Steam library in the prefix, hash its files, run `install.cmd` from the unpacked zip, play, run `uninstall.cmd` and hash again. Nothing may differ. With the game still open it must ask for it to be closed, and finish when it is run again.
- **As the Start menu starts it:** `wine start aiwha.exe` gives it no console, unlike `wine aiwha.exe`. The log is then `%APPDATA%\Aiwha\Aiwha.log`, and a crash shows a message box. `-EXEC="DEBUG GPF"` crashes it, and the log must end with the stack and the dump's name.
- **Window:** start full screen, Alt+Enter to a window and back, in the menus and in play. Look at `shot`, not at frame dumps: a dump is what the game drew, not what the window shows.
- **Keyboard and mouse:** the first screens, a profile's name, with an accented letter too, the options, a key binding, mouse look, F5 and F9, the pause menu, the load list after a restart. To see which key the game gets, bind keys in `User.ini` to `shot` with a name, such as `Home=shot home`: each writes `ScreenShots\home00000.png` in the user folder and a line in the log. Try the numpad without Num Lock, the Windows and menu keys, and another layout.
- **Sound:** `ALSOFT_DRIVERS=wave`, with an `ALSOFT_CONF` file that has `file=` in `[wave]`, writes what would be heard. Set the volumes in `Aiwha.ini` to 0 one at a time to tell music from effects. GEO_01A starts without music, GEO_01B with it.
- **Multiplayer:** in a run copy whose `Aiwha.ini` has `LanBroadcastAddress=127.0.0.1` in `[IpDrv.GameSpyMgr]`, a Windows server with a Linux client and the other way round. Two servers must not share port 7777: the second takes the first one's packets.
- **Language:** `Language=multi` in `Aiwha.ini` follows the system's. In the prefix that is `PreferredUILanguages` (REG_MULTI_SZ, such as `de-DE`) in `HKCU\Control Panel\Desktop`.

## What has been seen, and what Wine cannot show

Working under Wine on 2026-12-20, with CI's MSVC build:

- the installer and uninstaller from the release zip, with the game's 807 files unchanged after them
- the first run at the desktop's size, full screen and window, the intros, the profile and main menus, the option tabs, a key binding, a changed resolution kept after a restart
- the campaign from PRO to the end of GEO_01B by the autopilot in one run, with checkpoints, quick saves and loads; each map ended by its own trigger, with the player put beside a goal 9 to 19 times a run on GEO_01A and GEO_01B, most on a busy machine
- as many frames a second as Linux or a little fewer on GEO_01B, at 1024x768 and at 1920x1080
- a save from the load list after a restart, mouse look, movement, quick save and load with real input
- the keys the game gets: letters by a US, a German and a French layout, the numpad with and without Num Lock, the Windows, menu and ISO keys, and a profile called `Zoé ü`, whose folder has that name on disk
- FSAA and VSync from the options, and Print Screen's PNG in `ScreenShots`
- all eight movies decoded by the release's FFmpeg, picture for picture as by the full one
- music and effects in the sound that is written
- LAN games: a Windows server or host with a Linux client, the other way round, and both on Windows; capture the flag and team deathmatch to their ends; the host menu's dedicated server
- the language from the system, `LOG=`, `ABSLOG=`, `-EXEC=`, the sizes such as `-800x600`; anisotropic filtering and `ReduceMouseLag`
- message boxes and web addresses for a person's run, and neither for a scripted one; crashes with their stack and dump

The clang-cl build has only played GEO_01A and stood in the menus.

A run on Windows can still overturn any of this, and these most of all, because Wine has its own version of each:

- **the graphics driver:** OpenGL 4.5 came from Mesa. The drivers for Windows compile the shaders and pace the frames their own way.
- **the window:** full screen over the taskbar, Alt+Tab, display scaling, several monitors, and what the keyboard does with focus
- **sound** through WASAPI, and devices that come and go
- **the Start menu shortcut**, which Wine's PowerShell cannot make (CI makes one on Windows and reads it back), SmartScreen's and the virus scanner's opinion of an unsigned program, and starting from the Steam client
- **the firewall's** question when a game is hosted, and broadcasts on a real network
- **UTF-8 as the program's code page**, for user names outside the system's
- **controllers:** none has been tried, on either system, and the port reads one only with `UseJoystick=True` or `XboxController=True`

One thing seen here belongs to the headless display: sway allows one full-screen window at a time and gives an X11 program's first full-screen window its old size, so a picture can fill only part of the screen. Windows alone in the display came out right eight times of eight.
