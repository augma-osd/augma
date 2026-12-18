#include "core/errors.h"
#include "core/i18n.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *code;
    const char *what_ja;
    const char *why_ja;
    const char *next_ja;
    const char *what_en;
    const char *why_en;
    const char *next_en;
} ErrorTemplate;

static const ErrorTemplate ERROR_TABLE[] = {
    { "ERR_OTA_INTERNAL", N_("error.ota.internal.what"), N_("error.ota.internal.why"), N_("error.ota.internal.next"), "System update failed", "The update operation could not be completed.", "Check settings and retry" },
    { "ERR_OTA_CONFIG", N_("error.ota.config.what"), N_("error.ota.config.why"), N_("error.ota.config.next"), "Update unavailable", "The update source or backend is not configured.", "Check system update configuration" },
    { "ERR_OTA_MANIFEST_DOWNLOAD", N_("error.ota.manifest.download.what"), N_("error.ota.manifest.download.why"), N_("error.network.check_and_retry"), "Update check failed", "Could not download update information.", "Check the network and retry" },
    { "ERR_OTA_SIGNATURE", N_("error.ota.signature.what"), N_("error.ota.signature.why"), N_("error.ota.signature.next"), "Update verification failed", "The update manifest signature is invalid.", "Check the update source" },
    { "ERR_OTA_MANIFEST_INVALID", N_("error.ota.manifest.invalid.what"), N_("error.ota.manifest.invalid.why"), N_("error.ota.manifest.invalid.next"), "Update information invalid", "The update manifest is incomplete.", "Check the update source" },
    { "ERR_OTA_IMAGE_DOWNLOAD", N_("error.ota.image.download.what"), N_("error.ota.image.download.why"), N_("error.network.check_and_retry"), "Update download failed", "Could not download the update.", "Check the network and retry" },
    { "ERR_OTA_IMAGE_HASH", N_("error.ota.image.hash.what"), N_("error.ota.image.hash.why"), N_("error.ota.image.hash.next"), "Update verification failed", "The update data hash does not match.", "Check the update source and retry" },
    { "ERR_OTA_WRITE", N_("error.ota.write.what"), N_("error.ota.write.why"), N_("error.ota.write.next"), "Update installation failed", "Could not write the inactive slot.", "Retry the update" },
    { "ERR_OTA_SELECT", N_("error.ota.select.what"), N_("error.ota.select.why"), N_("error.ota.select.next"), "Update activation failed", "Could not select the next boot slot.", "Retry the update" },
    { "ERR_OTA_CONTROL", N_("error.ota.control.what"), N_("error.ota.control.why"), N_("error.ota.control.next"), "Update setting failed", "Could not configure the background CPU limit or automatic checks.", "Continue on the update screen or check settings" },
    {
        AUGMA_ERR_TUNER_UNREACHABLE,
        N_("error.tuner.unreachable.what"),
        N_("error.tuner.unreachable.why"),
        N_("error.tuner.unreachable.next"),
        "Tuner Server Unreachable",
        "Connection to tuner server (%s) timed out. Check if the server is running and reachable.",
        "Open [HOME] > Tuner to check endpoint, or press [OK] to retry",
    },
    {
        AUGMA_ERR_TUNER_HTTP,
        N_("error.tuner.http.what"),
        N_("error.tuner.http.why"),
        N_("error.tuner.http.next"),
        "Tuner Server Error",
        "The tuner server returned an error response (%s). Check server status.",
        "Press [OK] to retry or inspect [HOME] > Tuner",
    },
    {
        AUGMA_ERR_NO_TUNER_AVAILABLE,
        N_("error.no.tuner.available.what"),
        N_("error.no.tuner.available.why"),
        N_("error.no.tuner.available.next"),
        "No Tuner Available",
        "All tuners are currently busy or unavailable (%s).",
        "Switch to another band or press [OK] to retry",
    },
    {
        AUGMA_ERR_NO_SIGNAL,
        N_("error.no.signal.what"),
        N_("error.no.signal.why"),
        N_("error.no.signal.next"),
        "No broadcast signal",
        "Signal may be weakened by rain/snow, or check antenna connection and off-air status.",
        "[OK] Retry  [CH] Change channel",
    },
    {
        AUGMA_ERR_SCRAMBLED,
        N_("error.scrambled.what"),
        N_("error.scrambled.why"),
        N_("error.scrambled.next"),
        "Cannot Decrypt Broadcast",
        "Signal is received, but the broadcast cannot be decrypted. Check subscription status or switch to another channel.",
        "[CH] Change channel  [HOME] Check smartcard",
    },
    {
        AUGMA_ERR_STREAM_OPEN,
        N_("error.stream.open.what"),
        N_("error.stream.open.why"),
        N_("error.stream.open.next"),
        "Stream Open Failed",
        "Failed to open the requested broadcast stream (%s).",
        "Press [OK] to retry or [CH+/-] to tune another channel",
    },
    {
        AUGMA_ERR_STREAM_EOF,
        N_("error.stream.eof.what"),
        N_("error.stream.eof.why"),
        N_("error.stream.eof.next"),
        "Stream Disconnected",
        "Connection to the tuner server ended.",
        "[OK] Reconnect  [CH] Change channel",
    },
    {
        AUGMA_ERR_TUNER_PREEMPTED,
        N_("error.tuner.preempted.what"),
        N_("error.tuner.preempted.why"),
        N_("error.tuner.preempted.next"),
        "Tuner Yielded to Another Client",
        "%s took the tuner, so playback on this TV stopped.",
        "[OK] Check reconnect  [CH] Switch channel  [HOME] Priority",
    },
    {
        AUGMA_ERR_STREAM_FORMAT,
        N_("error.stream.format.what"),
        N_("error.stream.format.why"),
        N_("error.stream.format.next"),
        "Stream Format Unsupported",
        "Current player does not accept this stream format (%s).",
        "Select a supported band or check server transcoder settings",
    },
    {
        AUGMA_ERR_CH_NOT_FOUND,
        N_("error.ch.not.found.what"),
        N_("error.ch.not.found.why"),
        N_("error.ch.not.found.next"),
        "Channel Not Found",
        "Channel number (%s) is not registered in the channel list.",
        "Press [EPG] to browse available channels",
    },
    {
        AUGMA_ERR_PLAYER_EXIT,
        N_("error.player.exit.what"),
        N_("error.player.exit.why"),
        N_("error.player.exit.next"),
        "Playback Stopped Unexpectedly",
        "The media player exited unexpectedly after automatic retries (%s).",
        "Press [OK] to retry or [CH+/-] to switch channel",
    },
    {
        AUGMA_ERR_DEVICE_APPLY,
        N_("error.device.apply.what"),
        N_("error.device.apply.why"),
        N_("error.device.apply.next"),
        "Device Setting Failed",
        "Failed to apply hardware setting (%s). The display may not support this mode.",
        "Choose a different mode or verify HDMI connection",
    },
    {
        AUGMA_ERR_CAS_OFFLINE,
        N_("error.cas.offline.what"),
        N_("error.cas.offline.why"),
        N_("error.cas.offline.next"),
        "Smartcard / ACAS Offline",
        "Conditional access smartcard or reader is unavailable (%s).",
        "Open [HOME] > Smartcard to inspect status and re-probe",
    },
    {
        AUGMA_ERR_SCAN_FAILED,
        N_("error.scan.failed.what"),
        N_("error.scan.failed.why"),
        N_("error.scan.failed.next"),
        "Channel Scan Failed",
        "An error occurred during channel scan (%s). Check tuner availability and antenna signal.",
        "Verify band in [HOME] > Tuner and start the scan again",
    },
    {
        AUGMA_ERR_CONFIG,
        N_("error.config.what"),
        N_("error.config.why"),
        N_("error.config.next"),
        "Configuration Error",
        "Failed to load configuration or initialize backend (%s).",
        "Inspect /etc/augma/config.json and profile settings",
    },
    {
        AUGMA_ERR_PLUGIN_UNAVAILABLE,
        N_("error.plugin.unavailable.what"),
        N_("error.plugin.unavailable.why"),
        N_("error.plugin.unavailable.next"),
        "Plugin Unavailable",
        "The plugin could not be started (%s).",
        "Check the plugin and retry",
    },
    {
        AUGMA_ERR_DBCAST_PLUGIN_MISSING,
        N_("error.dbcast.plugin.missing.what"),
        N_("error.dbcast.plugin.missing.why"),
        N_("error.dbcast.plugin.missing.next"),
        "Data broadcast unavailable",
        "No data broadcast plugin is installed or enabled.",
        "Install or enable a data broadcast plugin",
    },
    {
        AUGMA_ERR_DBCAST_FEED_UNSUPPORTED,
        N_("error.dbcast.feed.unsupported.what"),
        N_("error.dbcast.feed.unsupported.why"),
        N_("error.dbcast.feed.unsupported.next"),
        "Data broadcast unavailable",
        "The current player does not support data broadcast.",
        "Select a compatible player",
    },
    {
        AUGMA_ERR_DBCAST_UNAVAILABLE,
        N_("error.dbcast.unavailable.what"),
        N_("error.dbcast.unavailable.why"),
        N_("error.dbcast.unavailable.next"),
        "Data Broadcast Unavailable",
        "Could not connect to the data broadcast renderer (%s).",
        "Check service status and retry",
    },
    {
        AUGMA_ERR_DBCAST_CLOSED,
        N_("error.dbcast.closed.what"),
        N_("error.dbcast.closed.why"),
        N_("error.dbcast.closed.next"),
        "Data Broadcast Closed",
        "The data broadcast renderer exited; fullscreen video restored (%s).",
        "Open data broadcast again if needed",
    },
};

static char g_locale[8] = "ja";

void augma_error_set_locale(const char *locale) {
    if (locale && locale[0]) {
        augma_strlcpy(g_locale, locale, sizeof(g_locale));
    }
}

static void utf8_trim_incomplete(char *s) {
    size_t len = strlen(s);
    if (len == 0) return;
    size_t i = len;
    while (i > 0 && ((unsigned char)s[i - 1] & 0xC0) == 0x80) i--;
    if (i == 0) { s[0] = '\0'; return; }
    unsigned char lead = (unsigned char)s[i - 1];
    size_t expect = (lead < 0x80) ? 1 : (lead < 0xE0) ? 2 : (lead < 0xF0) ? 3 : 4;
    if (len - (i - 1) < expect) s[i - 1] = '\0';
}

void augma_error_set(AugmaError *e, const char *code, const char *detail_fmt, ...) {
    if (!e) return;
    memset(e, 0, sizeof(*e));
    if (!code) code = AUGMA_ERR_CONFIG;
    augma_strlcpy(e->code, code, sizeof(e->code));

    if (detail_fmt && detail_fmt[0]) {
        va_list ap;
        va_start(ap, detail_fmt);
        vsnprintf(e->detail, sizeof(e->detail), detail_fmt, ap);
        va_end(ap);
        utf8_trim_incomplete(e->detail);
    }

    const ErrorTemplate *tpl = NULL;
    for (size_t i = 0; i < sizeof(ERROR_TABLE) / sizeof(ERROR_TABLE[0]); i++) {
        if (strcmp(ERROR_TABLE[i].code, code) == 0) {
            tpl = &ERROR_TABLE[i];
            break;
        }
    }

    bool use_en = (strncmp(g_locale, "en", 2) == 0);
    const char *detail = e->detail[0] ? e->detail : "unknown";
    if (tpl) {
        const char *why_tpl = use_en ? tpl->why_en : _(tpl->why_ja);
        augma_strlcpy(e->what, use_en ? tpl->what_en : _(tpl->what_ja), sizeof(e->what));
        if (strstr(why_tpl, "%s")) {
            snprintf(e->why, sizeof(e->why), why_tpl, detail);
            utf8_trim_incomplete(e->why);
        } else {
            augma_strlcpy(e->why, why_tpl, sizeof(e->why));
        }
        augma_strlcpy(e->next, use_en ? tpl->next_en : _(tpl->next_ja), sizeof(e->next));
    } else {
        augma_strlcpy(e->what, use_en ? "System Error" : _("error.system.title"), sizeof(e->what));
        augma_strlcpy(e->why, detail, sizeof(e->why));
        augma_strlcpy(e->next, use_en ? "Press [OK] to retry or [BACK] to dismiss"
                                      : _("error.system.retry_or_dismiss"), sizeof(e->next));
    }
}

void augma_error_info(AugmaError *e, const char *code, const char *what,
                      const char *why, const char *next) {
    if (!e) return;
    memset(e, 0, sizeof(*e));
    augma_strlcpy(e->code, code ? code : "INFO", sizeof(e->code));
    augma_strlcpy(e->what, what ? what : "", sizeof(e->what));
    augma_strlcpy(e->why, why ? why : "", sizeof(e->why));
    augma_strlcpy(e->next, next ? next : "", sizeof(e->next));
}
