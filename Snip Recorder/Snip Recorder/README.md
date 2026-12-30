<p align="center">
  <img src="logo.png" width="128" alt="Snip Recorder logo">
</p>

<h1 align="center">Snip Recorder</h1>

<p align="center">
  A free, lightweight screen recorder and snipping tool for Windows, built with C#, .NET 10 and WinUI 3.<br>
  Select any area, record it with system sound and microphone, trim it, and save.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D4" alt="Windows 10 and 11">
  <img src="https://img.shields.io/badge/.NET-10-512BD4" alt=".NET 10">
  <img src="https://img.shields.io/badge/UI-WinUI%203-424A7A" alt="WinUI 3">
  <a href="LICENSE.txt"><img src="https://img.shields.io/badge/license-MIT-green" alt="MIT license"></a>
</p>

## Contents

[Features](#features) · [Download](#download) · [Requirements](#requirements) · [Build and run](#build-and-run) · [Installer](#build-the-windows-installer) · [Usage](#how-to-record-your-screen) · [FAQ](#faq) · [Project structure](#project-structure) · [Contributing](#contributing) · [License](#license)

## Features

- **Region screen recording** to MP4 (H.264) at 30 or 60 fps
- **Screenshot snipping** that copies to the clipboard and saves as PNG
- **Visible selection border**, both while selecting and while recording
- **Quality presets:** Standard (6 Mbps), High (14 Mbps) and Ultra (28 to 100 Mbps, adjustable)
- **Video editor:** trim, split and delete clips, undo, change speed (0.5× to 4×) and volume
- **Fades:** drag the dots in the top corners of a clip to fade picture and sound in or out
- **Add audio:** import or drop a music or voice file, with full waveform, split, move, trim, volume and fades; zoomable timeline with time ruler
- **Show or hide** the app window in recordings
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

- Windows 10 version 2004 or later, or Windows 11 (x64)
- Visual Studio 2026 with the **.NET desktop** and **WinUI application development** workloads
- Microsoft Visual C++ Redistributable (x64)

## Build and run

```bash
git clone https://github.com/InterCentury/Snip-Recorder.git
```

Then double-click `build.cmd`, or open `SnipRecorder.slnx` in Visual Studio, choose **x64** and press **F5**. NuGet packages restore automatically.

To change the logo, replace both `logo.png` and `logo.ico` beside `SnipRecorder.csproj`.

## Build the Windows installer

1. Install [Inno Setup](https://jrsoftware.org/isdl.php) and the Visual Studio workloads listed above.
2. Double-click `build-setup.cmd` and enter a version such as `v.1.2.3`.
3. Find the setup `.exe` and the portable `.zip` in the `setup-bin` folder.

The setup uses `logo.png` (or `logo.ico`) as its icon and installs the Visual C++ Runtime if it is missing. The portable zip needs that runtime already installed.

## How to record your screen

1. Click **New snip** or press `Ctrl+Alt+S`.
2. Pick **Screenshot** or **Video**, then drag over the area you want.
3. For video, click **Start**. Click **Stop** or press the shortcut to finish.
4. Drag the timeline handles to trim. **Split** cuts at the playhead and **Delete** removes the selected clip. Drag the corner dots to fade, and use **Add audio** or drop a file to add sound.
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
The border never does. The app window is left out unless you set **App window in video** to **Show**.

**How do I change the screenshot shortcut?**
Open the **More** tab, then under **Shortcut** click **Change** and press a new key combination. Letters and numbers need Ctrl, Alt or Win.

**Does it support multiple monitors?**
Yes. Select on any screen, or click **All screens**. A dragged selection stays within one screen. Videos larger than 4096×2304 are scaled down.

## Project structure

| File | Purpose |
|---|---|
| `MainWindow.xaml(.cs)` | Main window and app flow |
| `RegionOverlay.cs` | Area selection |
| `RecordingFrame.cs` | Border shown while recording |
| `Monitors.cs` | Multi-monitor handling |
| `AudioMixer.cs` | System and microphone audio |
| `Timeline.cs` | Editing timeline |
| `Exporter.cs` | Renders cuts, speed, fades and audio |
| `Ui.cs` | Shared UI helpers and settings |
| `installer/` | Inno Setup script and icon generator |

## Contributing

Bug reports and ideas are welcome in [Issues](https://github.com/InterCentury/Snip-Recorder/issues). To contribute code:

1. Fork the repository and create a branch.
2. Make your change and check that `build.cmd` succeeds.
3. Open a pull request that describes what changed and why.

## Built with

[WinUI 3](https://learn.microsoft.com/windows/apps/winui/winui3/) and [ScreenRecorderLib](https://github.com/sskodje/ScreenRecorderLib).

## License

[MIT](LICENSE.txt). Source code: https://github.com/InterCentury/Snip-Recorder
