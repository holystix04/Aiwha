Aiwha for Windows
=================

Aiwha is an unofficial native port of Star Wars: Republic Commando. It plays the game's own files from the Steam
release, which you need to own and have installed. This archive holds none of the game's files.

This is version 0.9: a test release, not a finished port. The Windows version has not yet been run on Windows
itself, only under Wine on Linux. Please report what happens on your PC. See "What has been tried" below.

You need
- Star Wars: Republic Commando from Steam, installed.
- 64-bit Windows 10 or 11.
- A graphics driver with OpenGL 4.5.
Nothing else: Python for the installer comes with this archive, in the python folder.

Installing
1. Unpack this archive anywhere, such as your Downloads folder. (Right-click it, Extract All.)
2. Double-click install.cmd.
   It finds the game in Steam's libraries, puts the port into the game's GameData\System folder, and adds Aiwha to
   the Start menu. It changes and replaces none of the game's files, and the original game still starts as before.
   If it cannot find the game, name its folder in a command prompt, in the unpacked folder:

       install.cmd --game "D:\Games\Star Wars Republic Commando"

   If you may not write to the game's folder, it says so. Then start the command prompt as administrator and run
   install.cmd there.

Starting it
- From the Start menu: Aiwha.
- From Steam: in the game's Properties, under General, set Launch Options to the line the installer printed,
  such as  "<game folder>\GameData\System\aiwha.exe" -- %command%
  Steam then starts Aiwha in place of the original. Clear the launch options to play the original again.
  This has not been tried in Steam yet.
- Or double-click aiwha.exe in the game's GameData\System folder.

It starts full screen. Alt+Enter switches between full screen and a window. Anti-aliasing (FSAA) is in OPTIONS,
GRAPHICS, and can be chosen once VSYNC is on.

Saves and settings
Your saves, profiles and settings are in %APPDATA%\Aiwha. The original game's own saves are left alone, and the two
do not share saves. If something goes wrong, the log is %APPDATA%\Aiwha\Aiwha.log; after a crash, Aiwha.dmp is
beside it. The Print Screen key, in play, saves a picture in the ScreenShots folder there.

Playing on a network
In MULTIPLAYER, LAN, you host a game or join one on your own network; CONNECT TO IP joins one by its address. The
INTERNET list stays empty. Windows Firewall may ask whether Aiwha may use the network: other players can only find
and join your game if you allow it. Choosing a dedicated server when you host closes the game and starts it again as
a server with no window; its log is %APPDATA%\Aiwha\Out\server.log, and it runs until you end aiwha.exe in Task
Manager. Start the game again to join it.

Uninstalling
Double-click uninstall.cmd. It removes exactly what was installed. Your saves in %APPDATA%\Aiwha stay; delete that
folder to remove them too. If you set Steam's launch options, clear them.

What has been tried
Under Wine on Linux, all of this works: installing and uninstalling, the menus and options with mouse and keyboard,
full screen and a window, the movies, sound and music, the campaign from the prologue to the end of the map after
the first level (GEO_01B), saving and loading, and games on a network with other Windows and Linux players.

What has not been tried, or does not work yet
- Nothing has been run on Windows itself. What may differ there: the graphics driver, sound, full screen with
  Alt+Tab, display scaling or several monitors, the Start menu entry, and the firewall's question.
- The campaign has not been played through to its end: later levels may have problems.
- Starting it from the Steam client has not been tried yet.
- Controllers are off, as in the PC version, until a setting turns them on and buttons are bound to
  them; https://github.com/holystix04/Aiwha#playing says how. No real controller has been tried.

What is in this archive
- install.cmd and uninstall.cmd, which run install.py with the Python in the python folder.
- game\: what is put beside the game: aiwha.exe, and the libraries it brings (OpenAL Soft and FFmpeg).
- licenses\: the licences of Aiwha and of those libraries, and where their source is.

Problems, and the source: https://github.com/holystix04/Aiwha
