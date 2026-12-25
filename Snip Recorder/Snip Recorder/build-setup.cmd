@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0"

set "VER="
set /p "VER=Enter version (example v.1.2.3): "
if not defined VER goto badversion
rem Accept v.1.2.3, v1.2.3 or 1.2.3
set "VER=%VER:v.=%"
if /i "%VER:~0,1%"=="v" set "VER=%VER:~1%"
echo %VER%| findstr /r /x "[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*" >nul
if errorlevel 1 goto badversion

set "ISCC="
for %%P in ("%ProgramFiles(x86)%\Inno Setup 6" "%ProgramFiles%\Inno Setup 6" "%LocalAppData%\Programs\Inno Setup 6" "%ProgramFiles%\Inno Setup 7" "%ProgramFiles(x86)%\Inno Setup 7" "%LocalAppData%\Programs\Inno Setup 7") do if exist "%%~P\ISCC.exe" set "ISCC=%%~P\ISCC.exe"
if not defined ISCC echo Inno Setup was not found. Install it from https://jrsoftware.org/isdl.php & goto fail

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio was not found. & goto fail
set "MSBUILD="
for /f "usebackq delims=" %%M in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%M"
if not defined MSBUILD echo MSBuild was not found. & goto fail

if not exist logo.png goto icon_ready
echo Creating logo.ico from logo.png...
powershell -NoProfile -ExecutionPolicy Bypass -File installer\make-icon.ps1 -Png "%CD%\logo.png" -Ico "%CD%\logo.ico"
if errorlevel 1 goto fail
:icon_ready
if not exist logo.ico echo Put logo.png or logo.ico beside SnipRecorder.csproj. & goto fail

set "REDIST=installer\redist\vc_redist.x64.exe"
if exist "%REDIST%" goto redist_ready
echo Downloading the Microsoft Visual C++ Runtime...
if not exist installer\redist mkdir installer\redist
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $f='%REDIST%'; Invoke-WebRequest 'https://aka.ms/vc14/vc_redist.x64.exe' -OutFile ($f+'.part') -UseBasicParsing; Move-Item ($f+'.part') $f; $s=Get-AuthenticodeSignature $f; if ($s.Status -ne 'Valid' -or $s.SignerCertificate.Subject -notmatch 'Microsoft') { Remove-Item $f; throw 'Bad signature' }"
if errorlevel 1 goto fail
:redist_ready

echo Building Snip Recorder %VER%...
taskkill /im SnipRecorder.exe /f >nul 2>&1
if exist bin\x64\Release rmdir /s /q bin\x64\Release
"%MSBUILD%" SnipRecorder.slnx -restore -t:Rebuild -p:Configuration=Release -p:Platform=x64 -p:Version=%VER% -v:minimal -nologo
if errorlevel 1 goto fail

set "APPDIR=%CD%\bin\x64\Release\net10.0-windows10.0.19041.0\win-x64"
if not exist "%APPDIR%\SnipRecorder.exe" echo SnipRecorder.exe was not found after the build. & goto fail
if not exist setup-bin mkdir setup-bin

echo Creating the portable zip...
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; Get-ChildItem $env:APPDIR -Recurse -Filter *.pdb | Remove-Item; Copy-Item LICENSE.txt $env:APPDIR; Compress-Archive -Path ($env:APPDIR+'\*') -DestinationPath ('setup-bin\SnipRecorder-'+$env:VER+'-portable.zip') -Force"
if errorlevel 1 goto fail

echo Creating the setup...
"%ISCC%" /Qp "/DAppVersion=%VER%" "/DSourceDir=%APPDIR%" "/DOutDir=%CD%\setup-bin" installer\SnipRecorder.iss
if errorlevel 1 goto fail

echo.
echo Done: setup-bin\SnipRecorder-Setup-%VER%.exe
pause
exit /b 0

:badversion
echo That is not a valid version. Use three numbers, for example v.1.2.3
:fail
echo.
echo Setup was not created.
pause
exit /b 1
