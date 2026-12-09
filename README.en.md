# Klak

**Typewriter sounds for Linux** is a C and GTK 4 application for Wayland. It plays sounds as you type, includes several sound themes, and can automatically correct words typed with the wrong English or Russian keyboard layout.

[Русская версия](README.md)

![Klak window showing playback controls, volume, and the selected sound theme](docs/images/klak-ui.png)

## Features

- Sounds for regular keys, Space, Enter, and Backspace.
- Six themes, including CC0 typewriter, mechanical-key, and Cherry KC 1000 recordings.
- Install custom themes from a folder.
- Launch automatically when you sign in.
- Start minimized to the tray when a system tray is available.
- Remember sound state, volume, theme, and startup options between sessions.
- GTK 4 control window, volume slider, and system tray icon.
- Automatic English/Russian layout correction through IBus in the RPM build.
- Wayland support with PulseAudio or PipeWire-Pulse.

## Downloads

Get the latest files from the [latest release](https://github.com/ghostofspirit/klak/releases/latest):

- [RPM for Fedora 44, x86_64](https://github.com/ghostofspirit/klak/releases/latest/download/klak-0.2.0-1.fc44.x86_64.rpm)
- [Flatpak bundle](https://github.com/ghostofspirit/klak/releases/latest/download/klak-0.2.0.flatpak)
- [Source tar.gz with original sounds and themes](https://github.com/ghostofspirit/klak/releases/latest/download/klak-0.2.0-source.tar.gz)

### Install

Install the RPM with your graphical package manager or run:

```sh
sudo dnf install ./klak-0.2.0-1.fc44.x86_64.rpm
```

Or install the Flatpak bundle:

```sh
flatpak install --user --bundle ./klak-0.2.0.flatpak
```

The user must have permission to read keyboard events. If Klak reports an access error, add your account to the `input` group:

```sh
sudo usermod -aG input "$USER"
```

Then log out of your desktop session and log back in. Membership in the `input` group allows user applications to read input-device events.

On GNOME, the **AppIndicator and KStatusNotifierItem Support** extension may be needed to show the tray icon. KDE Plasma provides StatusNotifier support through the desktop shell.

## Keyboard layout correction

The **Klak Layout Switcher** IBus engine is installed with the RPM. After installing, log out and back in, then open **Settings → Keyboard → Input Sources** and add the Klak source.

The engine checks each word against the Hunspell `en_US` and `ru_RU` dictionaries when you type a space or punctuation. It switches layouts only when the original word is not found and its counterpart in the other layout is found. Unknown names, technical terms, and slang are left unchanged. The Flatpak cannot install a host IBus input source.

## Sound themes

Six themes are included: Vintage Typewriter, Soft Office, Crisp Click, Live Typewriter, Cherry KC 1000, and Soft UI Click. The last three use free CC0 recordings. Authors, download pages, and license details are listed in [SOURCES.md](SOURCES.md); the original recordings are included in the source archive.

### Create a theme

Create a uniquely named folder containing `theme.ini` and these four required WAV files:

```text
my-theme/
├── theme.ini
├── key.wav
├── space.wav
├── enter.wav
└── backspace.wav
```

`key.wav` is the regular keystroke, `space.wav` is Space, `enter.wav` is Enter, and `backspace.wav` is Backspace. All four files are required even if you add randomized variants such as `key-01.wav`, `key-02.wav`, and so on. Klak randomly selects one of those variants for regular keystrokes.

The `theme.ini` file sets the name shown in the theme list:

```ini
[Theme]
Name=My theme
```

Each WAV must be uncompressed PCM, mono, 16-bit little-endian, and 44100 Hz. Convert a source recording with FFmpeg:

```sh
ffmpeg -i source.wav -ac 1 -ar 44100 -c:a pcm_s16le my-theme/key.wav
```

Repeat the command for `space.wav`, `enter.wav`, and `backspace.wav`, using the matching source recordings.

### Install a theme

- **In the app:** click **Install theme from folder…** and select `my-theme`. Klak copies the folder and adds the theme to the list immediately.
- **Manually for the RPM or a regular build:** copy the folder to `~/.local/share/klak/themes/`, then restart Klak.
- **Manually for Flatpak:** copy the folder to `~/.var/app/ru.serotoninja.Klak/data/klak/themes/`, then restart the app.

The folders under `themes/` are working examples.

## Build from source

On Fedora, building the app requires GCC, Make, GTK 4.10 or newer, and PulseAudio development libraries:

```sh
sudo dnf install gcc make pkgconf-pkg-config gtk4-devel pulseaudio-libs-devel
make
```

Building the RPM and Flatpak also requires `rpmbuild`, `flatpak`, `flatpak-builder`, and GNOME SDK 49 from Flathub. The `packaging/build-local.sh` script writes packages to the adjacent `klak-packages/` directory. Reprocessing the downloaded sound sources requires NumPy:

```sh
python3 tools/build_themes.py
```

## Licenses

The application code is dedicated to the public domain under CC0 1.0 Universal. External sound recordings are also CC0 1.0 unless noted otherwise. The Hunspell dictionary license is included separately. See [LICENSE](LICENSE), [SOURCES.md](SOURCES.md), and `packaging/licenses/` for details.
