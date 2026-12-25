@echo off
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio was not found. & goto fail
set "MSBUILD="
for /f "usebackq delims=" %%M in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%M"
if not defined MSBUILD echo MSBuild was not found. & goto fail

if not exist logo.png echo Note: logo.png is missing, so the app will run without its logo.

rem A running copy would lock the exe
taskkill /im SnipRecorder.exe /f >nul 2>&1

"%MSBUILD%" SnipRecorder.slnx -restore -p:Configuration=Release -p:Platform=x64 -v:minimal -nologo
if errorlevel 1 goto fail

set "EXE=bin\x64\Release\net10.0-windows10.0.19041.0\win-x64\SnipRecorder.exe"
if not exist "%EXE%" echo Build finished, but %EXE% was not found. & goto fail
start "" "%EXE%"
exit /b 0

:fail
echo.
echo Build failed. Copy the errors above to get them fixed.
pause
exit /b 1
