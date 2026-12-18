#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/log.h"
#include "platforms/xcode6/xcode6.h"
#include "util/json_util.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const AugmaSettingOption hdmi_modes[] = {
    { "1920x1080p30", "1080p 30 Hz" },
    { "1920x1080p60", "1080p 60 Hz" },
    { "3840x2160p30", "4K 30 Hz" },
    { "3840x2160p60", "4K 60 Hz" },
};
#define N_HDMI_MODES (sizeof(hdmi_modes) / sizeof(hdmi_modes[0]))
static const char *hdmi_fractional_modes[] = {
    "1920x1080p2997", "1920x1080p5994",
    "3840x2160p2997", "3840x2160p5994",
};

extern const AugmaDeviceModuleOps augma_devmod_xcode6_hdmi;

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    char sysfs_dir[256];

    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[6];
    AugmaSettingOption mode_opts[N_HDMI_MODES];
    size_t n_mode_opts;
    AugmaSettingOption hdr_opts[7];
    AugmaSettingOption bpc_opts[3];

    int32_t mode_idx;
    int32_t hdr_idx;
    int32_t bpc_idx;
    int32_t bpc_effective; /* parsed from "auto (8)" or "auto (10)" per #56 */
    int32_t hdr_force;

    int hpd;
    int receiver_fd, receiver_watch;
    unsigned long long tmds_hz;
    int cap_pq, cap_hlg, cap_10bit;
    char current_mode[32];
    char active_hdr[24];
    char link_text[96];
} Xcode6Hdmi;

static bool read_sysfs_str(const char *dir, const char *attr, char *buf, size_t n) {
    char path[384];
    snprintf(path, sizeof(path), "%s/%s", dir, attr);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t nr = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[nr] = '\0';
    while (nr > 0 && (buf[nr - 1] == '\n' || buf[nr - 1] == '\r' || buf[nr - 1] == ' ')) {
        buf[--nr] = '\0';
    }
    return true;
}

static bool write_sysfs_str(const char *dir, const char *attr, const char *val, int *err_no) {
    char path[384];
    snprintf(path, sizeof(path), "%s/%s", dir, attr);
    FILE *f = fopen(path, "w");
    if (!f) {
        if (err_no) *err_no = errno;
        return false;
    }
    bool ok = (fputs(val, f) >= 0) && (fflush(f) == 0);
    if (!ok && err_no) *err_no = errno;
    if (fclose(f) != 0) {
        if (err_no && ok) *err_no = errno;
        ok = false;
    }
    return ok;
}

static void refresh_hdmi(Xcode6Hdmi *h) {
    char buf[1024];

    /* Only offer sink modes that keep the OSD scanout at 1920x1080. */
    char path[384];
    snprintf(path, sizeof(path), "%s/modes", h->sysfs_dir);
    FILE *fm = fopen(path, "r");
    if (fm) {
        bool supported[N_HDMI_MODES] = {0};
        char line[128];
        while (fgets(line, sizeof(line), fm)) {
            char mode_name[32], tag[8];
            if (sscanf(line, "%31s %7s", mode_name, tag) != 2 ||
                strcmp(tag, "[edid]") != 0) continue;
            for (size_t i = 0; i < N_HDMI_MODES; i++) {
                if (strcmp(mode_name, hdmi_modes[i].id) == 0 ||
                    strcmp(mode_name, hdmi_fractional_modes[i]) == 0) supported[i] = true;
            }
        }
        fclose(fm);

        h->n_mode_opts = 0;
        for (size_t i = 0; i < N_HDMI_MODES; i++) {
            if (supported[i]) h->mode_opts[h->n_mode_opts++] = hdmi_modes[i];
        }
        h->descs[0].options = h->mode_opts;
        h->descs[0].n_options = h->n_mode_opts;
    }

    if (read_sysfs_str(h->sysfs_dir, "mode", buf, sizeof(buf))) {
        augma_strlcpy(h->current_mode, buf, sizeof(h->current_mode));
    }
    h->mode_idx = -1;
    for (size_t i = 0; i < h->n_mode_opts; i++) {
        size_t family = 0;
        while (family < N_HDMI_MODES && strcmp(hdmi_modes[family].id, h->mode_opts[i].id) != 0) family++;
        if (strcmp(h->mode_opts[i].id, h->current_mode) == 0 ||
            strcmp(hdmi_fractional_modes[family], h->current_mode) == 0) {
            h->mode_idx = (int32_t)i;
            break;
        }
    }

    /* Live sysfs hdr_mode for truthful status badges (never guess HDR10 on 2K SDR) */
    h->active_hdr[0] = '\0';
    if (read_sysfs_str(h->sysfs_dir, "hdr_mode", buf, sizeof(buf))) {
        augma_strlcpy(h->active_hdr, buf, sizeof(h->active_hdr));
    }

    /* hdr_mode setting: reflect stored preference ("auto") or live sysfs */
    Xcode6Prefs prefs;
    xcode6_state_get(&prefs);
    const char *want_hdr = prefs.hdr;
    if (strcmp(want_hdr, "auto") != 0 && h->active_hdr[0]) {
        want_hdr = h->active_hdr;
    }
    for (int i = 0; i < 7; i++) {
        if (strcmp(h->hdr_opts[i].id, want_hdr) == 0) { h->hdr_idx = i; break; }
    }

    /* bpc: reads like "auto (8)" or "auto (10)" (#56) */
    h->bpc_effective = 8;
    if (read_sysfs_str(h->sysfs_dir, "bpc", buf, sizeof(buf))) {
        char setting[16] = {0};
        int eff = 0;
        if (sscanf(buf, "%15s (%d)", setting, &eff) == 2) {
            h->bpc_effective = eff;
        } else {
            sscanf(buf, "%15s", setting);
            if (strcmp(setting, "10") == 0) h->bpc_effective = 10;
            else if (strcmp(setting, "8") == 0) h->bpc_effective = 8;
        }
        for (int i = 0; i < 3; i++) {
            if (strcmp(h->bpc_opts[i].id, setting) == 0) { h->bpc_idx = i; break; }
        }
    }

    if (read_sysfs_str(h->sysfs_dir, "hdr_force", buf, sizeof(buf))) {
        h->hdr_force = atoi(buf) ? 1 : 0;
    }
    if (read_sysfs_str(h->sysfs_dir, "hpd", buf, sizeof(buf))) {
        h->hpd = atoi(buf);
    }
    if (read_sysfs_str(h->sysfs_dir, "tmds", buf, sizeof(buf))) {
        h->tmds_hz = strtoull(buf, NULL, 10);
    }
    if (read_sysfs_str(h->sysfs_dir, "hdr_caps", buf, sizeof(buf))) {
        int bt = 0, pq = 0, hlg = 0, b420 = 0, b444 = 0;
        sscanf(buf, "bt2020_ycc=%d pq=%d hlg=%d 10bit_420=%d 10bit_444=%d",
               &bt, &pq, &hlg, &b420, &b444);
        h->cap_pq = pq;
        h->cap_hlg = hlg;
        h->cap_10bit = (b420 || b444);
    }

    double tmds_mhz = (double)h->tmds_hz / 1000000.0;
    snprintf(h->link_text, sizeof(h->link_text), "HPD %d • TMDS %.1f MHz • %s%s%s",
             h->hpd, tmds_mhz,
             h->cap_pq ? "PQ/" : "",
             h->cap_hlg ? "HLG/" : "",
             h->cap_10bit ? "10bit" : "8bit");
}

static size_t hdmi_count(void *self) { (void)self; return 6; }
static const AugmaSettingDesc *hdmi_describe(void *self, size_t idx) {
    Xcode6Hdmi *h = self;
    return idx < 6 ? &h->descs[idx] : NULL;
}

static bool hdmi_get(void *self, const char *id, AugmaSettingValue *out) {
    Xcode6Hdmi *h = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "xcode6.hdmi.mode") == 0) {
        out->i = h->mode_idx;
        if (h->mode_idx < 0) augma_strlcpy(out->text, h->current_mode, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "xcode6.hdmi.hdr_mode") == 0) { out->i = h->hdr_idx; return true; }
    if (strcmp(id, "xcode6.hdmi.bpc") == 0) { out->i = h->bpc_idx; return true; }
    if (strcmp(id, "xcode6.hdmi.hdr_force") == 0) { out->i = h->hdr_force; return true; }
    if (strcmp(id, "xcode6.hdmi.safe_reset") == 0) {
        augma_strlcpy(out->text, _("device.hdmi.reset_action"), sizeof(out->text));
        out->style = AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "xcode6.hdmi.link") == 0) {
        augma_strlcpy(out->text, h->link_text, sizeof(out->text));
        out->style = h->hpd ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
        return true;
    }
    return false;
}

static void hdmi_set(void *self, const char *id, const AugmaSettingValue *v,
                     AugmaSettingResultCb cb, void *ud) {
    Xcode6Hdmi *h = self;
    int err_no = 0;

    if (strcmp(id, "xcode6.hdmi.mode") == 0 && v->i >= 0 && (size_t)v->i < h->n_mode_opts) {
        const char *val = h->mode_opts[v->i].id;
        size_t family = 0;
        while (strcmp(hdmi_modes[family].id, val) != 0) family++;
        if (strstr(h->current_mode, "p5994") || strstr(h->current_mode, "p2997"))
            val = hdmi_fractional_modes[family];
        if (!write_sysfs_str(h->sysfs_dir, "mode", val, &err_no)) {
            AugmaError err;
            augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "mode=%s: %s", val, strerror(err_no));
            if (cb) cb(ud, id, false, &err, NULL);
            return;
        }
        refresh_hdmi(h);
        if (h->host && h->host->emit) h->host->emit(h->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, _("device.hdmi.resolution_changed"));
        return;
    }

    if (strcmp(id, "xcode6.hdmi.hdr_mode") == 0 && v->i >= 0 && v->i < 7) {
        const char *val = h->hdr_opts[v->i].id;
        xcode6_state_set_hdr(val);
        if (strcmp(val, "auto") != 0 && !write_sysfs_str(h->sysfs_dir, "hdr_mode", val, &err_no)) {
            AugmaError err;
            augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "hdr_mode=%s: %s", val, strerror(err_no));
            if (cb) cb(ud, id, false, &err, NULL);
            return;
        }
        h->hdr_idx = v->i;
        if (h->host && h->host->emit) h->host->emit(h->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, _("device.hdmi.hdr_updated"));
        return;
    }

    if (strcmp(id, "xcode6.hdmi.bpc") == 0 && v->i >= 0 && v->i < 3) {
        const char *val = h->bpc_opts[v->i].id;
        xcode6_state_set_bpc(val);
        if (!write_sysfs_str(h->sysfs_dir, "bpc", val, &err_no)) {
            AugmaError err;
            augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "bpc=%s: %s", val, strerror(err_no));
            if (cb) cb(ud, id, false, &err, NULL);
            return;
        }
        refresh_hdmi(h);
        if (h->host && h->host->emit) h->host->emit(h->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, _("device.hdmi.color_depth_updated"));
        return;
    }

    if (strcmp(id, "xcode6.hdmi.hdr_force") == 0) {
        const char *val = v->i ? "1" : "0";
        if (!write_sysfs_str(h->sysfs_dir, "hdr_force", val, &err_no)) {
            AugmaError err;
            augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "hdr_force: %s", strerror(err_no));
            if (cb) cb(ud, id, false, &err, NULL);
            return;
        }
        h->hdr_force = v->i ? 1 : 0;
        if (cb) cb(ud, id, true, NULL, _("device.hdmi.hdr_force_changed"));
        return;
    }

    if (cb) cb(ud, id, false, NULL, _("device.hdmi.change_failed"));
}

static void hdmi_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    Xcode6Hdmi *h = self;
    if (strcmp(id, "xcode6.hdmi.safe_reset") == 0) {
        int e = 0;
        bool ok = write_sysfs_str(h->sysfs_dir, "mode", "1920x1080p60", &e);
        ok &= write_sysfs_str(h->sysfs_dir, "hdr_mode", "off", &e);
        ok &= write_sysfs_str(h->sysfs_dir, "bpc", "8", &e);
        xcode6_state_set_hdr("off");
        xcode6_state_set_bpc("8");
        refresh_hdmi(h);
        if (h->host && h->host->emit) h->host->emit(h->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (ok) {
            if (cb) cb(ud, id, true, NULL, _("device.hdmi.reset_applied"));
        } else {
            AugmaError err;
            augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "safe_reset: %s", strerror(e));
            if (cb) cb(ud, id, false, &err, NULL);
        }
    }
}

static void hdmi_refresh(void *self) {
    refresh_hdmi(self);
}

static void hdmi_standby(AugmaDeviceModule *m, bool on) {
    Xcode6Hdmi *h = (Xcode6Hdmi *)m;
    int err = 0;
    if (!write_sysfs_str(h->sysfs_dir, "output", on ? "0" : "1", &err))
        AUGMA_ERR("hdmi", "failed to %s HDMI output: %s", on ? "disable" : "enable", strerror(err));
}

static void receiver_event(void *ud, int fd, uint32_t events) {
    Xcode6Hdmi *h = ud;
    char buf[16];
    int status;
    ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) return;
    buf[n] = 0;
    if (events && sscanf(buf, "%d", &status) == 1 && status >= 0)
        h->host->emit(h->host, AUGMA_EV_RECEIVER_VOLUME, &status);
}

static AugmaDeviceModule *hdmi_create(AugmaHost *host, struct json_object *cfg, AugmaError *err) {
    const char *dir = augma_json_get_str(cfg, "sysfs_dir", "/sys/devices/platform/soc/ffee0000.hdmi");
    char probe[384];
    snprintf(probe, sizeof(probe), "%s/mode", dir);
    if (access(probe, R_OK) != 0) {
        if (err) augma_error_set(err, AUGMA_ERR_CONFIG, "%s not accessible", dir);
        return NULL;
    }

    xcode6_state_init(host ? host->state_dir : NULL);

    Xcode6Hdmi *h = calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->base.ops = &augma_devmod_xcode6_hdmi;
    h->host = host;
    h->receiver_fd = open("/sys/bus/platform/devices/ffeef450.frontpanel/audio_status", O_RDONLY | O_CLOEXEC);
    if (h->receiver_fd >= 0 && host && host->loop) {
        receiver_event(h, h->receiver_fd, 0);
        h->receiver_watch = augma_loop_add_fd(host->loop, h->receiver_fd, AUGMA_IO_ERR, receiver_event, h);
    }
    augma_strlcpy(h->sysfs_dir, dir, sizeof(h->sysfs_dir));
    if (!host->startup_standby) hdmi_standby(&h->base, false);

    const char *hdr_ids[7] = { "auto", "off", "hlg2hdr10", "hlg2sdr", "pq2sdr", "hlg", "pq" };
    const char *hdr_lbl[7] = { _("device.hdmi.hdr_auto"), _("device.hdmi.hdr_sdr_off"), _("device.hdmi.hdr10_hlg_pq"),
                               _("device.hdmi.sdr_hlg_sdr"), _("device.hdmi.sdr_pq_sdr"), _("device.hdmi.hlg_native"), _("device.hdmi.pq_native") };
    for (int i = 0; i < 7; i++) {
        augma_strlcpy(h->hdr_opts[i].id, hdr_ids[i], 32);
        augma_strlcpy(h->hdr_opts[i].label, hdr_lbl[i], 48);
    }
    const char *bpc_ids[3] = { "auto", "10", "8" };
    const char *bpc_lbl[3] = { "Auto", "10-bit", "8-bit" };
    for (int i = 0; i < 3; i++) {
        augma_strlcpy(h->bpc_opts[i].id, bpc_ids[i], 32);
        augma_strlcpy(h->bpc_opts[i].label, bpc_lbl[i], 48);
    }

    h->descs[0] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.mode", .label = NI_("device.hdmi.reset_action01"),
        .hint = NI_("device.hdmi.reset_action02"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .flags = AUGMA_SETTING_F_CONFIRM_APPLIED, .order = 10,
    };
    h->descs[1] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.hdr_mode", .label = NI_("device.hdmi.reset_action03"),
        .hint = NI_("device.hdmi.reset_action04"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .order = 20,
        .options = h->hdr_opts, .n_options = 7,
    };
    h->descs[2] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.bpc", .label = NI_("device.hdmi.reset_action05"),
        .hint = NI_("device.hdmi.reset_action06"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .flags = AUGMA_SETTING_F_CONFIRM_APPLIED, .order = 30,
        .options = h->bpc_opts, .n_options = 3,
    };
    h->descs[3] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.hdr_force", .label = NI_("device.hdmi.reset_action07"),
        .hint = NI_("device.hdmi.reset_action08"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_TOGGLE, .order = 40,
    };
    h->descs[4] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.safe_reset", .label = NI_("device.hdmi.reset_action09"),
        .hint = NI_("device.hdmi.reset_action10"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_DANGER,
        .order = 50, .hotkey = ACT_OUTPUT_RESET,
    };
    h->descs[5] = (AugmaSettingDesc){
        .id = "xcode6.hdmi.link", .label = NI_("device.hdmi.reset_action11"),
        .hint = NI_("device.hdmi.reset_action12"),
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE, .order = 60,
    };

    h->provider = (AugmaSettingsProvider){
        .name = "xcode6-hdmi",
        .self = h,
        .count = hdmi_count,
        .describe = hdmi_describe,
        .get = hdmi_get,
        .set = hdmi_set,
        .invoke = hdmi_invoke,
        .refresh = hdmi_refresh,
    };

    refresh_hdmi(h);
    return &h->base;
}

static void hdmi_destroy(AugmaDeviceModule *m) {
    Xcode6Hdmi *h = (Xcode6Hdmi *)m;
    if (h->receiver_watch > 0) augma_loop_remove_fd(h->host->loop, h->receiver_watch);
    if (h->receiver_fd >= 0) close(h->receiver_fd);
    free(h);
}
static const AugmaSettingsProvider *hdmi_settings(AugmaDeviceModule *m) {
    return &((Xcode6Hdmi *)m)->provider;
}

static size_t hdmi_badges(AugmaDeviceModule *m, AugmaBadge *out, size_t max) {
    Xcode6Hdmi *h = (Xcode6Hdmi *)m;
    size_t n = 0;
    if (n < max && h->current_mode[0]) {
        const char *lbl = h->current_mode;
        if (strncmp(h->current_mode, "3840x2160p60", 12) == 0 ||
            strncmp(h->current_mode, "3840x2160p5994", 14) == 0) lbl = "4K60";
        else if (strncmp(h->current_mode, "3840x2160p30", 12) == 0 ||
                 strncmp(h->current_mode, "3840x2160p2997", 14) == 0) lbl = "4K30";
        else if (strncmp(h->current_mode, "1920x1080p60", 12) == 0 ||
                 strncmp(h->current_mode, "1920x1080p5994", 14) == 0) lbl = "1080p60";
        augma_strlcpy(out[n].label, lbl, 24);
        out[n].style = AUGMA_BADGE_ACCENT;
        n++;
    }
    if (n < max) {
        const char *hid = h->active_hdr[0] ? h->active_hdr : h->hdr_opts[h->hdr_idx].id;
        const char *hlbl = NULL;
        AugmaBadgeStyle hstyle = AUGMA_BADGE_ACCENT;
        if (strcmp(hid, "hlg2hdr10") == 0) {
            hlbl = _("device.hdmi.badge_hdr10_hlg_pq");
        } else if (strcmp(hid, "hlg") == 0) {
            hlbl = _("device.hdmi.badge_hlg");
        } else if (strcmp(hid, "pq") == 0) {
            hlbl = _("device.hdmi.badge_hdr10_pq");
        } else if (strcmp(hid, "hlg2sdr") == 0 || strcmp(hid, "pq2sdr") == 0) {
            hlbl = _("device.hdmi.badge_sdr_tone");
            hstyle = AUGMA_BADGE_NEUTRAL;
        } else if (strcmp(hid, "off") == 0) {
            hlbl = _("device.hdmi.badge_sdr");
            hstyle = AUGMA_BADGE_NEUTRAL;
        }
        if (hlbl) {
            augma_strlcpy(out[n].label, hlbl, 24);
            out[n].style = hstyle;
            n++;
        }
    }
    if (n < max && h->bpc_effective >= 10) {
        augma_strlcpy(out[n].label, "10-BIT", 24);
        out[n].style = AUGMA_BADGE_NEUTRAL;
        n++;
    }
    return n;
}

static void hdmi_poll(AugmaDeviceModule *m) {
    refresh_hdmi((Xcode6Hdmi *)m);
}

const AugmaDeviceModuleOps augma_devmod_xcode6_hdmi = {
    .name = "xcode6-hdmi",
    .create = hdmi_create,
    .destroy = hdmi_destroy,
    .settings = hdmi_settings,
    .badges = hdmi_badges,
    .poll = hdmi_poll,
    .standby = hdmi_standby,
};
