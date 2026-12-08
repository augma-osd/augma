# Augma Architecture

Augma separates display composition from television UI, EPG, subtitle rendering, and hardware control using a two-process Wayland architecture, supplemented by optional external media players and data-broadcasting daemons.

```mermaid
flowchart LR
    Input["Remote / Keyboard (evdev / XKB)"] --> Comp["augma-compositor (wlroots)"]
    Comp -- "Wayland (layer-shell / xdg-shell)" --> OSD["augma-osd (Cairo + Pango)"]
    TV["Mirakurun / Mock TV"] <-- "HTTP / JSON + TS/TLV" --> OSD
    OSD <-- "Stream Tap (B24 / B62)" --> Cap["ARIB Caption Session"]
    OSD -- "exec / unix_ctl / platform" --> Player["External Player (augma-player / mpv / xcode6-player)"]
    OSD <-- "unix_ctl (augma-protocol)" --> DB["Data Broadcast Daemon (BML)"]
    OSD <-- "sysfs / PC/SC / OTA" --> Dev["Device Modules"]
```

---

## 1. Repository Layout

| Path | Role |
| --- | --- |
| `compositor/` | `augma-compositor` (`wlroots` Wayland compositor) and `augma-test-layer` test client |
| `osd/` | `augma-osd` core application, Wayland/preview frontends, themes, captions, and backends |
| `platforms/` | Board-specific platform adapter modules (currently `platforms/xcode6/`) |
| `profiles/` | JSON hardware/runtime profiles (`generic`, `desktop-dev`, `preview`, `sharp-4sc00as1`) |
| `keymaps/` | Remote-control and keyboard evdev-to-action mappings (`default.json`, `sharp-4sc00as1.json`) |
| `config/` | Example configuration (`config.example.json`) and JSON schema (`config.schema.json`) |
| `protocol/` | Bundled `wlr-layer-shell-unstable-v1.xml` protocol definition |
| `dist/systemd/` | `systemd` service units (`augma-compositor.service`, `augma-osd.service`) |
| `tools/` | Developer helpers such as `tools/run-nested.sh` |

---

## 2. `augma-compositor`

`augma-compositor` (`compositor/src/`) is a purpose-built `wlroots` compositor (supporting `wlroots-0.18` or `wlroots >=0.15.0, <0.17.0`) designed to composite a transparent OSD plane over hardware video planes or alongside a video player window.

- **Transparent Output & Damage Tracking** (`output.c`): Configures outputs in `ARGB8888` format (with configurable `allow_opaque_fallback`) and tracks per-output damage via `wlr_damage_ring` (wlroots 0.18) or `wlr_output_damage` (0.15/0.16). On shutdown, `augma_output_clear_all_transparent` clears the framebuffer to transparent so underlying video planes are not left obscured.
- **Layer Shell & XDG Shell** (`layers.c`, `xdg.c`): Implements `zwlr_layer_shell_v1` across all 4 layers (`background`, `bottom`, `top`, `overlay`) against the full output box, plus `xdg_shell` toplevels in MRU order for external players or auxiliary windows.
- **Input Routing** (`input.c`): Manages `wlr_seat` and `wlr_keyboard` devices (evdev/libinput), forwarding key events and repeat rates (`repeat_rate`, `repeat_delay`, XKB layout) to the focused surface.
- **Configuration & Startup** (`config.c`, `main.c`): Reads compositor settings (`socket`, `renderer`, `drm_devices`, `libseat_backend`, `output_mode`, `render_format`, `dev_bindings`) from the active profile/config JSON and enforces a 10-second startup timeout if no output can be enabled.

---

## 3. `augma-osd` Core & Rendering Pipeline

`augma-osd` (`osd/src/`) is structured into a platform-agnostic core, a pluggable frontend/presenter layer, and modular backends.

### 3.1 Event Loop, Worker, and State Model

- **Event Loop** (`core/loop.c`): Single-threaded poll/timer/signal loop driving Wayland events, socket I/O, animation timers, and UI timeouts.
- **Background Worker** (`core/worker.c`): Offloads blocking network/EPG/device operations from the UI thread (with an `inline_worker` mode used by headless preview rendering).
- **Model & UI State Machine** (`core/model.c`, `core/ui.c`, `core/app.c`): Holds channel lists, EPG schedules, active service/tuner state, audio/caption track selection, and screen navigation state (live banner, channel drawer, zapper, EPG/conflict/scan wizard, settings, alerts, volume).
- **Broadcast Clock** (`broadcast_clock.c`, `broadcast_clock_service.c`): Tracks broadcast time (TDT/TOT) and optionally synchronizes system clock via `systemd_clock.c`.

### 3.2 Frontend, Presenter, and Themes

- **Wayland Frontend** (`frontend/wayland/wl_frontend.c`, `wl/shm.c`): Connects to `augma-compositor` via `wl_shm` double-buffered surfaces (`AugmaShmBuffer bufs[2]`), preferring `wlr-layer-shell-unstable-v1` with `xdg-shell` fallback. Reads raw evdev keycodes directly from `wl_keyboard` (no `xkbcommon` dependency required in the OSD) and maps them via `input/keymap.c` with client-side key repeat.
- **Headless Preview Frontend** (`preview/preview.c`): Renders every UI screen defined in `preview/manifest.json` directly to PNG files using Cairo without a Wayland display.
- **Double-Buffered Presenter** (`presenter/presenter.c`): Paints `AugmaView` snapshots onto `ARGB8888` Cairo surfaces with region-based dirty/damage tracking across both SHM buffers, throttling to `osd.max_fps` and scheduling frame callbacks/animation timers (`out_next_ms`).
- **Theme Engine** (`theme/theme_registry.c`, `themes/sao/`): Modular theme interface (`AugmaTheme`). The built-in `sao` theme renders the splash screen, channel banner, drawer, zapper, settings, scan wizard, conflict dialog, volume, alerts, and about screen using Cairo/Pango.

### 3.3 ARIB Captions & Stream Tap

When `libaribtlv` and `libaribcaption` are present (`AUGMA_HAVE_ARIBTLV`, `AUGMA_HAVE_CAPTION`), `osd/src/caption/` provides live Japanese broadcast subtitle decoding and rendering:

- **`AugmaCaptionSession`** (`caption/session.c`): Receives either raw TS packets (`augma_caption_session_ts`), TLV access units (`augma_caption_session_tlv_au`), or raw B24 data (`augma_caption_session_b24`), dispatches to `b24.c` (ISDB-T/S ARIB STD-B24) or `b62.c` (ISDB-S3 4K/8K ARIB STD-B62), and paints subtitles directly onto the OSD Cairo context (`render.c`).
- **`AugmaStreamTap` & `StreamPump`** (`plugin/overlay.h`, `util/stream_pump.c`): Allows in-process consumers such as the caption session to tap incoming Mirakurun TS/TLV streams without duplicating tuner connections.

---

## 4. Pluggable Backends & Platform Registry

Backends are registered in `osd/src/core/registry.c`. External platform directories (enabled via `-Dplatforms=<name>`) inject entries via `augma_platforms.inc.in` using X-macros (`AUGMA_REGISTER_PLAYER`, `AUGMA_REGISTER_DEVICE_MODULE`, `AUGMA_REGISTER_SYSTEM`).

| Subsystem | Built-in Implementations | Platform (`xcode6`) | Notes |
| --- | --- | --- | --- |
| **TV Backend** (`AugmaTvBackendOps`) | `mirakurun` (`libcurl`), `mock` (non-release builds) | — | Channel/EPG fetch, service tuning, stream URLs |
| **Player Backend** (`AugmaPlayerBackendOps`) | `exec` (`mpv`, `augma-player`), `noop` | `xcode6` (`xcode6-player`) | Routed by `AugmaPlayerRouter` based on channel type & format (`ts`, `tlv`) |
| **Data Broadcast** (`AugmaDataBroadcastBackend`) | `unix_ctl` (Unix socket / spawned process via `augma-protocol`), `none` | — | Bridges remote keys & service state to an external BML daemon |
| **Device Modules** (`AugmaDeviceModuleOps`) | `procinfo`, `pcsc` (`libpcsclite`), `ota`, `mock` | `xcode6-hdmi`, `xcode6-antenna`, `xcode6-led` | Exposed in the OSD settings/status UI |
| **System Ops** (`AugmaSystemOps`) | `posix`, `systemd_clock` | `xcode6` | Power/standby, NVRAM startup mode, system clock |

---

## 5. Configuration & Profile Layering

Configuration is resolved in three layers (`osd/src/core/config.c`):

1. **Config file discovery**: `$AUGMA_CONFIG` → `$AUGMA_CONFIG_DIR/config.json` → `/etc/augma/config.json` (if readable or running as root) → `$XDG_CONFIG_HOME/augma/config.json` → `~/.config/augma/config.json`.
2. **Base Profile**: `config.json` selects a `profile` name (defaulting to `AUGMA_DEFAULT_PROFILE`, e.g. `generic` or `sharp-4sc00as1`), loaded from `$AUGMA_DATADIR/profiles/<name>.json`, `/usr/share/augma/profiles/<name>.json`, or the source tree `profiles/`.
3. **Overrides**: Fields in `config.json` (and `profile_overrides`) merge on top of the selected profile, controlling `tv`, `ui`, `fonts`, `locale`, `theme`, `color_scheme`, `keymap`, `state_dir`, and `plugins`.
