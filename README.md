# Augma

Augma is a transparent Wayland TV on-screen display and compositor for live
television. It provides channel browsing, programme information, Japanese
broadcast subtitles, remote-control input, and device settings.

The compositor uses wlroots; the OSD uses Cairo and Pango. Receiver and player
integrations are selected by configuration. A Sharp 4S-C00AS1 / XCode6 profile
is included.

## Build

The build requires Meson, Ninja, Cairo, Pango, JSON-C and
`augma-protocol`. Linux builds additionally require the
Wayland and wlroots development packages. libaribtlv and libaribcaption enable
ARIB subtitle support when available.

```sh
nix-shell --run 'make preview'  # headless UI previews
make generic                   # Linux Wayland compositor and OSD
make board                     # XCode6 platform
```

Install a board build with `sudo make install`. Configuration is read from
`/etc/augma/config.json`; see `config/config.example.json`, `profiles/`,
and `keymaps/`. Fonts are distributed separately from Augma.

## License

Augma is licensed under the MIT License. Third-party components retain their
own licenses; see `debian/copyright`.
