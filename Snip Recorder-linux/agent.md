# Snip Recorder (Linux) — Agent & Developer Guide

> **CRITICAL RULE:** **NEVER modify anything inside `../Snip Recorder/` (the Windows C#/WinUI 3 app).** All Linux changes, builds, assets, and docs belong strictly inside `Snip Recorder-linux/`.

---

## 1. Project Overview

**Snip Recorder (Linux)** is a native **C++20 + GTK 4 + GStreamer 1.0** port of the Windows **Snip Recorder** app (`../Snip Recorder/`), preserving the exact dark Material 3 UI, 8 tonal color themes, and feature set across Wayland and X11 Linux desktops.

- **App ID:** `io.github.sniprecorder.SnipRecorder` (`SNIP_APP_ID` in `CMakeLists.txt`)
- **Language / Standard:** C++20 (`CMAKE_CXX_STANDARD 20`)
- **GUI Toolkit:** GTK 4 (`gtk4`) using CSS styling + native GPU `GtkWidget::snapshot()` (`Graphene` / `Gsk`) — **no `cairo` drawing callbacks**
- **Media / Capture:** GStreamer 1.0 (`gstreamer-1.0`), `gio-2.0`, `gio-unix-2.0`, PipeWire (`pipewiresrc`), PulseAudio (`pulsesrc`), `ximagesrc` (X11), and `xdg-desktop-portal` (`ScreenCast` & `Screenshot`)
- **Runtime Config & Tokens:**
  - Settings: `~/.config/snip-recorder/settings.conf` (respects `$XDG_CONFIG_HOME`)
  - Wayland ScreenCast permission token: `~/.config/snip-recorder/portal_token.txt`

---

## 2. Repository & Directory Structure

```text
SnipRecorder/
├── Snip Recorder/                  # Windows C#/WinUI 3 version — DO NOT TOUCH
└── Snip Recorder-linux/            # Linux native C++20 version (all work goes here)
    ├── agent.md                    # This guide
    ├── CMakeLists.txt              # CMake build config (links gtk4, gstreamer-1.0, gio-2.0, gio-unix-2.0)
    ├── README.md                   # User-facing build, install, and usage docs
    ├── build.sh                    # Checks deps, builds Release binary, installs to ~/.local/bin & desktop entry
    ├── run.sh                      # Builds if needed and runs build/snip-recorder
    ├── assets/
    │   └── logo.png                # Copied from Windows repo so Windows folder stays untouched
    ├── build/                      # CMake build output (gitignored / generated)
    └── src/
        ├── main.cpp                # GtkApplication entry point, single-instance & --toggle CLI flag
        ├── ui.hpp / ui.cpp         # Settings persistence, 8 tonal themes, dynamic CSS, shared UI builders
        ├── monitors.hpp / .cpp     # GDK 4 monitor enumeration, logical/scale bounds, is_wayland()
        ├── audio_mixer.hpp / .cpp  # Mic & system sound toggles, pw-dump/pactl discovery, live 28-bar meter
        ├── region_overlay.hpp/.cpp # Screen capture + dimmed drag-to-select overlay + floating toolbar
        ├── recording_frame.hpp/.cpp# Click-through dashed accent border around active recording area
        ├── recorder.hpp / .cpp     # GStreamer recording pipelines, Wayland portal flow, trim/mute export
        ├── timeline.hpp / .cpp     # Video editor thumbnail filmstrip, trim handles, playhead, seek
        └── window.hpp / .cpp       # Main window (title bar, Capture/More/Theme tabs, Record, Result views)
```

---

## 3. Architecture & File Responsibilities

### `src/main.cpp`
- Initializes GStreamer (`gst_init`) and creates a single-instance `GtkApplication` (`SNIP_APP_ID`) with `G_APPLICATION_HANDLES_COMMAND_LINE`.
- Supports `--toggle` / `-t`: activates/brings up `MainWindow` and calls `MainWindow::toggle_hotkey()` (starts a new snip, or stops an active recording). This allows users to bind `snip-recorder --toggle` in Wayland desktop keyboard settings.

### `src/ui.hpp` & `src/ui.cpp`
- **`Settings` (`settings()`):** Persists `video`, `mic`, `sound`, `cursor`, `fps` (30/60), `theme` (0–7), `quality` (0 Standard 6 Mbps, 1 High 14 Mbps, 2 Ultra 28–100 Mbps), `ultra_mbps`, `countdown` (0/3/5/10), `mic_volume`, `system_volume`, `mic_id`, `speaker_id`, `hot_mods`, `hot_key`, `folder` in `settings.conf`.
- **`Palette` (`palette()`):** Implements the 8 tonal Material 3 dark palettes (`Prism`, `Ember`, `Aurora`, `Ocean`, `Sakura`, `Mono`, `Matrix`, `Sunset`) by mixing the theme seed color with `#FFFFFF`, `#000000`, `#101114`, `#1C1D21`, `#292A2F`, `#43444B`, `#E8E7EC`, `#A9A8B0`.
- **Dynamic CSS (`Palette::install_css()`):**
  - Styles `.app-root`, `.card`, `.tabs-bar`, `button.pill`, `button.pill.active` (morphs corner radius 20px → 12px), `button.pill.mode-tile` (36px → 20px), `button.win-dot` (traffic lights), `button.swatch-btn`, sliders (`scale`), dropdowns, and scrollbars.
  - **CRITICAL CSS RULE:** Dark window background MUST use `window:not(.snip-overlay):not(.snip-frame)`. Overlay/border windows use `window.snip-overlay, window.snip-overlay.background, window.snip-frame, window.snip-frame.background { background: transparent; background-color: transparent; background-image: none; border: none; box-shadow: none; }`. Never use `window.snip-overlay > *` (that would strip styling from `.floating-bar` and pill buttons inside the overlay).

### `src/monitors.hpp` & `src/monitors.cpp`
- Uses `gdk_display_get_monitors()` to enumerate monitors, logical bounds, and integer `scale` factor, sorted by `(x, y)`.
- `is_wayland()` checks `G_OBJECT_TYPE_NAME(gdk_display_get_default())` for `"Wayland"`.

### `src/region_overlay.hpp` & `src/region_overlay.cpp`
- **Capture before overlay (`capture_screen_async`):**
  - On X11 (`!is_wayland()`): runs `ximagesrc num-buffers=1 show-pointer=false ! videoconvert ! pngenc ! filesink`.
  - On Wayland (`is_wayland()`): attempts `org.freedesktop.portal.Screenshot` (`interactive=false`).
  - **CRITICAL WAYLAND RULE:** NEVER fall back to `ximagesrc` when `is_wayland()` is true! On XWayland (`DISPLAY=:0`), `ximagesrc` succeeds and writes an all-black PNG (`mean RGB ≈ 0`), turning the selection overlay solid black.
- **Transparent fallback & Screenshot grab:**
  - When `Screenshot` portal declines (`code=2`, normal on GNOME 50 for non-interactive calls), `open_overlay()` receives an empty path (`texture == nullptr`), calls `gtk_window_maximize()` (NOT `fullscreen()`, because GNOME Mutter puts an opaque black backdrop behind fullscreen transparent windows), and renders a light translucent dim (`alpha = 0.22`) over the live desktop.
  - Selection rectangle leaves the chosen area clear and draws a **1px white outer border + 3px accent inner border** via `SnipSelCanvas` (`GtkWidget::snapshot()`).
  - Floating top toolbar lets the user toggle `Screenshot` / `Video`, `30 fps` / `60 fps`, `Standard` / `High` / `Ultra`, `Full screen`, `All screens` (when >1 monitor), or `✕` / `Esc`.
  - In **Screenshot** mode when `pixbuf == nullptr` on Wayland, `crop_and_finish()` closes the overlay first, waits 120 ms, then calls `capture_wayland_single_frame_png()` to grab 1 cropped frame via `ScreenCast` + `pipewiresrc` + `videocrop` + `pngenc`.

### `src/recording_frame.hpp` & `src/recording_frame.cpp`
- Displays a dashed accent outline (`thick=3`, `dash=14`, `gap=6`) around the active recording region using `SnipBorderWidget` (`GtkWidget::snapshot()`).
- Sets an empty `cairo_region_t` input region via `gdk_surface_set_input_region()` so all mouse clicks pass through to underlying windows.
- On Wayland, uses `gtk_window_maximize()` (not `fullscreen()`) and offsets the border **3px outside** the cropped region (`bx - 3`, `by - 3`, `bw + 6`, `bh + 6`) so the border stays visible on screen while recording but is cropped out of the saved video by `videocrop`.

### `src/audio_mixer.hpp` & `src/audio_mixer.cpp`
- Manages `Microphone` (`input`) and `System sound` (`monitor`) channels with toggle pills, device dropdowns, volume sliders (`0–100%`), status text (`Off`, `Device unavailable`, `Receiving audio`, `No sound`), and a custom `SnipMeter` widget (`28` rounded bars via `GtkWidget::snapshot()`).
- **Device discovery:** Parses `pw-dump` JSON (`PipeWire:Interface:Node`, `media.class` = `Audio/Source` or `Audio/Sink` + `.monitor`) first, falling back to `pactl` when `pw-dump` is unavailable. (Important: Ubuntu minimal/PipeWire systems may not have `pactl` installed.)
- Monitors live levels at 50 ms intervals via `pulsesrc ! audioconvert ! level ! fakesink` only while the mixer is visible/mapped; locks device dropdowns during active recording.

### `src/recorder.hpp` & `src/recorder.cpp`
- **Codec detection (`detect_codec_profile()`):** Prefers H.264/AAC MP4 (`x264enc`/`openh264enc`/`vaapih264enc`/`nvh264enc` + `avenc_aac`/`faac`/`voaacenc` + `mp4mux`), falling back to VP8/VP9 + Opus/Vorbis + `webmmux`.
- **CRITICAL GSTREAMER RULES:**
  1. `h264parse` (from `gstreamer1.0-plugins-bad`) may NOT be installed even when `x264enc` (`plugins-ugly`) is installed — only append `! h264parse` if `has_element("h264parse")` is true.
  2. Never put two consecutive `video/x-raw` capsfilters in `gst_parse_launch` (causes `not-linked (-1)`). Combine `format=I420,framerate=<fps>/1` (and optional `width`/`height`) into one capsfilter.
  3. On GStreamer 1.24+/1.28+, `videoconvert` advertises `DMA_DRM` on its sink pad. Putting `pipewiresrc ! queue ! videoconvert` without `! video/x-raw` causes PipeWire to negotiate `DMA_DRM` into `videocrop` and fail with **`not-linked (-1)`**. Always place `! video/x-raw` right after `pipewiresrc` to request CPU-readable `SystemMemory` frames, and keep the automatic **GL DMABuf fallback** (`glupload ! glcolorconvert ! gldownload ! video/x-raw`) if a driver fails before receiving the first buffer.
- **Wayland ScreenCast Portal Flow (OBS Studio pattern):**
  1. `CreateSession` → `SelectSources` (`types=1`, `persist_mode=2`, plus `restore_token` loaded from `~/.config/snip-recorder/portal_token.txt`) → `Start` (saves new `restore_token`, reads `streams[0]` `node_id` and `props["size"]` for proportional `videocrop` scaling).
  2. Calls `OpenPipeWireRemote` to obtain an authorized Unix FD (`pipewire_fd_`) and passes `fd=<fd>` + `path=<node_id>` to `pipewiresrc`.
  3. Crops the full-screen PipeWire stream with `videocrop left=... right=... top=... bottom=...` (clamped and kept even for H.264/VP8), caps resolution at `4096×2304`, mixes active `pulsesrc` audio streams (`do-timestamp=true provide-clock=false`) via `audiomixer`, and fires `on_started` so the UI timer begins only after recording actually starts.
- **Export (`export_video()`):** Copies the file directly if untrimmed and unmuted; otherwise trims/mutes via GStreamer (`decodebin` + accurate seek + re-encode).

### `src/timeline.hpp` & `src/timeline.cpp`
- Renders a 10-frame thumbnail strip (extracted asynchronously via `decodebin ! videoconvert ! videoscale ! gdkpixbufsink`), dimmed cut overlays, 3px accent trim box, rounded left/right drag grips, playhead, and time readout (`pos / Start / End / Length`).

### `src/window.hpp` & `src/window.cpp`
- Reproduces the 3-page Windows flow:
  - **Home:** Custom title bar (22×22 `logo.png` via `GtkImage`, `GitHub` pill, gold/green/red window dots), `Capture` / `More` / `Theme` tabs, `Screenshot`/`Video` morphing tiles, fps/quality/Ultra bitrate slider + 1080p/2K/4K quick-picks, countdown, cursor toggle, monitor summary, `AudioMixer`, shortcut listener, folder picker, 4×2 theme grid, and pinned `New snip` CTA.
  - **Record:** `00:00` clock, `Start` / `Pause` / `Stop` / `Cancel`, shared `AudioMixer`, and `RecordingFrame`.
  - **Result:** Image/video preview (`GtkMediaFile`), `Timeline` + `Play`/`Set start`/`Set end`/`Reset trim`, `Save`, `Save as`, `Mute audio`, `Show in folder` (`org.freedesktop.FileManager1` DBus highlight), `New snip`, `Back`.

---

## 4. Build, Install & Dependencies

### Ubuntu / Debian
```bash
sudo apt install g++ cmake pkg-config libgtk-4-dev libgstreamer1.0-dev \
  gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-pipewire \
  gstreamer1.0-pulseaudio
```

### Build & Run
```bash
cd "Snip Recorder-linux"
./build.sh      # Configures Release build, compiles build/snip-recorder, installs ~/.local/bin/snip-recorder + .desktop
./run.sh        # Runs build/snip-recorder (builds first if missing)
```
> **Note:** `build.sh` uses `install -m 755` (atomic replace) instead of `cp` so rebuilding while `snip-recorder` is running does not fail with `Text file busy`.

---

## 5. Rules & Pitfalls for Future Agents

1. **Never edit `../Snip Recorder/`.** Only touch files in `Snip Recorder-linux/`.
2. **Never add Python or `gi-cairo` dependencies back.** The app is pure C++20 + GTK 4 (`GtkWidget::snapshot()`).
3. **Never use `gtk_window_fullscreen()` on transparent Wayland overlays without an opaque texture.** GNOME Mutter paints an opaque black backdrop behind fullscreen transparent windows; use `gtk_window_maximize()` instead.
4. **Never use `ximagesrc` when `is_wayland()` is true.** XWayland captures black frames.
5. **Keep `G_CALLBACK(...)` macros clean in C++.** Avoid unparenthesized commas inside C++ lambdas passed directly to `G_CALLBACK(...)` (split `double a = 1, b = 2;` onto separate lines), or GCC will treat them as extra macro arguments.
6. **Always pass `video/x-raw` right after `pipewiresrc` (with `glupload ! glcolorconvert ! gldownload` fallback)** so GStreamer 1.24+/1.28+ `videoconvert` does not negotiate `DMA_DRM` into `videocrop` and fail with `not-linked (-1)`.
7. **Keep `build.sh` multi-distro friendly** (`apt`, `dnf`, `pacman`, `zypper` hints) and test compilation with `cmake --build build -j$(nproc)` after every C++ change.
8. **Current status & next checks:**
   - Binary compiles cleanly and installs to `~/.local/bin/snip-recorder`.
   - Wayland `SelectionOverlay` black-screen fix and `pipewiresrc` `not-linked (-1)` + GL DMABuf fallback are compiled in; end-to-end interactive Wayland recording/screenshot verification on the user's live session should be confirmed first before packaging (e.g., AppImage or Flatpak if full distro bundling is requested).
