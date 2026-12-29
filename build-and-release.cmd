@echo off
setlocal
cd /d "%~dp0"
set "ROOT=%CD%"
set "WIN_DIR=Snip Recorder\Snip Recorder"
rem Release tags look like v.1.2.3, the same as the first release
set "TAGPRE=v."

set "VER=%~1"
if not defined VER set /p "VER=Version (example 1.0.0): "
if not defined VER goto :fail
set "VER=%VER:v.=%"
if /i "%VER:~0,1%"=="v" set "VER=%VER:~1%"
echo %VER%| findstr /r /x "[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*" >nul || (echo Use three numbers, for example 1.0.0& goto :fail)
set "TAG=%TAGPRE%%VER%"

rem WSL distro names. Set these variables yourself if yours differ (see: wsl -l -q)
rem Ubuntu must be 24.04 or newer, because the app needs GTK 4.12
if not defined ARCH_DISTRO set "ARCH_DISTRO=archlinux"
if not defined UBUNTU_DISTRO set "UBUNTU_DISTRO=Ubuntu-24.04"

where git >nul 2>nul || (echo Install Git: winget install Git.Git& goto :fail)
where gh >nul 2>nul || (echo Install GitHub CLI: winget install GitHub.cli& goto :fail)
gh auth status >nul 2>nul || (echo Sign in first: gh auth login& goto :fail)
if not exist "%WIN_DIR%\build-setup.cmd" (echo Missing %WIN_DIR%\build-setup.cmd& goto :fail)
if not exist "Snip Recorder-linux\CMakeLists.txt" (echo Missing the Snip Recorder-linux folder.& goto :fail)

rem Repository address comes from GitHub, so forks and renames work
set "REPO_URL="
for /f "delims=" %%u in ('gh repo view --json url -q .url') do set "REPO_URL=%%u"
if not defined REPO_URL (echo Could not read the GitHub repository address.& goto :fail)

rem The release tag needs a commit that GitHub already has. Nothing is committed or pushed here.
git fetch -q
set "SHA="
for /f %%h in ('git rev-parse HEAD') do set "SHA=%%h"
git branch -r --contains HEAD 2>nul | findstr . >nul && goto :shaok
echo Note: your latest commit is not on GitHub, so the tag will use the last pushed one.
set "SHA="
for /f %%h in ('git merge-base HEAD "@{upstream}"') do set "SHA=%%h"
if not defined SHA for /f %%h in ('git rev-parse origin/HEAD') do set "SHA=%%h"
if not defined SHA (echo No pushed commit found for the release tag.& goto :fail)
:shaok
git status --porcelain --untracked-files=no | findstr . >nul && echo Note: you have uncommitted changes. They will be in the builds but not in the tag.

wsl -d %ARCH_DISTRO% -u root true >nul 2>nul || (echo Arch is missing. Run: wsl --install -d archlinux& goto :fail)
wsl -d %UBUNTU_DISTRO% true >nul 2>nul || (echo Ubuntu is missing. Run: wsl --install -d Ubuntu-24.04& goto :fail)

echo === Preparing Arch and Ubuntu tools ===
wsl -d %ARCH_DISTRO% -u root bash -c "pacman -Syu --noconfirm --needed base-devel cmake pkgconf gtk4 gstreamer; id builder >/dev/null 2>&1 || useradd -m builder"
if errorlevel 1 goto :fail
wsl -d %UBUNTU_DISTRO% -u root bash -c "apt-get update && apt-get install -y build-essential cmake pkg-config libgtk-4-dev libgstreamer1.0-dev rpm"
if errorlevel 1 goto :fail

if exist Release-Files rmdir /s /q Release-Files
mkdir Release-Files || goto :fail
if exist build-logs rmdir /s /q build-logs
mkdir build-logs || goto :fail
if exist release-work rmdir /s /q release-work
mkdir release-work || goto :fail
if exist release-notes.md del release-notes.md

gh release view %TAG% >nul 2>nul
if errorlevel 1 goto :noexisting
gh release view %TAG% --json assets -q ".assets[].name" > release-work\existing.txt || goto :fail
gh release view %TAG% --json body -q .body > release-work\old.md || goto :fail
gh release download %TAG% -p SHA256SUMS.txt -O release-work\old-sums.txt >nul 2>nul
:noexisting

echo === Windows ===
rem Remove old files of this version, so a failed build cannot reuse them
del /q "%WIN_DIR%\setup-bin\*-%VER%*.exe" "%WIN_DIR%\setup-bin\*-%VER%-*.zip" >nul 2>&1
pushd "%WIN_DIR%"
rem build-setup.cmd asks for the version, so type it in through a pipe
powershell -NoProfile -Command "cmd /c 'echo %VER%| .\build-setup.cmd 2>&1' | Tee-Object -FilePath '%ROOT%\build-logs\windows.log'; exit $LASTEXITCODE"
set "WINERR=%errorlevel%"
popd
if not "%WINERR%"=="0" goto :buildfail
if not exist "%WIN_DIR%\setup-bin\SnipRecorder-Setup-%VER%.exe" (echo Windows installer was not created.& goto :buildfail)
if not exist "%WIN_DIR%\setup-bin\SnipRecorder-%VER%-portable.zip" (echo Windows portable zip was not created.& goto :buildfail)
copy /y "%WIN_DIR%\setup-bin\SnipRecorder-Setup-%VER%.exe" Release-Files\ >nul || goto :buildfail
copy /y "%WIN_DIR%\setup-bin\SnipRecorder-%VER%-portable.zip" Release-Files\ >nul || goto :buildfail

set "LR=tr -d '\r' < build-and-release.cmd | sed '1,/^#BASH$/d' | bash -s --"
set "RUN=set -o pipefail; %LR% build %VER% Release-Files"

echo === Arch ===
wsl -d %ARCH_DISTRO% -u builder bash -c "%RUN% 2>&1 | tee build-logs/arch.log"
if errorlevel 1 goto :buildfail
if not exist "Release-Files\*.zst" (echo Arch package was not created.& goto :buildfail)

echo === Ubuntu ===
wsl -d %UBUNTU_DISTRO% bash -c "%RUN% 2>&1 | tee build-logs/ubuntu.log"
if errorlevel 1 goto :buildfail
for %%e in (deb rpm tar.gz) do if not exist "Release-Files\*.%%e" (echo Linux .%%e package was not created.& goto :buildfail)
wsl -d %UBUNTU_DISTRO% bash -c "%LR% sums Release-Files SHA256SUMS.txt release-work"
if errorlevel 1 goto :fail

rem ---- What's Changed and contributors, added under the install commands ----
set "PREV="
for /f "delims=" %%t in ('gh release list --exclude-drafts --limit 30 --json tagName -q ".[].tagName"') do if not defined PREV if /i not "%%t"=="%TAG%" set "PREV=%%t"
set "PREVARG="
if defined PREV set "PREVARG=-f previous_tag_name=%PREV%"
gh api repos/{owner}/{repo}/releases/generate-notes -f tag_name=%TAG% -f target_commitish=%SHA% %PREVARG% -q .body > release-work\changes.md
if errorlevel 1 goto :fail

rem GitHub lists only pull requests. Without any, list the commits instead.
findstr /c:"What's Changed" release-work\changes.md >nul && goto :addnotes
if not defined PREV goto :addnotes
powershell -NoProfile -Command "[Console]::OutputEncoding=[Text.Encoding]::UTF8; $c=(gh api 'repos/{owner}/{repo}/compare/%PREV%...%SHA%' | ConvertFrom-Json).commits; $l=@('## What''s Changed'); foreach($x in $c){$who=if($x.author){'@'+$x.author.login}else{$x.commit.author.name}; $l+='* '+$x.commit.message.Split([char]10)[0]+' by '+$who+' in '+$x.sha}; $l+=''; $l+='**Full Changelog**: %REPO_URL%/compare/%PREV%...%TAG%'; [IO.File]::WriteAllLines((Join-Path $pwd 'release-work\changes.md'),[string[]]$l)"
if errorlevel 1 goto :fail

:addnotes
wsl -d %UBUNTU_DISTRO% bash -c "%LR% notes %VER% %TAG% %REPO_URL% Release-Files release-work release-notes.md"
if errorlevel 1 goto :fail

rem ---- Final check ----
echo.
echo ================ FILES CREATED ================
powershell -NoProfile -Command "Get-ChildItem Release-Files | ForEach-Object { '{0,9:N2} MB  {1}' -f ($_.Length/1MB), $_.Name }"
call :summary
echo.
echo ================ RELEASE NOTES ================
powershell -NoProfile -Command "[Console]::OutputEncoding=[Text.Encoding]::UTF8; Get-Content release-notes.md -Encoding UTF8"
echo ===============================================
echo.
choice /c PD /m "[P]ublish %TAG% to GitHub or [D]iscard"
if errorlevel 2 goto :discard
rem Upload notes with Linux line endings, so copied commands carry no hidden carriage return
powershell -NoProfile -Command "$p=Join-Path $pwd 'release-notes.md'; [IO.File]::WriteAllText($p, [IO.File]::ReadAllText($p).Replace([string][char]13,''))"
if errorlevel 1 goto :fail

gh release view %TAG% >nul 2>nul
if errorlevel 1 goto :create
gh release upload %TAG% Release-Files/* --clobber
if errorlevel 1 goto :fail
gh release edit %TAG% --notes-file release-notes.md
if errorlevel 1 goto :fail
goto :done

:create
gh release create %TAG% Release-Files/* --target %SHA% --title "Snip Recorder %VER%" --notes-file release-notes.md
if errorlevel 1 goto :fail

:done
if exist release-notes.md del release-notes.md
if exist release-work rmdir /s /q release-work
echo.
echo Released %TAG%: %REPO_URL%/releases/tag/%TAG%
pause
exit /b 0

:discard
rmdir /s /q Release-Files
if exist release-notes.md del release-notes.md
if exist release-work rmdir /s /q release-work
echo Discarded. Nothing was published.
pause
exit /b 0

:buildfail
call :summary

:fail
echo Release failed.
pause
exit /b 1

:summary
echo.
echo ============= ERRORS AND WARNINGS =============
powershell -NoProfile -Command "foreach($k in 'error','warning'){ $p='\b'+$k+'( [A-Z]+\d+)?:|CMake '+$k; $m=@(Get-ChildItem build-logs\*.log | Select-String -Pattern $p | ForEach-Object { $_.Filename+': '+$_.Line.Trim() } | Select-Object -Unique); ('{0}S: {1}' -f $k.ToUpper(), $m.Count); $m | Select-Object -First 8 | ForEach-Object { '  '+$_ } }"
echo Full logs are in the build-logs folder.
exit /b 0

#BASH
# Linux side, run inside WSL or Linux.
NAME=snip-recorder
APP_ID=io.github.sniprecorder.SnipRecorder
LINUX_DIR="Snip Recorder-linux"
LICENSE_FILE="Snip Recorder/Snip Recorder/LICENSE.txt"
SUMMARY="Screen recorder and snipping tool"

desktop_file() {
    printf '%s\n' "[Desktop Entry]" "Name=Snip Recorder" "Comment=$SUMMARY" \
        "Exec=$NAME" "Icon=$APP_ID" "Terminal=false" "Type=Application" \
        "Categories=AudioVideo;Recorder;" "Keywords=screen;record;screenshot;snip;capture;"
}

# Copies the program, desktop entry, icon and license into a package root
stage() {
    local root="$1"
    install -Dm755 "$TMP/build/$NAME" "$root/usr/bin/$NAME"
    install -Dm644 "$TMP/$APP_ID.desktop" "$root/usr/share/applications/$APP_ID.desktop"
    install -Dm644 "$TMP/src/assets/logo.png" "$root/usr/share/icons/hicolor/256x256/apps/$APP_ID.png"
    install -Dm644 "$TMP/LICENSE.txt" "$root/usr/share/licenses/$NAME/LICENSE.txt"
}

build() {
    VER="$1"; local out="$2" src="$PWD" CPU
    command -v cmake >/dev/null || { echo "error: install cmake and a compiler first"; exit 1; }
    pkg-config --atleast-version=4.12 gtk4 || { echo "error: GTK 4.12 or newer is needed (Ubuntu 24.04+)"; exit 1; }
    mkdir -p "$out"; out="$(cd "$out" && pwd)"
    TMP="$(mktemp -d)"          # build inside Linux: avoids Windows drive permission errors
    trap 'rm -rf "$TMP"' EXIT
    CPU="$(uname -m)"

    cp -r "$src/$LINUX_DIR" "$TMP/src"
    rm -rf "$TMP/src/build"     # never reuse a local build folder
    tr -d '\r' < "$src/$LICENSE_FILE" > "$TMP/LICENSE.txt"
    desktop_file > "$TMP/$APP_ID.desktop"

    cmake -S "$TMP/src" -B "$TMP/build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$TMP/build" --parallel "$(nproc)"
    strip "$TMP/build/$NAME"

    # Arch gets only its own package. Everything else comes from Ubuntu,
    # whose older libraries let the files run on more distros.
    if command -v makepkg >/dev/null; then
        arch_package "$out" "$CPU"
    else
        portable "$out" "$CPU"
        deb_package "$out"
        rpm_package "$out"
    fi
}

portable() {
    local out="$1" cpu="$2" dir="$TMP/$NAME-$VER"
    install -Dm755 "$TMP/build/$NAME" "$dir/$NAME"
    install -Dm644 "$TMP/src/assets/logo.png" "$dir/assets/logo.png"
    install -Dm644 "$TMP/LICENSE.txt" "$dir/LICENSE.txt"
    tar -czf "$out/$NAME-$VER-linux-$cpu.tar.gz" -C "$TMP" "$NAME-$VER"
}

deb_package() {
    local out="$1" root="$TMP/deb" arch glibc
    command -v dpkg-deb >/dev/null || { echo "Skipped .deb (dpkg-deb not found)"; return; }
    arch="$(dpkg --print-architecture)"
    stage "$root"
    glibc="$(objdump -T "$TMP/build/$NAME" | grep -o 'GLIBC_[0-9][0-9.]*' | sed 's/GLIBC_//' | sort -Vu | tail -1)"
    mkdir -p "$root/DEBIAN"
    printf '%s\n' "Package: $NAME" "Version: $VER" "Architecture: $arch" \
        "Maintainer: InterCentury" \
        "Depends: libc6 (>= $glibc), libstdc++6, libgtk-4-1 (>= 4.12), librsvg2-common, adwaita-icon-theme, libgstreamer1.0-0, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-pipewire, gstreamer1.0-pulseaudio, gstreamer1.0-gl" \
        "Recommends: gstreamer1.0-plugins-ugly, gstreamer1.0-libav, xdg-desktop-portal, pipewire-bin" \
        "Description: $SUMMARY" > "$root/DEBIAN/control"
    dpkg-deb --root-owner-group --build "$root" "$out/${NAME}_${VER}_$arch.deb"
}

# Fedora package. The requirement names are Fedora's.
rpm_package() {
    local out="$1" root="$TMP/rpmroot"
    command -v rpmbuild >/dev/null || { echo "Skipped .rpm (rpmbuild not found)"; return; }
    stage "$root"
    cat > "$TMP/$NAME.spec" <<SPEC
Name: $NAME
Version: $VER
Release: 1
Summary: $SUMMARY
License: MIT
AutoReqProv: no
Requires: gtk4 >= 4.12, librsvg2, adwaita-icon-theme, gstreamer1, gstreamer1-plugins-base, gstreamer1-plugins-good, pipewire-gstreamer
Recommends: gstreamer1-plugin-openh264, gstreamer1-plugins-ugly-free, xdg-desktop-portal, pipewire-utils
%description
$SUMMARY.
%install
cp -a $root/. %{buildroot}/
%files
/usr/bin/$NAME
/usr/share/applications/$APP_ID.desktop
/usr/share/icons/hicolor/256x256/apps/$APP_ID.png
/usr/share/licenses/$NAME
SPEC
    rpmbuild -bb "$TMP/$NAME.spec" --define "_topdir $TMP/rpm" \
        --define "_build_id_links none" --define "debug_package %{nil}" --define "__strip /bin/true"
    cp "$TMP"/rpm/RPMS/*/*.rpm "$out/"
}

arch_package() {
    local out="$1" cpu="$2" dir="$TMP/arch"
    [ "$(id -u)" -ne 0 ] || { echo "error: makepkg needs a normal user"; exit 1; }
    stage "$dir/root"
    cat > "$dir/PKGBUILD" <<PKG
pkgname=$NAME
pkgver=$VER
pkgrel=1
pkgdesc="$SUMMARY"
arch=('$cpu')
license=('MIT')
depends=('gtk4' 'librsvg' 'adwaita-icon-theme' 'gstreamer' 'gst-plugins-base' 'gst-plugins-good' 'gst-plugin-pipewire')
optdepends=('gst-plugins-ugly: H.264 MP4 video' 'gst-libav: AAC audio' 'xdg-desktop-portal: Wayland capture' 'libpulse: audio device fallback')
options=('!strip' '!debug')
package() {
    cp -a "\$startdir/root/." "\$pkgdir/"
}
PKG
    (cd "$dir" && PKGDEST="$out" PKGEXT=.pkg.tar.zst makepkg -f --nodeps)
}

# Checksums for the new files, keeping lines for files already on the release
sums() {
    local out="$1" file="$2" work tmp
    work="$(cd "$3" && pwd)"; tmp="$(mktemp)"
    cd "$out"
    rm -f "$file"
    sha256sum -- * > "$tmp"
    if [ -s "$work/old-sums.txt" ]; then
        tr -d '\r' < "$work/old-sums.txt" | awk 'NR==FNR {seen[$2]=1; next} !($2 in seen)' "$tmp" - > "$tmp.old"
        cat "$tmp.old" >> "$tmp"; rm -f "$tmp.old"
    fi
    cp "$tmp" "$file"; rm -f "$tmp"
}

block() { printf '### %s\n```bash\n' "$1"; shift; printf '%s\n' "$@"; printf '```\n\n'; }

# First file name in $ASSETS matching a pattern (empty if none)
find_asset() { grep -m1 -E "$1" <<<"$ASSETS" || true; }

install_block() {
    local v="${VER//./\\.}" exe zip deb zst rpm tgz
    exe="$(find_asset "^SnipRecorder-Setup-${v}\.exe$")"
    zip="$(find_asset "^SnipRecorder-${v}-portable\.zip$")"
    deb="$(find_asset "^${NAME}_${v}_.*\.deb$")"
    zst="$(find_asset "^${NAME}-${v}-.*\.pkg\.tar\.zst$")"
    rpm="$(find_asset "^${NAME}-${v}-.*\.rpm$")"
    tgz="$(find_asset "^${NAME}-${v}-linux-.*\.tar\.gz$")"

    printf '<!-- install:start -->\n## Install\n\n'
    if [ -n "$exe$zip" ]; then
        printf '## Windows 10 and 11\n\n'
        [ -z "$exe" ] || printf 'Download and run `%s`.\n\n' "$exe"
        [ -z "$zip" ] || printf 'Portable: unzip `%s` and run `SnipRecorder.exe`.\n\n' "$zip"
    fi
    printf '## Linux\n\nNeeds GTK 4.12 or newer.\n\n'
    [ -z "$deb" ] || block "Ubuntu 24.04+, Debian 13+, Mint 22+" "wget $URL/$deb" "sudo apt install ./$deb"
    # pacman -U on a web address wants a .sig file, so download first
    [ -z "$zst" ] || block "Arch, CachyOS, Manjaro" "curl -LO $URL/$zst" "sudo pacman -U ./$zst"
    [ -z "$rpm" ] || block "Fedora" "sudo dnf install $URL/$rpm"
    [ -z "$tgz" ] || block "Other distros (portable, install GTK 4 and GStreamer first)" \
        "wget $URL/$tgz" "tar -xzf $tgz" "./$NAME-$VER/$NAME"
    printf 'After installing a package, open Snip Recorder from the app menu or run `%s`.\n<!-- install:end -->\n' "$NAME"
}

# Swaps a marked block inside $1 with the file $3. Text outside the markers is kept.
replace_block() {
    awk -v s="<!-- $2:start -->" -v e="<!-- $2:end -->" -v f="$3" '
        $0==s {while ((getline line < f) > 0) print line; skip=1}
        !skip {print}
        $0==e {skip=0}' "$1"
}

notes() {
    VER="$1"; local tag="$2" repo="$3" out="$4" work="$5" dest="$6" body
    URL="$repo/releases/download/$tag"
    # Files being uploaded now, plus files already on the release
    ASSETS="$( { ls "$out"; cat "$work/existing.txt" 2>/dev/null || true; } | tr -d '\r' | sort -u)"
    install_block > "$work/install.md"
    : > "$work/changes.block"
    [ ! -s "$work/changes.md" ] || { echo '<!-- changes:start -->'; tr -d '\r' < "$work/changes.md"; echo; echo '<!-- changes:end -->'; } > "$work/changes.block"

    body="$work/body.md"
    if [ -s "$work/old.md" ]; then
        tr -d '\r' < "$work/old.md" > "$body"
        if grep -qx '<!-- install:start -->' "$body"; then
            replace_block "$body" install "$work/install.md" > "$body.new"
        else
            { cat "$work/install.md"; echo; cat "$body"; } > "$body.new"
        fi
        mv "$body.new" "$body"
        if [ -s "$work/changes.block" ] && grep -qx '<!-- changes:start -->' "$body"; then
            replace_block "$body" changes "$work/changes.block" > "$body.new"; mv "$body.new" "$body"
        fi
    else
        { cat "$work/install.md"; echo; cat "$work/changes.block"; } > "$body"
    fi
    cp "$body" "$dest"
}

main() {
    set -euo pipefail
    local cmd="$1"; shift
    "$cmd" "$@"
}
main "$@"
