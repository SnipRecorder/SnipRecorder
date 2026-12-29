#!/usr/bin/env bash
set -euo pipefail

APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$APP_DIR/build"
BIN_DIR="$HOME/.local/bin"
APPS_DIR="$HOME/.local/share/applications"
ICON_DIR="$HOME/.local/share/icons/hicolor/256x256/apps"
APP_ID="io.github.sniprecorder.SnipRecorder"

echo "==> Checking C++ build tools and dev libraries..."
MISSING=0

check_cmd() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "  [MISSING] $1"
        MISSING=1
    else
        echo "  [OK] $1"
    fi
}

check_pkg() {
    if ! pkg-config --exists "$1" >/dev/null 2>&1; then
        echo "  [MISSING] pkg-config: $1"
        MISSING=1
    else
        echo "  [OK] $1 ($(pkg-config --modversion "$1"))"
    fi
}

check_cmd g++
check_cmd cmake
check_cmd pkg-config
check_pkg gtk4
check_pkg gstreamer-1.0
check_pkg gio-2.0

if [ "$MISSING" -ne 0 ]; then
    echo ""
    echo "Install missing build dependencies for your distro:"
    if command -v apt >/dev/null 2>&1; then
        echo "  sudo apt install g++ cmake pkg-config libgtk-4-dev libgstreamer1.0-dev gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-pipewire gstreamer1.0-pulseaudio"
    elif command -v dnf >/dev/null 2>&1; then
        echo "  sudo dnf install gcc-c++ cmake pkgconf-pkg-config gtk4-devel gstreamer1-devel gstreamer1-plugins-base gstreamer1-plugins-good gstreamer1-plugins-ugly gstreamer1-plugin-openh264 pipewire-gstreamer"
    elif command -v pacman >/dev/null 2>&1; then
        echo "  sudo pacman -S gcc cmake pkgconf gtk4 gstreamer gst-plugins-base gst-plugins-good gst-plugins-ugly gst-libav gst-plugin-pipewire"
    elif command -v zypper >/dev/null 2>&1; then
        echo "  sudo zypper install gcc-c++ cmake pkg-config gtk4-devel gstreamer-devel gstreamer-plugins-base gstreamer-plugins-good gstreamer-plugins-ugly gstreamer-plugins-libav pipewire-spa-plugins"
    fi
    exit 1
fi

echo "==> Checking GStreamer encoders & crop plugin..."
gst-inspect-1.0 videocrop >/dev/null 2>&1 && echo "  [OK] videocrop" || echo "  [WARN] videocrop missing — region cropping on Wayland needs gstreamer1.0-plugins-good"
if gst-inspect-1.0 x264enc >/dev/null 2>&1; then
    echo "  [OK] x264enc (H.264 MP4)"
elif gst-inspect-1.0 openh264enc >/dev/null 2>&1; then
    echo "  [OK] openh264enc (H.264 MP4)"
elif gst-inspect-1.0 vp8enc >/dev/null 2>&1; then
    echo "  [WARN] H.264 encoder not found — using VP8/WebM (install gstreamer1.0-plugins-ugly/libav for MP4)"
fi

echo "==> Building native C++ binary..."
if [ -f "$BUILD_DIR/CMakeCache.txt" ] && ! grep -qF "CMAKE_HOME_DIRECTORY:INTERNAL=$APP_DIR" "$BUILD_DIR/CMakeCache.txt"; then
    echo "  Cleaning stale CMake cache from another path..."
    rm -rf "$BUILD_DIR"
fi
cmake -S "$APP_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$(nproc)"

echo "==> Installing launcher and desktop entry..."
mkdir -p "$BIN_DIR" "$APPS_DIR" "$ICON_DIR"
install -m 755 "$BUILD_DIR/snip-recorder" "$BIN_DIR/snip-recorder"

if [ -f "$APP_DIR/assets/logo.png" ]; then
    cp "$APP_DIR/assets/logo.png" "$ICON_DIR/$APP_ID.png"
fi

cat > "$APPS_DIR/$APP_ID.desktop" <<EOF
[Desktop Entry]
Name=Snip Recorder
Comment=Free, lightweight native screen recorder and snipping tool
Exec=$BIN_DIR/snip-recorder
Icon=$APP_ID
Terminal=false
Type=Application
Categories=AudioVideo;Recorder;Utility;
Keywords=screen;record;screenshot;snip;capture;
EOF

echo ""
echo "Build complete!"
echo "  Binary:   $BUILD_DIR/snip-recorder"
echo "  Run:      snip-recorder   (or ./run.sh)"
echo "  Shortcut: bind 'snip-recorder --toggle' in your desktop keyboard settings."
