# Live commentary plugin

## Language contract

Augma passes its configured UI language as `AUGMA_LOCALE` to both
`live-overlay-v1` and `interactive-v1` processes, including systemd-scoped
processes. The value is a language tag such as `ja` or `zh-CN`. Each plugin
owns its translations and gettext domain. A manifest can specify `text_domain`
and `label_key` for the host to localize its label using that plugin's installed
catalog. The required `label` remains the Japanese display text.
Broadcast applications, program metadata and viewer comments are not UI translations.

`augma-plugin-jikkyo` is an optional independent process that renders Niconico
and NX-Jikkyo comments over live video, below the OSD. Switching service,
stopping playback, or disabling commentary clears the previous session. Installing
or removing the plugin does not alter television playback. The first version
displays comments only; it does not post comments or support recordings.

External overlays are discovered at startup from `${datadir}/augma/plugins/*.json`.
A `live-overlay-v1` manifest declares its stable `id`, settings `label`, and
absolute executable path in `exec`. The host registers one persisted toggle per
manifest and invokes enabled overlays as `exec --network-id N --service-id N`
while live playback is active. SIGTERM ends the session, including on disable,
service change and standby. The overlay owns its non-interactive Wayland surface;
it must release the surface when it exits. Installing or removing a manifest
takes effect when Augma restarts. Channel mapping, commentary sources and
rendering belong to the plugin; no commentary-specific messages are added to the
shared binary protocol.

Manifests may declare `default_enabled` and `quick_tools` booleans. The former
sets the initial toggle only when the user has not saved a choice; the latter
exposes that toggle in the TOOLS menu. Saved choices always take precedence.
An overlay may declare `suspend_on_osd` to stop and clear its process while an
OSD screen or interactive data-broadcast application is open; the host restarts
it on return to video if still enabled.

## Interactive broadcast applications

`interactive-v1` plugins declare an `activation` and optional `capabilities`
(`broadcast-feed`, `remote-input`, `video-rect`). Augma supplies session metadata
and the requested capabilities over the standard I/O socket.
An interactive manifest may specify `cpu_quota_percent` and `cpu_core` to run
the plugin and its children in a systemd scope with that CPU quota and affinity.
When data broadcast is requested without an enabled `data` activation, the host
shows a localized notice explaining that a plugin must be installed or enabled.
If the plugin requires a broadcast feed but the player cannot provide one, the
host instead identifies the unsupported player. Playback continues in both cases.

For B60 applications, the feed exposes caption component tags and their timed-text
documents and resources. The application receives caption data for the components
it subscribes to; while it owns caption presentation, Augma suppresses the
corresponding native caption overlay and restores it when the subscription ends or
the application closes. Ordinary player captions retain their ARIB size.
