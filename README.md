<p align="center">
  <img src="https://github.com/SnipRecorder/SnipRecorder/blob/main/Snip%20Recorder/Snip%20Recorder/logo.png?raw=true" width="128" alt="Snip Recorder logo">
</p>

<h1 align="center">Snip Recorder</h1>

<p align="center">
  A free, lightweight screen recorder and snipping tool for <strong>Windows</strong> and <strong>Linux</strong>.<br>
  Built with C#, .NET 10, and WinUI 3 on Windows, and native C++20, GTK 4, and GStreamer 1.0 on Linux.<br>
  Select any area, record it with system sound and microphone, trim it, and save.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20%7C%20Linux%20(X11%20%26%20Wayland)-0078D4" alt="Windows 10, 11 and Linux">
  <img src="https://img.shields.io/badge/.NET-10-512BD4" alt=".NET 10">
  <img src="https://img.shields.io/badge/UI-WinUI%203%20%7C%20GTK%204-424A7A" alt="WinUI 3 and GTK 4">
  <img src="https://img.shields.io/badge/Linux-C%2B%2B20%20%2B%20GStreamer-1793D1" alt="Linux C++20 and GStreamer">
  <a href="LICENSE.txt"><img src="https://img.shields.io/badge/license-MIT-green" alt="MIT license"></a>
</p>

## Contents

[Features](#features) · [Download](#download) · [Requirements](#requirements) · [Build and run](#build-and-run) · [Installer](#build-the-windows-installer) · [Usage](#how-to-record-your-screen) · [FAQ](#faq) · [Project structure](#project-structure) · [Contributing](#contributing) · [License](#license)


![Alt text](https://github.com/SnipRecorder/SnipRecorder/blob/main/preview.png?raw=true)

## Features

- **Region screen recording** to MP4 (H.264) at 30 or 60 fps
- **Screenshot snipping** that copies to the clipboard and saves as PNG
- **Visible selection border**, both while selecting and while recording
- **Quality presets:** Standard (6 Mbps), High (14 Mbps) and Ultra (28 to 100 Mbps, adjustable)
- **Video trimmer** with thumbnail timeline, drag handles and playhead
- **System audio and microphone** recording with device selection, volume sliders and live level meters
- **Custom global keyboard shortcut** (default `Ctrl+Alt+S`)
- **Default save folder**, or choose a location each time
- **Multi-monitor support:** record a region on any screen, one full screen, or all screens
- **Mute audio** before saving a recording
- **Countdown timer** and option to hide the mouse pointer
- **Eight color themes** with a dark interface

## Download

Get the installer or portable zip from the [Releases page](https://github.com/InterCentury/Snip-Recorder/releases).

## Requirements

### Windows
- Windows 10 version 2004 or later, or Windows 11 (x64)
- Visual Studio 2026 with the **.NET desktop** and **WinUI application development** workloads
- Microsoft Visual C++ Redistributable (x64)

### Linux (X11 & Wayland)
- C++20 compiler (`g++`), `cmake`, `pkg-config`
- GTK 4 (`gtk4`), GStreamer 1.0 (`gstreamer-1.0`, `base`/`good`/`ugly`/`libav`), PipeWire (`pipewire`), PulseAudio (`pulsesrc`), and `xdg-desktop-portal` (for Wayland)

## Build and run

```bash
git clone https://github.com/InterCentury/Snip-Recorder.git
```

### Windows

Double-click `build.cmd`, or open `SnipRecorder.slnx` in Visual Studio, choose **x64** and press **F5**. NuGet packages restore automatically.

To change the logo, replace both `logo.png` and `logo.ico` beside `SnipRecorder.csproj`.

### Linux

Install dependencies for your distribution:

- **Ubuntu / Debian:**
  ```bash
  sudo apt install g++ cmake pkg-config libgtk-4-dev libgstreamer1.0-dev \
    gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
    gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-pipewire \
    gstreamer1.0-pulseaudio
  ```
- **Arch / Archcraft:**
  ```bash
  sudo pacman -S gcc cmake pkgconf gtk4 gstreamer gst-plugins-base gst-plugins-good gst-plugins-ugly gst-libav gst-plugin-pipewire
  ```
- **Fedora:**
  ```bash
  sudo dnf install gcc-c++ cmake pkgconf-pkg-config gtk4-devel gstreamer1-devel gstreamer1-plugins-base gstreamer1-plugins-good gstreamer1-plugins-ugly gstreamer1-plugin-openh264 pipewire-gstreamer
  ```
- **openSUSE:**
  ```bash
  sudo zypper install gcc-c++ cmake pkg-config gtk4-devel gstreamer-devel gstreamer-plugins-base gstreamer-plugins-good gstreamer-plugins-ugly gstreamer-plugins-libav pipewire-spa-plugins
  ```

Then build, install, and run:

```bash
cd "Snip Recorder-linux"
chmod +x build.sh run.sh
./build.sh
./run.sh
```

`build.sh` compiles the Release binary (`build/snip-recorder`) and installs `~/.local/bin/snip-recorder` along with a desktop entry and icon. On Wayland (or custom X11 WMs like Openbox), bind `snip-recorder --toggle` in your desktop keyboard shortcuts to trigger/stop snips globally. See [`Snip Recorder-linux/README.md`](Snip%20Recorder-linux/README.md) for more details.

## Build the Windows installer

1. Install [Inno Setup](https://jrsoftware.org/isdl.php) and the Visual Studio workloads listed above.
2. Double-click `build-setup.cmd` and enter a version such as `v.1.2.3`.
3. Find the setup `.exe` and the portable `.zip` in the `setup-bin` folder.

The setup uses `logo.png` (or `logo.ico`) as its icon and installs the Visual C++ Runtime if it is missing. The portable zip needs that runtime already installed.

## How to record your screen

1. Click **New snip** or press `Ctrl+Alt+S`.
2. Pick **Screenshot** or **Video**, then drag over the area you want.
3. For video, click **Start**. Click **Stop** or press the shortcut to finish.
4. Drag the timeline handles to trim the clip.
5. Click **Save**, or **Save as** to pick another location.

Minimize the window to keep the shortcut active.

## Recommended Ultra bitrate (60 fps)

| Resolution | Bitrate |
|---|---|
| 1080p | 28 Mbps |
| 2K (1440p) | 40 Mbps |
| 4K | 70 Mbps |

## FAQ

**Can it record only part of the screen?**
Yes. Drag to select any region, or click **Full screen**.

**Does the recording border appear in the video?**
No. The border and the app window are excluded from capture.

**How do I change the screenshot shortcut?**
Open the **More** tab, then under **Shortcut** click **Change** and press a new key combination. Letters and numbers need Ctrl, Alt or Win.

**Does it support multiple monitors?**
Yes. Select on any screen, or click **All screens**. A dragged selection stays within one screen. Videos larger than 4096×2304 are scaled down.

## Project structure

### Windows (`Snip Recorder/`)

| File | Purpose |
|---|---|
| `MainWindow.xaml(.cs)` | Main window and app flow |
| `RegionOverlay.cs` | Area selection |
| `RecordingFrame.cs` | Border shown while recording |
| `Monitors.cs` | Multi-monitor handling |
| `AudioMixer.cs` | System and microphone audio |
| `Timeline.cs` | Trim timeline |
| `Ui.cs` | Shared UI helpers and settings |
| `installer/` | Inno Setup script and icon generator |

### Linux (`Snip Recorder-linux/`)

| File | Purpose |
|---|---|
| `CMakeLists.txt` | C++20 CMake build configuration |
| `build.sh` / `run.sh` | Dependency check, Release build, and launcher |
| `src/main.cpp` | `GtkApplication` entry point and `--toggle` CLI flag |
| `src/window.cpp` | Main window, tabs, recording controls, and result view |
| `src/region_overlay.cpp` | Screen capture and selection overlay (X11 & Wayland) |
| `src/recording_frame.cpp` | Click-through dashed recording border |
| `src/monitors.cpp` | Multi-monitor enumeration and Wayland/X11 detection |
| `src/audio_mixer.cpp` | PipeWire/PulseAudio device discovery and live meters |
| `src/recorder.cpp` | GStreamer recording pipelines and trim/mute export |
| `src/timeline.cpp` | Video trimmer filmstrip and playhead |
| `src/ui.cpp` | Settings persistence, 8 tonal themes, and GTK 4 CSS |

## Contributing

Bug reports and ideas are welcome in [Issues](https://github.com/InterCentury/Snip-Recorder/issues). To contribute code:

1. Fork the repository and create a branch.
2. Make your change and check that `build.cmd` (Windows) or `./build.sh` (Linux) succeeds.
3. Open a pull request that describes what changed and why.

## Built with

- **Windows:** [WinUI 3](https://learn.microsoft.com/windows/apps/winui/winui3/) and [ScreenRecorderLib](https://github.com/sskodje/ScreenRecorderLib)
- **Linux:** [GTK 4](https://gtk.org/), [GStreamer 1.0](https://gstreamer.freedesktop.org/), and PipeWire / `xdg-desktop-portal`

## License

[MIT](LICENSE.txt). Source code: https://github.com/InterCentury/Snip-Recorder
