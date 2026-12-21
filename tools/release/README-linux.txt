Aiwha for Linux
===============

Aiwha is an unofficial native port of Star Wars: Republic Commando. It plays the game's own files from the Steam
release, which you need to own and have installed. This archive holds none of the game's files.

This is version 0.9: a test release, not a finished port. See "What does not work yet" below.

You need
- Star Wars: Republic Commando from Steam, installed (it can be installed in Steam on Linux; Steam Play is fine).
- A 64-bit PC running Linux with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 or newer, and so on).
- A graphics driver with OpenGL 4.5.
- Python 3, for the installer. Most distributions have it.

Installing
1. Unpack this archive anywhere, such as your Downloads folder.
2. In a terminal, in the unpacked folder, run:

       ./install.py install

   It finds the game in Steam's libraries, puts the port into the game's GameData/System folder, and adds Aiwha
   to your desktop's application menu. It changes and replaces none of the game's files, and the original game
   still starts as before. If it cannot find the game, name its folder:

       ./install.py install --game "/path/to/Star Wars Republic Commando"

   If you may not write to the game's folder, it says so. Then put the port in a folder of your own, which links
   to the game's files instead:

       ./install.py install --port-dir ~/Games/Aiwha

Starting it
- From your desktop's application menu: Aiwha.
- From Steam: in the game's Properties, under General, set Launch Options to the line the installer printed,
  such as  '<game folder>/GameData/System/aiwha.sh' -- %command%
  Steam then starts Aiwha in place of the original. Clear the launch options to play the original again.
  This has not been tried in Steam yet.
- Or run aiwha in the game's GameData/System folder.

It starts full screen. Alt+Enter switches between full screen and a window. Anti-aliasing (FSAA) is in OPTIONS,
GRAPHICS, and can be chosen once VSYNC is on.

Saves and settings
Your saves, profiles and settings are in ~/.local/share/aiwha. The original game's own saves are left alone, and
the two do not share saves. The Print Screen key, in play, saves a picture in the ScreenShots folder there.

Playing on a network
In MULTIPLAYER, LAN, you host a game or join one on your own network; CONNECT TO IP joins one by its address. The
INTERNET list stays empty. A firewall has to let through UDP 7777 and UDP 11138 to 11237. Choosing a dedicated
server when you host closes the game and starts it again as a server with no window; its log is Out/server.log in
~/.local/share/aiwha, and it runs until you end the process named aiwha. Start the game again to join it.

Uninstalling
In the unpacked folder:

       ./install.py uninstall

This removes exactly what was installed. Your saves in ~/.local/share/aiwha stay; delete that folder to remove
them too. If you set Steam's launch options, clear them.

What does not work yet
- The PC menus and the first level play, with sound, music and movies, and saves load back. The campaign goes on
  from there, but it has not been played through to its end: later levels may have problems.
- Starting it from the Steam client has not been tried yet.
- Controllers are off, as in the PC version, until a setting turns them on and buttons are bound to
  them; https://github.com/holystix04/Aiwha#playing says how. No real controller has been tried.

What is in this archive
- install.py and the files it needs: the installer.
- game/: what is put beside the game: aiwha, the program; aiwha.sh, which Steam starts it through; aiwha-lib/,
  the libraries it brings (SDL3, OpenAL Soft and FFmpeg), so it needs only what every desktop has.
- licenses/: the licences of Aiwha and of those libraries, and where their source is.

Problems, and the source: https://github.com/holystix04/Aiwha
