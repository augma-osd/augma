# Augma Running Modes & Build Guide

Augma supports four primary running modes depending on whether you are rendering UI previews, developing on a Linux desktop, running on a generic Linux HTPC, or deploying to embedded set-top box hardware.

After setup, Start TV refreshes the service list and starts a playable channel;
while the tuner server is still scanning, it waits for that list to become available.

The local Mirakc satellite scanner uses BS15_0 or CS2 to discover the network
from NIT and SDT by default. ISDB-S3 remains a separate scan. Set
`AUGMA_SATELLITE_SCAN_MODE=full` for the per-transponder scanner; Mirakc's
`epg.fast-satellite-scan` controls its own service refresh mode.

---

## Summary Matrix

| Mode | Make Target | Profile | Compositor | Renderer | Player | TV Backend |
| --- | --- | --- | --- | --- | --- | --- |
| **Headless Preview** | `make preview` | `preview` | Disabled | Cairo PNG | `noop` | `mock` (or `--mirakurun`) |
| **Nested Desktop Dev** | `make generic` + `make nested` | `desktop-dev` | `augma-compositor` (Wayland/X11/headless) | `pixman` | `mpv` (`stdin`) | `mirakurun` / `mock` |
| **Generic Linux** | `make generic` | `generic` | `augma-compositor` (DRM/KMS) | `gles2` | `augma-player` (`--resident`) | `mirakurun` |
| **XCode6 Board** | `make board` | `sharp-4sc00as1` | `augma-compositor` (`/dev/dri/card0` + `seatd`) | `pixman` | `xcode6-player` (`--resident`) | `mirakurun` |

---

## 1. Headless Preview Mode (`--render-preview`)

Renders all UI screens (defined in `preview/manifest.json`) to static PNG images using Cairo, without requiring Linux, Wayland, `wlroots`, or a live TV tuner. This mode works on **macOS** as well as Linux.

### Build & Run

```sh
# Using nix-shell (recommended on macOS or clean environments)
nix-shell --run 'make preview'

# Or invoke directly with custom output directory, timestamp, or live Mirakurun EPG
./build-preview/osd/augma-osd \
  --render-preview out/preview \
  --preview-time 2026-12-01T20:36:00+09:00

# Optional: pull channel/EPG data from a live Mirakurun instance
./build-preview/osd/augma-osd \
  --render-preview out/preview \
  --mirakurun http://127.0.0.1:40772
```

- **Meson flags used by `make preview`**: `-Dcompositor=disabled -Dwayland=disabled -Dplatforms=[]`.
- **Profile**: Automatically defaults to `preview` (`profiles/preview.json`), which uses the `mock` TV backend, `noop` player and `mock` device module.

---

## 2. Nested Desktop Development Mode (`make nested`)

Runs `augma-compositor` inside an existing Wayland or X11 desktop session (or headless) and launches `augma-osd` against that nested socket.

### Build & Run

```sh
make generic
AUGMA_BUILD_DIR=build-generic make nested
```

`tools/run-nested.sh` automates the nested session:
- **Backend auto-selection** (if `WLR_BACKENDS` is unset): `wayland` if `$WAYLAND_DISPLAY` is set, `x11` if `$DISPLAY` is set, otherwise `headless`.
- **Renderer**: Defaults `WLR_RENDERER=pixman`.
- **Socket & Config**: Uses `WAYLAND_DISPLAY=wayland-augma-dev` and `profiles/desktop-dev.json` (`dev_bindings: true`, `osd.surface: "auto"`, `mpv` player via `stdin`, `mock` + `procinfo` device modules, `autoplay: false`).
- **Custom client**: Pass a command to run inside the nested compositor instead of `augma-osd`, e.g. `tools/run-nested.sh ./build-generic/compositor/augma-test-layer`.

---

## 3. Generic Linux Production Mode (`make generic`)

Full Linux Wayland compositor + OSD deployment for generic HTPCs or Linux TV boxes.

### Build & Install

```sh
make generic
ninja -C build-generic install
```

- **Meson flags**: `-Dcompositor=enabled -Dwayland=enabled -Dplatforms=[] -Dprefix=/usr`.
- **Profile (`profiles/generic.json`)**:
  - `compositor`: socket `wayland-augma`, `gles2` renderer, `preferred` output mode, `ARGB8888`.
  - `osd`: `layer-shell` surface, `max_fps: 30`.
  - `players`: `augma-player --resident` (accepts `ts` and `tlv` via `player-url`).
  - Data broadcasting is provided by an installed interactive plugin.
  - `device`: `procinfo`.

### `systemd` Services

`dist/systemd/` provides two units installed to `/usr/lib/systemd/system/`:
1. `augma-compositor.service`: Starts after `seatd.service` and `systemd-udevd.service`, creates `/run/augma` (`XDG_RUNTIME_DIR=/run/augma`), and launches `/usr/bin/augma-compositor --config /etc/augma/config.json`.
2. `augma-osd.service`: Binds to `augma-compositor.service` (after `network.target` and `pcscd.service`), sets `WAYLAND_DISPLAY=wayland-augma` and `StateDirectory=augma`, and launches `/usr/bin/augma-osd --config /etc/augma/config.json`.

---

## 4. Embedded / XCode6 Board Mode (`make board`)

Targeted at the **Sharp 4S-C00AS1** (XCode6 SoC) hardware platform.

### Build & Install

```sh
make board
sudo make install
```

- **Meson flags**: `-Dbuildtype=release -Dplatforms=xcode6 -Ddefault_profile=sharp-4sc00as1 -Dprefix=/usr`.
  - Note: `buildtype=release` disables `AUGMA_HAVE_MOCK` (mock TV/device backends are not compiled in) and excludes `preview.json` / `desktop-dev.json` from installation.
- **Profile (`profiles/sharp-4sc00as1.json`)**:
  - **Compositor**: `pixman` renderer on `/dev/dri/card0` with `seatd`, fixed `1920x1080@60` `ARGB8888` output.
  - **Remote / Keymap**: `sharp-4sc00as1` keymap (`keymaps/sharp-4sc00as1.json`) with Japanese 12-key numpad layout.
  - **Player**: `xcode6` adapter launching `xcode6-player --resident --hdr ${hdr} --bpc ${bpc}` for `BS4K`, `CS4K`, `GR`, `GR-ALT`, `BS`, `CS` (`tlv` and `ts`).
  - **Device Modules**: `xcode6-hdmi` (sysfs), `xcode6-antenna` (frontpanel power/short detection), `xcode6-led` (frontpanel power LED), `pcsc` (`XCode6 ACAS` smartcard reader), `procinfo`, and `ota` (`augma-ota`).
  - OTA commands emit stable status records and error codes; Augma translates those records into the configured UI language. The system provides the update URL, trusted signers, and slot backend.

---

## 5. Build Options & CLI Reference

### OTA update interaction

After the user confirms an update, Augma stops live playback and displays a
dedicated update screen. Download and writing show actual byte progress. The
user can continue in the background; playback resumes and the update is limited
to 50% of one CPU, with a warning that playback may be affected. Once the
inactive slot is written, it is selected for the next boot and the user is
notified at the top right. The device does not reboot automatically; a separate
settings action offers a manual reboot. Failure shows the reason and recovery.
An OTA setting enables or disables the daily signed update check.

### Meson Options (`meson_options.txt`)

| Option | Default | Description |
| --- | --- | --- |
| `compositor` | `auto` | Build `augma-compositor` (`wlroots` 0.15/0.16 or 0.18, Linux only) |
| `wayland` | `auto` | Build the Wayland frontend of `augma-osd` (Linux only) |
| `platforms` | `[]` | Platform adapter modules compiled into `augma-osd` (e.g. `xcode6`) |
| `curl` | `auto` | `libcurl` for `mirakurun` TV backend and stream pump |
| `pcsc` | `auto` | `libpcsclite` for PC/SC smartcard device module |
| `default_profile` | `generic` | Default profile when `config.json` omits `profile` |
| `default_state_dir` | `/var/lib/augma` | Default persistent state directory |

### `augma-compositor` CLI

```text
augma-compositor [-c|--config PATH] [-s|--socket NAME] [-m|--mode WxH@R|preferred] [-v|--verbose] [-h|--help]
```

### `augma-osd` CLI

```text
augma-osd [--config PATH] [--render-preview DIR] [--preview-time ISO8601] [--mirakurun URL] [--verbose]
```
