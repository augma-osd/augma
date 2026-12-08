# Augma

**English** | [日本語](README.ja.md) | [中文](README.zh.md)

Augma is a transparent Wayland TV on-screen display (OSD) framework and compositor for live television. It provides channel browsing, EPG programme information, Japanese broadcast subtitles (ARIB STD-B24 / STD-B62), remote-control input, and device settings.

- **Compositor (`augma-compositor`)**: Lightweight `wlroots`-based Wayland compositor supporting transparent `ARGB8888` overlays (`wlr-layer-shell-v1` and `xdg-shell`).
- **OSD (`augma-osd`)**: Double-buffered Cairo/Pango OSD application with pluggable TV, player, data-broadcasting, and hardware device backends.
- **Included Profiles**: `generic` (Linux), `desktop-dev` (nested development), `preview` (headless rendering), and `sharp-4sc00as1` (Sharp 4S-C00AS1 / XCode6 SoC).

## Quick Start

Dependencies: Meson, Ninja, Cairo, Pango, JSON-C, and `augma-protocol`. Linux interactive builds additionally require Wayland and `wlroots` (0.15/0.16 or 0.18). `libaribtlv` and `libaribcaption` enable ARIB subtitle support when available.

```sh
# Headless UI preview (works on macOS and Linux, no Wayland required)
nix-shell --run 'make preview'

# Generic Linux Wayland compositor + OSD
make generic

# Nested development session on an existing Wayland/X11 desktop
make nested

# XCode6 / Sharp 4S-C00AS1 platform build
make board
sudo make install
```

Configuration is loaded from `/etc/augma/config.json` (or `$AUGMA_CONFIG` / `~/.config/augma/config.json`); see [`config/config.example.json`](config/config.example.json), [`profiles/`](profiles/), and [`keymaps/`](keymaps/). Fonts are distributed separately.

## Documentation

- [Architecture Overview](docs/ARCHITECTURE.md) — Two-process model, compositor, OSD core, ARIB caption pipeline, and pluggable backend registry.
- [Running Modes & Build Guide](docs/RUNNING_MODES.md) — Headless preview, nested desktop dev, generic Linux systemd deployment, and XCode6 board mode.

## License

Augma is licensed under the MIT License. Third-party components retain their own licenses; see [`debian/copyright`](debian/copyright).
