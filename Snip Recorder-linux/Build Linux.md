# Building and Running Snip Recorder on Linux

This guide covers Linux build dependencies, compiling, installing, launching, and common terminal mistakes.

## Requirements

- A C++20 compiler (`g++`), CMake, and `pkg-config`
- GTK 4 development files
- GStreamer 1.0 development files and runtime plugins
- For screen capture, a supported X11 or Wayland desktop. Wayland capture may also require a working `xdg-desktop-portal` and PipeWire session.

### Install dependencies

Choose the command for your distribution.

**Ubuntu / Debian**

```bash
sudo apt install g++ cmake pkg-config libgtk-4-dev libgstreamer1.0-dev \
  gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-pipewire \
  gstreamer1.0-pulseaudio
```

**Arch / Archcraft**

```bash
sudo pacman -S gcc cmake pkgconf gtk4 gstreamer gst-plugins-base \
  gst-plugins-good gst-plugins-ugly gst-libav gst-plugin-pipewire
```

**Fedora**

```bash
sudo dnf install gcc-c++ cmake pkgconf-pkg-config gtk4-devel gstreamer1-devel \
  gstreamer1-plugins-base gstreamer1-plugins-good gstreamer1-plugins-ugly \
  gstreamer1-plugin-openh264 pipewire-gstreamer
```

**openSUSE**

```bash
sudo zypper install gcc-c++ cmake pkg-config gtk4-devel gstreamer-devel \
  gstreamer-plugins-base gstreamer-plugins-good gstreamer-plugins-ugly \
  gstreamer-plugins-libav pipewire-spa-plugins
```

## Build, install, and launch

From the repository root, enter the Linux project directory and run the build script:

```bash
cd "Snip Recorder-linux"
chmod +x build.sh run.sh
./build.sh
```

`build.sh` checks dependencies, builds the Release binary, installs the launcher to `~/.local/bin/snip-recorder`, and adds a desktop entry and icon under `~/.local/share`. It then launches the app. The resulting binary is `build/snip-recorder`.

If your terminal is already in `Snip Recorder-linux`, do not run the `cd` command again; just use:

```bash
./build.sh
```

The build script accepts application arguments and forwards them when launching. For example, `./build.sh --toggle` builds and then invokes the app's toggle option.

## Run without rebuilding

After a successful build, run the app from the Linux project directory:

```bash
./run.sh
```

Or launch the installed app from any directory:

```bash
snip-recorder
```

To use the command-line toggle (for example, from a desktop keyboard shortcut):

```bash
snip-recorder --toggle
```

## Build manually with CMake

To compile without using the install-and-launch script, run these commands from `Snip Recorder-linux`:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/snip-recorder
```

## Troubleshooting

- **`cd: no such file or directory: Snip Recorder-linux`** — you are probably already in that directory. Run `./build.sh` without `cd`.
- **`build.sh: No such file or directory`** — check the current directory with `pwd`; enter `Snip Recorder-linux` from the repository root before running the script.
- **A command contains `^[[200~`** — this is a terminal bracketed-paste marker that was included in the pasted text. Clear the prompt and type the command without the marker or shell prompt symbols.
- **The command ends in `~`, such as `./build.sh~`** — remove the trailing tilde; the command should be `./build.sh`.
- **The build script reports missing development packages** — install the distro packages above and rerun `./build.sh`.
- **H.264 encoding or region cropping is unavailable** — ensure the GStreamer `ugly`/`libav` and `good` plugins are installed. The app can fall back to VP8/WebM when an H.264 encoder is unavailable.
