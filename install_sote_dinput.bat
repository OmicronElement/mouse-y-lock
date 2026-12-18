@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set "SRC=%~dp0out\dinput.dll"
set "GAME=%ProgramFiles(x86)%\Steam\steamapps\common\Star Wars Shadows of the Empire\Sdata"
set "DEST=%GAME%\dinput.dll"
set "BACKUP=%GAME%\dinput.dll.stock"

if not exist "%SRC%" goto :build
goto :after_build
:build
echo Building proxy first...
call "%~dp0build_dinput.bat"
if errorlevel 1 exit /b 1
:after_build

if not exist "%GAME%\Shadows.exe" goto :no_game
goto :have_game
:no_game
echo ERROR: Shadows.exe not found at:
echo   %GAME%
echo Adjust GAME path in this script if Steam installed elsewhere.
exit /b 1
:have_game

if not exist "%DEST%" goto :copy_new
if exist "%BACKUP%" goto :copy_new
echo Backing up existing dinput.dll to dinput.dll.stock
copy /Y "%DEST%" "%BACKUP%" >nul
if errorlevel 1 goto :backup_fail
goto :copy_new
:backup_fail
echo ERROR: Could not back up existing dinput.dll. Try running as Administrator.
exit /b 1

:copy_new
if exist "%BACKUP%" if exist "%DEST%" echo NOTE: dinput.dll.stock already exists; left unchanged.

copy /Y "%SRC%" "%DEST%" >nul
if errorlevel 1 goto :copy_fail
goto :done
:copy_fail
echo ERROR: Could not copy dinput.dll into the game folder.
echo Try running this script as Administrator.
exit /b 1

:done
echo Installed Y-lock proxy:
echo   %DEST%
echo.
echo In-game: F8 toggles mouse Y ^(game window must be focused^). Lock starts OFF.
echo          Hold left Shift to let Y through without turning the lock off.
echo          F9 opens the cheat menu during a level. F10 confirms.
echo Log:     %GAME%\dinput_ylock.log
echo Revert:  run restore_sote_dinput.bat
exit /b 0