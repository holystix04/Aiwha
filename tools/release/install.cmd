@echo off
rem Puts Aiwha beside the Steam copy of the game, with the Python that comes with it. See README.txt.
rem Options go to install.py install, such as --game "D:\Games\Star Wars Republic Commando".
setlocal
"%~dp0python\python.exe" "%~dp0install.py" install %*
set result=%errorlevel%
echo.
pause
exit /b %result%
