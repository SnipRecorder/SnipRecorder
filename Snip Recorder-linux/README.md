# Snip Recorder for Linux (Native C++20 + GTK 4 + GStreamer)

A lightweight, **native compiled C++20** screen recorder and snipping tool for Linux — **no Python, Node, or Electron runtime required**. Uses **GTK 4** (native `snapshot()` rendering, zero `cairo` Python bridge), **GStreamer 1.0**, and **PipeWire / `xdg-desktop-portal`**.

## Features

- **Dark Material 3 UI** matching the Windows app with 8 tonal color themes (`Prism`, `Ember`, `Aurora`, `Ocean`, `Sakura`, `Mono`, `Matrix`, `Sunset`)
- **Screenshot & Video capture** — region drag, full screen, or all screens with dimmed overlay, accent border, and white outer edge
- **True region recording on Wayland & X11** — crops the PipeWire stream with `videocrop` on Wayland (`ximagesrc` coordinates on X11)
- **Visible dashed recording border** (`RecordingFrame`) around the active selected section while recording, with click-through input region
- **PNG clipboard copy** for screenshots
- **30 / 60 fps**, **Standard (6 Mbps)** / **High (14 Mbps)** / **Ultra (28–100 Mbps)** quality presets with 1080p/2K/4K quick-picks
- **H.264 MP4** encoding when `x264enc`/`openh264enc` is available (automatic VP8/WebM fallback)
- **System sound & Microphone mixer** with device pickers, volume sliders, live 28-bar level meters, and device locking during recording
- **Countdown timer** (Off / 3s / 5s / 10s) and **Show/Hide mouse pointer**
- **Trim timeline** with filmstrip thumbnails, drag handles, playhead, seek, **Mute audio**, **Save**, **Save as**, default save folder, and **Show in folder**
- **Single-instance CLI toggle** (`snip-recorder --toggle`) for binding a global shortcut on any desktop environment

## Build & Install

```bash
cd "Snip Recorder-linux"
chmod +x build.sh run.sh
./build.sh
```

`build.sh` checks your dev dependencies (printing the exact install command for `apt`, `dnf`, `pacman`, or `zypper` if anything is missing), compiles `build/snip-recorder` in Release mode, and installs:
- `~/.local/bin/snip-recorder`
- `~/.local/share/applications/io.github.sniprecorder.SnipRecorder.desktop`
- App icon in `~/.local/share/icons/hicolor/256x256/apps/`

### Ubuntu / Debian dependencies

```bash
sudo apt install g++ cmake pkg-config libgtk-4-dev libgstreamer1.0-dev \
  gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-pipewire \
  gstreamer1.0-pulseaudio
```

## Run

```bash
./run.sh
# or after install:
snip-recorder
```

## Global shortcut on Wayland

Bind `snip-recorder --toggle` to `Ctrl+Alt+S` (or any combination) in your desktop's Keyboard Shortcuts settings.
