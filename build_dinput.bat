@echo off
setlocal
cd /d "%~dp0"
if not exist out mkdir out
"%~dp0tools\tcc\tcc\tcc.exe" -shared -o "%~dp0out\dinput.dll" "%~dp0dinput_ylock.c"
if errorlevel 1 exit /b 1
python "%~dp0fix_exports.py" "%~dp0out\dinput.dll"
if errorlevel 1 exit /b 1
"%~dp0tools\tcc\tcc\tcc.exe" -o "%~dp0out\test_ylock.exe" "%~dp0test_ylock.c" -luser32
if errorlevel 1 exit /b 1
echo Built out\dinput.dll
