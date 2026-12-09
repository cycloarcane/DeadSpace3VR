@echo off
setlocal
rem DS3VR uninstaller. Usage: double-click, or: uninstall.bat "D:\...\Dead Space 3"
set "GAME=%~1"
if "%GAME%"=="" if exist "%~dp0deadspace3.exe" set "GAME=%~dp0."
if "%GAME%"=="" set "GAME=C:\Program Files (x86)\Steam\steamapps\common\Dead Space 3"
if not exist "%GAME%\deadspace3.exe" set /p "GAME=Paste the full path of your Dead Space 3 folder and press Enter: "
if not exist "%GAME%\deadspace3.exe" ( echo deadspace3.exe not found. & pause & exit /b 1 )
for %%F in (d3d9.dll d3d9_dxvk.dll openvr_api.dll fp.on vr_calib.bin DS3VR-README.md DXVK-LICENSE.txt OPENVR-LICENSE.txt) do if exist "%GAME%\%%F" del "%GAME%\%%F"
if exist "%GAME%\d3d9.dll.ds3vr-backup" move /y "%GAME%\d3d9.dll.ds3vr-backup" "%GAME%\d3d9.dll" >nul
echo DS3VR removed (vr.ini and the trace folder were left in place).
pause
