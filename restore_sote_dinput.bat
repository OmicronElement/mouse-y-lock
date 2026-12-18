@echo off
setlocal EnableExtensions

set "GAME=%ProgramFiles(x86)%\Steam\steamapps\common\Star Wars Shadows of the Empire\Sdata"
set "DEST=%GAME%\dinput.dll"
set "BACKUP=%GAME%\dinput.dll.stock"

if exist "%BACKUP%" goto :restore_stock
if exist "%DEST%" goto :remove_proxy
echo No dinput.dll in Sdata; nothing to restore.
exit /b 0

:restore_stock
copy /Y "%BACKUP%" "%DEST%" >nul
if errorlevel 1 goto :fail
echo Restored stock dinput.dll from dinput.dll.stock
goto :cleanup

:remove_proxy
del /F "%DEST%" >nul 2>&1
if errorlevel 1 goto :fail
echo Removed proxy dinput.dll ^(no stock backup was present^).
goto :cleanup

:cleanup
if exist "%GAME%\dinput_ylock.log" del /F "%GAME%\dinput_ylock.log" >nul 2>&1
echo Shadows will use the system dinput.dll from Windows again.
exit /b 0

:fail
echo ERROR: Could not restore/remove dinput.dll. Try Administrator.
exit /b 1