@echo off
setlocal
rem DS3VR installer: copies the mod into the Dead Space 3 folder (the folder with deadspace3.exe).
rem Usage: double-click, or: install.bat "D:\Games\Steam\steamapps\common\Dead Space 3"
set "SRC=%~dp0"
set "GAME=%~1"
if "%GAME%"=="" set "GAME=C:\Program Files (x86)\Steam\steamapps\common\Dead Space 3"
if not exist "%GAME%\deadspace3.exe" (
  echo Could not find deadspace3.exe in:
  echo   %GAME%
  set /p "GAME=Paste the full path of your Dead Space 3 folder and press Enter: "
)
if not exist "%GAME%\deadspace3.exe" (
  echo deadspace3.exe not found. Nothing was installed.
  pause
  exit /b 1
)
if exist "%GAME%\d3d9.dll" if not exist "%GAME%\d3d9.dll.ds3vr-backup" copy /y "%GAME%\d3d9.dll" "%GAME%\d3d9.dll.ds3vr-backup" >nul
if exist "%GAME%\vr.ini" copy /y "%GAME%\vr.ini" "%GAME%\vr.ini.old" >nul
for %%F in (d3d9.dll d3d9_dxvk.dll openvr_api.dll vr.ini fp.on) do copy /y "%SRC%%%F" "%GAME%\%%F" >nul
if not exist "%GAME%\trace" mkdir "%GAME%\trace"
echo.
echo DS3VR installed into:
echo   %GAME%
echo Start SteamVR first, then launch Dead Space 3 from Steam.
pause
