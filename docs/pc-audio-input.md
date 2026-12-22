# The PC's sound and input, and the port's

The PC game plays its sound through `alaudio.dll` and has its window, keyboard, mouse and joystick from `windrv.dll`.
The port replaces both. Its audio is `UALAudioSubsystem` in `src/Port/OpenAL/ALAudio.cpp`; its client and viewport are
`UPortClient` and `UPortViewport` in `src/Port/Common/UnPortClient.cpp`, over the SDL host in
`src/Port/SDL/SdlApp.cpp`. This file lists what the two DLLs do, what the port does instead, and what still differs.

Everything here was read from the PC's own code with Ghidra. Addresses are `alaudio.dll`'s in the sound part and
`windrv.dll`'s in the input part, or `engine.dll`'s where marked. "Measured" means the port's sound was recorded with
OpenAL Soft's wave-file output and its levels taken from the recording. "Traced" means the events the engine received
were logged in a debugger. The original game cannot run here, so nothing was compared with it running.

# Sound

## Settings

The PC keeps them in `[ALAudio.ALAudioSubsystem]`, the port in `[PortDrv.ALAudioSubsystem]`. `StaticConstructor`
(`0x10003810`) registers them.

| Setting | PC | Port |
|---|---|---|
| `MusicVolume`, `VoiceVolume`, `SoundVolume` | Multiply each sound by its category, every update | The same. Measured: half the `SoundVolume` or `MusicVolume` is 6 dB down, and a `MusicVolume` of 0 leaves music about 80 dB down, the PC's smallest gain |
| `Channels` | Sources, at most 32; none is a failed start | The same |
| `UseEAX`, `Use3DSound` | EAX turns 3D sound on. 3D sound only picked the device | The same; there is one device |
| `SelectedEAXVersion` | EAX 3 over 2, EAX 2 over 1, else none, which turns `UseEAX` off | The same |
| `NotFirstAudioRun` | On the first start with a card short of EAX 3, 3D sound and EAX go off and `Channels` becomes 16 | The same, for a device without EFX |
| `DisableGameSound`, `DisablePlaySound` | No sound at all, and no new sounds | The same. Both were run: `DisableGameSound` logs the PC's lines, and `DisablePlaySound` records silence |
| `LowQualitySound` | `alaudio.dll` only answers with it (`0x10001430`). `engine.dll` makes the data 8 bit, and halves rates of 22050 and up, as a sound loads | The same, see below |
| `DopplerFactor` | Set as it is, but no source or listener ever has a velocity | The same: it changes nothing that is heard |
| `RollOff` | Made 1 when 0 or less, then never used; every source has 1 | Not read |
| `DuckMusicMultiplier` and the other duck and `ForceClamp` settings | Read by the engine | The same |
| `UseDefaultDriver`, `CompatibilityMode` | Which `openal32.dll` and which device | Not read; OpenAL Soft chooses |
| `ReverseStereo`, `TimeBetweenHWUpdates`, `DisablePitch`, `UsePrecache` | Registered and never used | Not read |

## A sound's source

`PlaySource` (`0x10008800`) starts one and `Update` (`0x10006270`) repeats the gain and the place each frame.

| | PC | Port |
|---|---|---|
| Gain | Volume times its category's, from 0.0001 to 0.9999 | The same |
| Pitch | 0.7 to 1.2 | The same |
| Place | Metres, with Y and Z exchanged; a sound without a place sits on the listener | The same |
| Distance | Inverse and clamped, rolloff 1. The reference distance is the sound's radius, or the distance itself for a sound marked for no falloff | The same. Measured with a 4 m sound: level at 2 and 4 m, then 6 dB down at 8 m and 12 dB at 16 m. An explosion, which has no falloff, stays level |
| Occlusion | Set at the start from the radius left through other zones. `Update` computes it against a distance 100 times too small, and EAX refuses the result, so the first value stays | The same, including that. EFX has no occlusion, so low-pass filters stand in, split as EAX 3's ratios do |
| Reverb on music | Room at -10000 | Its send is off |

Choosing and stealing sources, priorities, looping, pausing, ducking and fades are `engine.dll`'s, in
`src/Engine/Src/UnAudio.cpp`.

- `Start` (engine `0x103d8720`) registers every loaded sound that is not music or a multisound, showing progress. The
  port does the same.
- While packages load or a game saves, the PC updates every source each 0.02 s (`0x10004320`), so music goes on. The
  port now does this too.

## Low quality sound

The engine changes a sound's data only when the audio is already there as the sound loads (`0x103d7c20` tests
`USound::Audio`, which `alaudio.dll` sets at the end of its `Init`). The sounds that load with the game engine's own
class come before that, so they keep their full quality, on the PC as in the port: 868 of them, against 1188 changed
later in `geo_01a`. Music streams from its own files and is never changed.

Measured with the setting on: the changed sounds play at the right speed and length and nearly the same level (0.4 to
6 dB lower), with 6 to 15 dB less above 6 kHz.

## Reverb

`SetAudioEnvReverb` (`0x10005d20`) sends the zone's settings as EAX 3's listener, or a smaller set under EAX 2. The
port sends the same values to EFX's EAX reverb, and holds the ones EAX 2 lacked at their defaults. With EAX off the
room is silent.

Measured in the menu's level, made silent, with a zone set to a decay time of 3 seconds: after a shot the sound left
falls 10 dB each half second, which is that decay, and with EAX off nothing is left after half a second. In the maps
themselves the levels' own noise hides most of it.

## Music and movies

Music streams from Ogg files, with four buffers of 64 KB (`FALSoundBuffer::Init`, `0x10008100`). The port does the
same with a thread that decodes ahead. Voices are sounds like any other. `windrv.dll` sets no volume on a movie's
sound, and neither does the port.

A full screen movie is stretched over the whole picture on both. The PC has no Bink: `GetNewMovie` (`d3ddrv.dll`
`0x100161a0`) opens RoQ files and what DirectShow plays, and the game ships only `.avi` and `.mpg`.

## What still differs

- **The listener's up direction.** `SetListenerTranforms` (`0x10005940`) takes the absolute value of one part of it, so
  on the PC left and right change places when the player looks more than 45 degrees up or down. The port keeps the
  right direction. This is a fault of the PC's that was left out on purpose.
- **The end of a stream.** The PC pads the last buffer with silence; the port ends the stream where it ends.
- **Occlusion switched off.** A sound marked for no occlusion keeps whatever its source had before on the PC. The port
  gives it none.
- **A movie on the HUD** (`HUD.PlayMovieDirect`, drawn by `RenderMovie` `0x10016080` in `d3ddrv.dll`) is heard and not
  drawn by the port. Only a test command of the scripts plays one, a file the game does not ship.
- **Pausing a movie in a texture** or asking it to stop at its end does nothing on the PC (`0x1002b750`, `0x1002b780`).
  The port does both. The game never asks: its one such movie, behind the menus, loops until it is stopped.
- **Device choice** is OpenAL Soft's.

# Input

## Settings

The PC keeps them in `[WinDrv.WindowsClient]`, the port in `[PortDrv.PortClient]` (`StaticConstructor` `0x11101280`):
`UseJoystick` (off in the game's ini), `StartupFullscreen`, `MouseXMultiplier` and `MouseYMultiplier` (0 is taken
as 1). The port reads all four, and `XboxController`, its own (see [Controllers](#controllers)).

## Mouse

`UpdateInput` (`0x11107340`) reads DirectInput's counts: X as `MouseX`, Y turned over as `MouseY`, each divided by the
frame's time and times its multiplier. The wheel is `MouseW` and then a press and release of `MouseWheelUp` or
`MouseWheelDown`. Buttons are `LeftMouse`, `RightMouse`, `MiddleMouse` and `Mouse4` up to `Mouse8`. Smoothing,
sensitivity and inversion are the engine's and the bindings'. The port matches, but sends one event a frame for each
axis where the PC sent one a reading; they add up to the same. SDL gives five buttons, so `Mouse6` to `Mouse8` never
come.

The exception is a full screen menu, whose script moves its own pointer by these axes. It allows for the frame's time
only below 60 frames a second, so on the PC the pointer goes faster the higher the frame rate is above that, and
unevenly, by the mouse's raw counts. While such a menu is up the port takes the motion as the desktop would move its
pointer (`port::SetPointerMotion`, SDL's `SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE`) and sends the axis value that the
script turns back into that motion. The multipliers still apply. Aiming in the game is as on the PC.

## Keyboard

`ViewportWndProc` (`0x11108760`) passes Windows' virtual keys on, repeats included, and gives typed characters to the
engine's `Key`, except Enter. Alt and Enter change between window and full screen. The port works its virtual keys out
from SDL's:

| | PC | Port |
|---|---|---|
| Letters | By the layout: the key that types A is `A` | The same, new. Traced with German and French layouts |
| Plus, comma, minus, period | By the layout | The same, new |
| Other punctuation | By a table in each Windows layout | By place, as on a US keyboard. The console key is one of these, so on some layouts it is another key than on the PC |
| Numpad with Num Lock off | The arrows and the keys around them; the 5 is `Clear` | The same, new. Traced |
| Windows keys, menu key, the extra key of ISO keyboards | Their own keys | The same, new. The ISO key was traced |
| Typed text | One byte in the system's code page | Windows-1252, new; it was Latin-1, which has no euro sign |
| AltGr | Control and Alt together | Alt only |
| Input methods for Asian text | Composed text as key `0xb9` | Finished text only |

## Joystick

`UpdateInput` reads a joystick only when `UseJoystick` is on and DirectInput found a game controller. It takes the
first one (`0x11105880`), with every axis from 0 to 65535 and no dead zone (`0x111058c0`).

| Joystick | Key | Name in `engine.u` |
|---|---|---|
| Buttons 1 to 12 | 200 to 211 | `GameA`, `GameB`, `GameX`, `GameY`, `GameBlack`, `GameWhite`, `GameLTrig`, `GameRTrig`, `GameDUp`, `GameDDown`, `GameDLeft`, `GameDRight` |
| Hat up, right, down, left | 212 to 215 | `GameStart`, `GameBack`, `GameLStick`, `GameRStick` |
| X, Y, Z, Rx | `0xf0` to `0xf3` | `JoyX`, `JoyY`, `JoyZ`, `JoyR` |
| Ry, Rz, two sliders | `0xe8` to `0xeb` | `JoyU`, `JoyV`, `JoySlider1`, `JoySlider2` |

- The names are the Xbox pad's, which the PC never changed, so they do not describe the button that sends them. The
  hat's up is `GameStart`.
- Axes go straight to the input as -0.5 to 0.5 each frame, past the console and the menus. An axis the device lacks
  reads 0 and is sent as -0.5.
- **The PC's name for these keys on screen.** `GetLocalizedKeyName` (`0x11106f40`) asks Windows, which has no name for
  them, and then takes the engine's: `JOY1` for key 200, `JOY13` for key 212. The port gives the same.

The port gives an SDL controller the numbers an Xbox controller has in DirectInput: A, B, X, Y, the shoulders, Back,
Start and the stick presses as buttons 1 to 10, the pad as the hat, both triggers together on Z. This was traced with
scripted input (`AIWHA_PAD_SEQ`). **No real controller was tried,** and the numbering is what DirectInput is known to
give an Xbox controller; another make had its own order on the PC and gets the Xbox one here.

## Controllers

**A controller does nothing by default,** as on the PC. Two settings in `[PortDrv.PortClient]` turn it on, both off:

| Setting | Reads the first controller | Keys |
|---|---|---|
| `UseJoystick` | As the PC read a joystick, described above | A PC joystick's: Start is `GameRTrig`, the pad's up is `GameStart` |
| `XboxController`, the port's own | As the Xbox read its pad (Xbox `0x2384b7`) | The Xbox's: each button is the key with its own name, White and Black the left and right shoulders. The sticks are `JoyX`, `JoyY`, `JoyU` and `JoyV` |

- **With both on, `XboxController` wins.** Both send the keys 200 to 215, but from different buttons, so together every
  press would be two.
- With `XboxController` the player input's dead zones apply to buttons and triggers, and the sticks go through its
  response curves (Xbox `0x23830d`). These settings are still in the PC's `engine.u`, with values of its own; the Xbox's
  `User.ini` set others.
- **The menus work with it as they are.** The PC's console script still moves its menus by the Xbox's keys and the left
  stick.
- **Playing needs bindings.** The PC's `user.ini` and `defaultctrl.ini` bind none of these keys. They only have examples
  for a joystick, commented out, under names (`Joy1` to `Joy16`) that the engine no longer has. The README has a layout
  to add to a profile's `User.ini`. The commands it uses are all in the PC's scripts.
- That layout turns with `aBaseX` and `aLookUp`, so the mouse's sensitivity, smoothing and acceleration leave the stick
  alone. The Xbox's went through the mouse's axes, with those turned off.
- Saving the bindings from the game keeps the added lines, and so does RESTORE DEFAULTS.

Traced with scripted input: every button and both sticks. In `geo_01a` with the README's layout the player moved,
turned, looked, fired, jumped and crouched, and the commands for the weapons and the squad's orders reached the game.
The start menu and the pause menu answered too. No real controller was tried.

## Window and mouse capture

| | PC | Port |
|---|---|---|
| Losing the focus | Lets the mouse go, remembers that it was held, and resets the input | The same |
| Getting it back | Takes the mouse again if it was held, and resets the input | The same |
| Pausing or silence without focus | Not done | Not done |
| Minimise, maximise | Lets the mouse go; takes it | Follows the focus |
| The maximise button | Goes full screen | Maximises the window |
| Screen saver, sleep | Refused while the game runs | Left to SDL and the system |
| Title | The game's | `Aiwha` |

`UViewport::SetDrag` (`engine.dll`) tells the engine that the mouse was pressed into a window. `windrv.dll` lets go of
it, with `SetDrag(0)`, in five places besides the button's release: when the window is destroyed (`0x111088e8`), loses
activation (`0x11108993`) or the focus (`0x11108b91`), when Windows cancels its mode (`0x111091b1`), and when a menu
opens (`0x111098fb`). SDL reports the middle three as one, losing the focus, and the port lets go there, in
`UPortViewport::PumpPCMessages`. Its window has no menu, and closing it ends the game.

The commands the menus use (`SETRES`, `GETCURRENTRES`, `TOGGLEFULLSCREEN`, `ENDFULLSCREEN` and others) are in
[pc-menus.md](pc-menus.md).

# Measuring it again

`AIWHA_EXEC_SEQ` takes `SOUNDAT <metres> <sound>`, which plays a sound that far in front of the listener and logs its
radius, volume, pitch and flags. Set `ALSOFT_DRIVERS=wave`, and `ALSOFT_CONF` to a file whose `[wave]` section names
the recording. `MusicVolume=0` in the ini and `set Actor AmbientSound None` in the sequence make a level quieter.
Recordings are of the game's sounds: never commit them.
