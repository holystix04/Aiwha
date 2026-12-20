@echo off
rem Removes what install.cmd put beside the game. Saves and settings stay. See README.txt.
setlocal
"%~dp0python\python.exe" "%~dp0install.py" uninstall %*
set result=%errorlevel%
echo.
pause
exit /b %result%
