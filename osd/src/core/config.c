#include "core/i18n.h"
#include "core/config.h"
#include "augma-build-config.h"
#include "core/log.h"
#include "input/keymap.h"
#include "util/json_util.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t g_state_mutex = PTHREAD_MUTEX_INITIALIZER;

void augma_resolve_default_config_path(char *out, size_t n) {
    if (!out || n == 0) return;
    const char *env_cfg = getenv("AUGMA_CONFIG");
    if (env_cfg && env_cfg[0]) {
        augma_strlcpy(out, env_cfg, n);
        return;
    }
    const char *env_dir = getenv("AUGMA_CONFIG_DIR");
    if (env_dir && env_dir[0]) {
        snprintf(out, n, "%s/config.json", env_dir);
        return;
    }
    if (access(AUGMA_DEFAULT_CONFIG, R_OK) == 0 || geteuid() == 0) {
        augma_strlcpy(out, AUGMA_DEFAULT_CONFIG, n);
        return;
    }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        snprintf(out, n, "%s/augma/config.json", xdg);
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(out, n, "%s/.config/augma/config.json", home);
        return;
    }
    augma_strlcpy(out, AUGMA_DEFAULT_CONFIG, n);
}

static bool resolve_profile_path(const char *name_or_path, char *out, size_t n) {
    if (!name_or_path || !name_or_path[0]) name_or_path = AUGMA_DEFAULT_PROFILE;
    if (name_or_path[0] == '/') {
        augma_strlcpy(out, name_or_path, n);
        return access(out, R_OK) == 0;
    }
    const char *env_dd = getenv("AUGMA_DATADIR");
    if (env_dd && env_dd[0]) {
        snprintf(out, n, "%s/profiles/%s.json", env_dd, name_or_path);
        if (access(out, R_OK) == 0) return true;
    }
    snprintf(out, n, "%s/profiles/%s.json", AUGMA_DATADIR, name_or_path);
    if (access(out, R_OK) == 0) return true;
    snprintf(out, n, "%s/profiles/%s.json", AUGMA_SOURCE_ROOT, name_or_path);
    if (access(out, R_OK) == 0) return true;
    snprintf(out, n, "profiles/%s.json", name_or_path);
    return access(out, R_OK) == 0;
}

static bool dir_is_writable_or_creatable(const char *dir) {
    if (!dir || !dir[0]) return false;
    if (access(dir, W_OK) == 0) return true;
    if (mkdir(dir, 0755) == 0) return true;
    return false;
}

static void resolve_runtime_state_dir(char *state_dir, size_t n) {
    if (dir_is_writable_or_creatable(state_dir)) return;
    const char *xdg = getenv("XDG_STATE_HOME");
    if (xdg && xdg[0]) {
        snprintf(state_dir, n, "%s/augma", xdg);
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(state_dir, n, "%s/.local/state/augma", home);
    }
}

void augma_remote_init_defaults(AugmaRemoteProfile *r) {
    if (!r) return;
    memset(r, 0, sizeof(*r));
    augma_strlcpy(r->id, "default", sizeof(r->id));
    augma_strlcpy(r->name, _("config.remote.default_name"), sizeof(r->name));
    r->numpad = AUGMA_NUMPAD_JP12;
    augma_strlcpy(r->labels.ok, _("config.remote.ok"), sizeof(r->labels.ok));
    augma_strlcpy(r->labels.back, _("config.remote.back"), sizeof(r->labels.back));
    augma_strlcpy(r->labels.exit, _("config.remote.exit"), sizeof(r->labels.exit));
    augma_strlcpy(r->labels.menu, _("config.remote.home"), sizeof(r->labels.menu));
    augma_strlcpy(r->labels.tools, _("config.remote.tools"), sizeof(r->labels.tools));
    augma_strlcpy(r->labels.epg, _("config.remote.epg"), sizeof(r->labels.epg));
    augma_strlcpy(r->labels.info, _("config.remote.info"), sizeof(r->labels.info));
    augma_strlcpy(r->labels.display, _("config.remote.display"), sizeof(r->labels.display));
    augma_strlcpy(r->labels.ch_step, _("config.remote.channel_step"), sizeof(r->labels.ch_step));
    augma_strlcpy(r->labels.data, _("config.remote.data"), sizeof(r->labels.data));
    augma_strlcpy(r->labels.direct_input, _("config.remote.direct_input"), sizeof(r->labels.direct_input));
    augma_strlcpy(r->labels.subtitle, _("config.remote.subtitle"), sizeof(r->labels.subtitle));
    augma_strlcpy(r->labels.audio_track, _("config.remote.audio_track"), sizeof(r->labels.audio_track));
    augma_strlcpy(r->labels.output_reset, _("config.remote.output_reset"), sizeof(r->labels.output_reset));
    augma_strlcpy(r->labels.band, _("config.remote.band"), sizeof(r->labels.band));
    augma_strlcpy(r->labels.colors, _("config.remote.colors"), sizeof(r->labels.colors));
}

static uint32_t parse_remote_cap_name(const char *s) {
    if (!s) return 0;
    if (strcmp(s, "power") == 0) return AUGMA_RCAP_POWER;
    if (strcmp(s, "info") == 0) return AUGMA_RCAP_INFO;
    if (strcmp(s, "display") == 0) return AUGMA_RCAP_DISPLAY;
    if (strcmp(s, "output_reset") == 0) return AUGMA_RCAP_OUTPUT_RESET;
    if (strcmp(s, "subtitle") == 0) return AUGMA_RCAP_SUBTITLE;
    if (strcmp(s, "direct_input") == 0) return AUGMA_RCAP_DIRECT_INPUT;
    if (strcmp(s, "digits_10") == 0) return AUGMA_RCAP_DIGITS_10;
    if (strcmp(s, "digits_12") == 0) return AUGMA_RCAP_DIGITS_12;
    if (strcmp(s, "audio_track") == 0) return AUGMA_RCAP_AUDIO_TRACK;
    if (strcmp(s, "mute") == 0) return AUGMA_RCAP_MUTE;
    if (strcmp(s, "volume") == 0) return AUGMA_RCAP_VOLUME;
    if (strcmp(s, "ch_step") == 0) return AUGMA_RCAP_CH_STEP;
    if (strcmp(s, "band_keys") == 0) return AUGMA_RCAP_BAND_KEYS;
    if (strcmp(s, "data") == 0) return AUGMA_RCAP_DATA;
    if (strcmp(s, "epg") == 0) return AUGMA_RCAP_EPG;
    if (strcmp(s, "menu") == 0) return AUGMA_RCAP_MENU;
    if (strcmp(s, "tools") == 0) return AUGMA_RCAP_TOOLS;
    if (strcmp(s, "exit") == 0) return AUGMA_RCAP_EXIT;
    if (strcmp(s, "color_keys") == 0) return AUGMA_RCAP_COLOR_KEYS;
    if (strcmp(s, "transport") == 0) return AUGMA_RCAP_TRANSPORT;
    return 0;
}

static void extract_remote_fields(AugmaRemoteProfile *r, struct json_object *obj) {
    if (!r || !obj) return;
    const char *id = augma_json_get_str(obj, "id", NULL);
    if (id && id[0]) augma_strlcpy(r->id, id, sizeof(r->id));
    const char *name = augma_json_get_str(obj, "name", NULL);
    if (name && name[0]) augma_strlcpy(r->name, name, sizeof(r->name));

    const char *np = augma_json_get_str(obj, "numpad", NULL);
    if (np && np[0]) {
        r->numpad_explicit = true;
        if (strcmp(np, "none") == 0) r->numpad = AUGMA_NUMPAD_NONE;
        else if (strcmp(np, "digits10") == 0) r->numpad = AUGMA_NUMPAD_DIGITS10;
        else r->numpad = AUGMA_NUMPAD_JP12;
    }

    struct json_object *caps = augma_json_get_arr(obj, "capabilities");
    if (caps) {
        r->caps_explicit = true;
        r->caps = 0;
        size_t n = json_object_array_length(caps);
        for (size_t i = 0; i < n; i++) {
            struct json_object *v = json_object_array_get_idx(caps, i);
            if (v && json_object_is_type(v, json_type_string)) {
                r->caps |= parse_remote_cap_name(json_object_get_string(v));
            }
        }
    }

    struct json_object *lbl = augma_json_get_obj(obj, "labels");
    if (lbl) {
        const char *s;
        if ((s = augma_json_get_str(lbl, "ok", NULL)) && s[0]) augma_strlcpy(r->labels.ok, s, sizeof(r->labels.ok));
        if ((s = augma_json_get_str(lbl, "back", NULL)) && s[0]) augma_strlcpy(r->labels.back, s, sizeof(r->labels.back));
        if ((s = augma_json_get_str(lbl, "exit", NULL)) && s[0]) augma_strlcpy(r->labels.exit, s, sizeof(r->labels.exit));
        if ((s = augma_json_get_str(lbl, "menu", NULL)) && s[0]) augma_strlcpy(r->labels.menu, s, sizeof(r->labels.menu));
        if ((s = augma_json_get_str(lbl, "tools", NULL)) && s[0]) augma_strlcpy(r->labels.tools, s, sizeof(r->labels.tools));
        if ((s = augma_json_get_str(lbl, "epg", NULL)) && s[0]) augma_strlcpy(r->labels.epg, s, sizeof(r->labels.epg));
        if ((s = augma_json_get_str(lbl, "info", NULL)) && s[0]) augma_strlcpy(r->labels.info, s, sizeof(r->labels.info));
        if ((s = augma_json_get_str(lbl, "display", NULL)) && s[0]) augma_strlcpy(r->labels.display, s, sizeof(r->labels.display));
        if ((s = augma_json_get_str(lbl, "ch_step", NULL)) && s[0]) augma_strlcpy(r->labels.ch_step, s, sizeof(r->labels.ch_step));
        if ((s = augma_json_get_str(lbl, "data", NULL)) && s[0]) augma_strlcpy(r->labels.data, s, sizeof(r->labels.data));
        if ((s = augma_json_get_str(lbl, "direct_input", NULL)) && s[0]) augma_strlcpy(r->labels.direct_input, s, sizeof(r->labels.direct_input));
        if ((s = augma_json_get_str(lbl, "subtitle", NULL)) && s[0]) augma_strlcpy(r->labels.subtitle, s, sizeof(r->labels.subtitle));
        if ((s = augma_json_get_str(lbl, "audio_track", NULL)) && s[0]) augma_strlcpy(r->labels.audio_track, s, sizeof(r->labels.audio_track));
        if ((s = augma_json_get_str(lbl, "output_reset", NULL)) && s[0]) augma_strlcpy(r->labels.output_reset, s, sizeof(r->labels.output_reset));
        if ((s = augma_json_get_str(lbl, "band", NULL)) && s[0]) augma_strlcpy(r->labels.band, s, sizeof(r->labels.band));
        if ((s = augma_json_get_str(lbl, "colors", NULL)) && s[0]) augma_strlcpy(r->labels.colors, s, sizeof(r->labels.colors));
    }
}

void augma_remote_derive_from_keymap(AugmaRemoteProfile *r, const AugmaKeymap *km) {
    if (!r || !km) return;
    uint32_t derived = 0;
    if (augma_keymap_has_action(km, ACT_POWER) || augma_keymap_has_action(km, ACT_STANDBY))
        derived |= AUGMA_RCAP_POWER;
    if (augma_keymap_has_action(km, ACT_INFO))         derived |= AUGMA_RCAP_INFO;
    if (augma_keymap_has_action(km, ACT_DISPLAY))      derived |= AUGMA_RCAP_DISPLAY;
    if (augma_keymap_has_action(km, ACT_OUTPUT_RESET)) derived |= AUGMA_RCAP_OUTPUT_RESET;
    if (augma_keymap_has_action(km, ACT_SUBTITLE))     derived |= AUGMA_RCAP_SUBTITLE;
    if (augma_keymap_has_action(km, ACT_DIRECT_INPUT)) derived |= AUGMA_RCAP_DIRECT_INPUT;

    bool has_digits10 = false;
    for (int d = ACT_DIGIT_0; d <= ACT_DIGIT_9; d++) {
        if (augma_keymap_has_action(km, (AugmaAction)d)) { has_digits10 = true; break; }
    }
    bool has_digits12 = augma_keymap_has_action(km, ACT_DIGIT_11) || augma_keymap_has_action(km, ACT_DIGIT_12);
    if (has_digits10) derived |= AUGMA_RCAP_DIGITS_10;
    if (has_digits12) derived |= AUGMA_RCAP_DIGITS_12;

    if (augma_keymap_has_action(km, ACT_AUDIO_TRACK))  derived |= AUGMA_RCAP_AUDIO_TRACK;
    if (augma_keymap_has_action(km, ACT_MUTE))         derived |= AUGMA_RCAP_MUTE;
    if (augma_keymap_has_action(km, ACT_VOL_UP) || augma_keymap_has_action(km, ACT_VOL_DOWN))
        derived |= AUGMA_RCAP_VOLUME;
    if (augma_keymap_has_action(km, ACT_CH_UP) || augma_keymap_has_action(km, ACT_CH_DOWN))
        derived |= AUGMA_RCAP_CH_STEP;
    if (augma_keymap_has_action(km, ACT_BAND_GR) || augma_keymap_has_action(km, ACT_BAND_BS) ||
        augma_keymap_has_action(km, ACT_BAND_CS) || augma_keymap_has_action(km, ACT_BAND_BS4K) ||
        augma_keymap_has_action(km, ACT_BAND_NEXT))
        derived |= AUGMA_RCAP_BAND_KEYS;
    if (augma_keymap_has_action(km, ACT_DATA))         derived |= AUGMA_RCAP_DATA;
    if (augma_keymap_has_action(km, ACT_EPG))          derived |= AUGMA_RCAP_EPG;
    if (augma_keymap_has_action(km, ACT_MENU))         derived |= AUGMA_RCAP_MENU;
    if (augma_keymap_has_action(km, ACT_TOOLS))        derived |= AUGMA_RCAP_TOOLS;
    if (augma_keymap_has_action(km, ACT_EXIT))         derived |= AUGMA_RCAP_EXIT;
    if (augma_keymap_has_action(km, ACT_COLOR_BLUE) || augma_keymap_has_action(km, ACT_COLOR_RED) ||
        augma_keymap_has_action(km, ACT_COLOR_GREEN) || augma_keymap_has_action(km, ACT_COLOR_YELLOW))
        derived |= AUGMA_RCAP_COLOR_KEYS;
    if (augma_keymap_has_action(km, ACT_PLAY_PAUSE) || augma_keymap_has_action(km, ACT_STOP))
        derived |= AUGMA_RCAP_TRANSPORT;

    if (!r->caps_explicit) {
        r->caps = derived;
    }
    if (!r->numpad_explicit) {
        if (has_digits12) r->numpad = AUGMA_NUMPAD_JP12;
        else if (has_digits10) r->numpad = AUGMA_NUMPAD_DIGITS10;
        else r->numpad = AUGMA_NUMPAD_NONE;
    }
}

void augma_remote_format_summary(const AugmaRemoteProfile *r, char *out, size_t n) {
    if (!out || n == 0) return;
    out[0] = '\0';
    if (!r) return;

    char caps_buf[128] = {0};
    const char *parts[8];
    size_t np = 0;

    if (r->numpad == AUGMA_NUMPAD_JP12) parts[np++] = _("config.remote.numpad_12");
    else if (r->numpad == AUGMA_NUMPAD_DIGITS10) parts[np++] = _("config.remote.numpad_10");
    else parts[np++] = _("config.remote.numpad_dpad");

    if (r->caps & AUGMA_RCAP_COLOR_KEYS)   parts[np++] = _("config.remote.color_keys");
    if (r->caps & AUGMA_RCAP_DATA)         parts[np++] = "d";
    if (r->caps & AUGMA_RCAP_SUBTITLE)     parts[np++] = _("config.remote.subtitle");
    if (r->caps & AUGMA_RCAP_AUDIO_TRACK)  parts[np++] = _("config.remote.audio_track");
    if (r->caps & AUGMA_RCAP_OUTPUT_RESET) parts[np++] = _("config.remote.output_reset");

    size_t pos = 0;
    for (size_t i = 0; i < np && pos + 4 < sizeof(caps_buf); i++) {
        pos += (size_t)snprintf(caps_buf + pos, sizeof(caps_buf) - pos, "%s%s",
                                i ? " / " : "", parts[i]);
    }

    const char *name = r->name[0] ? r->name : (r->id[0] ? r->id : _("config.remote.default_name"));
    if (caps_buf[0]) {
        snprintf(out, n, "%s (%s)", name, caps_buf);
    } else {
        augma_strlcpy(out, name, n);
    }
}

static void init_defaults(AugmaConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    augma_strlcpy(cfg->profile_id, AUGMA_DEFAULT_PROFILE, sizeof(cfg->profile_id));
    augma_strlcpy(cfg->profile_display_name, "Augma", sizeof(cfg->profile_display_name));
    augma_strlcpy(cfg->keymap, "default", sizeof(cfg->keymap));
    augma_strlcpy(cfg->theme, "sao", sizeof(cfg->theme));
    cfg->color_scheme = AUGMA_SCHEME_LIGHT;
    augma_strlcpy(cfg->locale, "ja", sizeof(cfg->locale));
    augma_strlcpy(cfg->font_ui,
        "Kosugi Maru, Rounded M+ 1m for ARIB, Noto Sans CJK JP, IPAPGothic, WenQuanYi Zen Hei, DejaVu Sans",
        sizeof(cfg->font_ui));
    augma_strlcpy(cfg->state_dir, AUGMA_DEFAULT_STATE_DIR, sizeof(cfg->state_dir));
    augma_strlcpy(cfg->wl_socket, "wayland-augma", sizeof(cfg->wl_socket));
    augma_strlcpy(cfg->osd_surface, "auto", sizeof(cfg->osd_surface));
    cfg->overscan_inset_pct = 0.0;
    cfg->max_fps = 30;
    memset(&cfg->decoders, 0, sizeof(cfg->decoders));

    augma_strlcpy(cfg->tv_adapter, "mirakurun", sizeof(cfg->tv_adapter));
    cfg->n_endpoints = 1;
    augma_strlcpy(cfg->endpoints[0].name, "local", sizeof(cfg->endpoints[0].name));
    augma_strlcpy(cfg->endpoints[0].url, "http://127.0.0.1:40772", sizeof(cfg->endpoints[0].url));
    augma_strlcpy(cfg->tv_endpoint, "local", sizeof(cfg->tv_endpoint));
    augma_strlcpy(cfg->tv_priority_mode, "remote", sizeof(cfg->tv_priority_mode));
    cfg->tv_priority = 0;
    cfg->tv_max_force_priority = 2;
    cfg->tv_preflight = true;
    cfg->tv_decode = true;
    cfg->tv_timeout_ms = 5000;
    cfg->epg_refresh_s = 120;

    cfg->splash_timeout_ms = 1500;
    cfg->banner_timeout_ms = 4000;
    cfg->zap_timeout_ms = 1800;
    cfg->direct_timeout_ms = 3500;
    cfg->alert_timeout_ms = 3500;
    cfg->volume_timeout_ms = 2500;
    cfg->repeat_hz = 12;
    augma_strlcpy(cfg->power_action, "standby", sizeof(cfg->power_action));
    cfg->autoplay = true;
    cfg->transitions = true;
    augma_strlcpy(cfg->zap_mode, "jp12", sizeof(cfg->zap_mode));
    cfg->zap_mode_explicit = false;
    augma_strlcpy(cfg->color_bands[0], "GR",   sizeof(cfg->color_bands[0]));
    augma_strlcpy(cfg->color_bands[1], "BS",   sizeof(cfg->color_bands[1]));
    augma_strlcpy(cfg->color_bands[2], "CS",   sizeof(cfg->color_bands[2]));
    augma_strlcpy(cfg->color_bands[3], "BS4K", sizeof(cfg->color_bands[3]));

    augma_remote_init_defaults(&cfg->remote);
}

static void extract_tv_fields(AugmaConfig *cfg, struct json_object *tv) {
    if (!tv) return;
    const char *ad = augma_json_get_str(tv, "adapter", NULL);
    if (ad && ad[0]) augma_strlcpy(cfg->tv_adapter, ad, sizeof(cfg->tv_adapter));

    struct json_object *eps = augma_json_get_arr(tv, "endpoints");
    if (eps && json_object_array_length(eps) > 0) {
        cfg->n_endpoints = 0;
        size_t n = json_object_array_length(eps);
        for (size_t i = 0; i < n && cfg->n_endpoints < AUGMA_MAX_ENDPOINTS; i++) {
            struct json_object *e = json_object_array_get_idx(eps, i);
            const char *en = augma_json_get_str(e, "name", NULL);
            const char *eu = augma_json_get_str(e, "url", NULL);
            if (en && eu && en[0] && eu[0]) {
                augma_strlcpy(cfg->endpoints[cfg->n_endpoints].name, en, sizeof(cfg->endpoints[0].name));
                augma_strlcpy(cfg->endpoints[cfg->n_endpoints].url, eu, sizeof(cfg->endpoints[0].url));
                cfg->n_endpoints++;
            }
        }
    }

    const char *ep = augma_json_get_str(tv, "endpoint", NULL);
    if (ep && ep[0]) augma_strlcpy(cfg->tv_endpoint, ep, sizeof(cfg->tv_endpoint));
    const char *pm = augma_json_get_str(tv, "priority_mode", NULL);
    struct json_object *pv = NULL;
    bool has_prio = json_object_object_get_ex(tv, "priority", &pv) && pv;
    if (pm && (strcmp(pm, "local") == 0 || strcmp(pm, "remote") == 0)) {
        augma_strlcpy(cfg->tv_priority_mode, pm, sizeof(cfg->tv_priority_mode));
        cfg->tv_priority = (strcmp(pm, "remote") == 0) ? 0 : 1;
        if (has_prio) {
            cfg->tv_priority = augma_json_get_int(tv, "priority", cfg->tv_priority);
            if (cfg->tv_priority < 0) cfg->tv_priority = 0;
        }
    } else if (has_prio) {
        cfg->tv_priority = augma_json_get_int(tv, "priority", cfg->tv_priority);
        if (cfg->tv_priority < 0) cfg->tv_priority = 0;
        augma_strlcpy(cfg->tv_priority_mode, cfg->tv_priority <= 0 ? "remote" : "local",
                      sizeof(cfg->tv_priority_mode));
    }
    cfg->tv_max_force_priority = augma_json_get_int(tv, "max_force_priority", cfg->tv_max_force_priority);
    cfg->tv_preflight = augma_json_get_bool(tv, "preflight", cfg->tv_preflight);
    cfg->tv_decode = augma_json_get_bool(tv, "decode", cfg->tv_decode);
    cfg->tv_timeout_ms = augma_json_get_int(tv, "timeout_ms", cfg->tv_timeout_ms);
    cfg->epg_refresh_s = augma_json_get_int(tv, "epg_refresh_s", cfg->epg_refresh_s);
}

static void extract_ui_fields(AugmaConfig *cfg, struct json_object *ui) {
    if (!ui) return;
    cfg->banner_timeout_ms = augma_json_get_int(ui, "banner_timeout_ms", cfg->banner_timeout_ms);
    cfg->zap_timeout_ms = augma_json_get_int(ui, "zap_timeout_ms", cfg->zap_timeout_ms);
    cfg->direct_timeout_ms = augma_json_get_int(ui, "direct_timeout_ms", cfg->direct_timeout_ms);
    cfg->alert_timeout_ms = augma_json_get_int(ui, "alert_timeout_ms", cfg->alert_timeout_ms);
    cfg->volume_timeout_ms = augma_json_get_int(ui, "volume_timeout_ms", cfg->volume_timeout_ms);
    cfg->repeat_hz = augma_json_get_int(ui, "repeat_hz", cfg->repeat_hz);
    const char *pa = augma_json_get_str(ui, "power_action", NULL);
    if (pa && pa[0]) augma_strlcpy(cfg->power_action, pa, sizeof(cfg->power_action));
    cfg->autoplay = augma_json_get_bool(ui, "autoplay", cfg->autoplay);
    cfg->transitions = augma_json_get_bool(ui, "transitions", cfg->transitions);
    const char *zm = augma_json_get_str(ui, "zap_mode", NULL);
    if (zm && zm[0]) {
        augma_strlcpy(cfg->zap_mode, zm, sizeof(cfg->zap_mode));
        cfg->zap_mode_explicit = true;
    }
    struct json_object *cb = augma_json_get_obj(ui, "color_bands");
    if (cb) {
        static const char *const K[4] = { "BLUE", "RED", "GREEN", "YELLOW" };
        for (int i = 0; i < 4; i++) {
            const char *b = augma_json_get_str(cb, K[i], NULL);
            if (b && b[0]) augma_strlcpy(cfg->color_bands[i], b, sizeof(cfg->color_bands[i]));
        }
    }
}

bool augma_config_load(AugmaConfig *cfg, const char *config_path, const char *force_profile) {
    init_defaults(cfg);
    if (config_path) augma_strlcpy(cfg->config_path, config_path, sizeof(cfg->config_path));

    struct json_object *root = NULL;
    if (config_path && config_path[0]) {
        char err[256] = {0};
        root = augma_json_load_file(config_path, err, sizeof(err));
        if (!root) {
            AUGMA_WARN("config", "unable to load %s (%s); using defaults", config_path, err);
        }
    }

    const char *profile_name = force_profile;
    if (!profile_name || !profile_name[0]) {
        profile_name = augma_json_get_str(root, "profile", AUGMA_DEFAULT_PROFILE);
    }

    struct json_object *prof = NULL;
    char ppath[512];
    if (resolve_profile_path(profile_name, ppath, sizeof(ppath))) {
        char err[256] = {0};
        prof = augma_json_load_file(ppath, err, sizeof(err));
        if (!prof) AUGMA_WARN("config", "failed parsing profile %s: %s", ppath, err);
    } else {
        AUGMA_WARN("config", "profile '%s' not found; using built-in defaults", profile_name);
    }

    struct json_object *overrides = augma_json_get_obj(root, "profile_overrides");
    struct json_object *merged_prof = augma_json_merge(prof, overrides);
    if (prof) json_object_put(prof);

    /* Apply profile fields */
    augma_strlcpy(cfg->profile_id,
        augma_json_get_str(merged_prof, "id", profile_name), sizeof(cfg->profile_id));
    augma_strlcpy(cfg->profile_display_name,
        augma_json_get_str(merged_prof, "display_name", cfg->profile_id), sizeof(cfg->profile_display_name));

    const char *pkm = augma_json_get_str(merged_prof, "keymap", NULL);
    if (pkm && pkm[0]) augma_strlcpy(cfg->keymap, pkm, sizeof(cfg->keymap));

    struct json_object *comp = augma_json_get_obj(merged_prof, "compositor");
    if (comp) {
        const char *sock = augma_json_get_str(comp, "socket", NULL);
        if (sock && sock[0]) augma_strlcpy(cfg->wl_socket, sock, sizeof(cfg->wl_socket));
    }

    struct json_object *osd = augma_json_get_obj(merged_prof, "osd");
    if (osd) {
        augma_strlcpy(cfg->osd_surface,
            augma_json_get_str(osd, "surface", cfg->osd_surface), sizeof(cfg->osd_surface));
        cfg->overscan_inset_pct = augma_json_get_double(osd, "overscan_inset_pct", cfg->overscan_inset_pct);
        cfg->max_fps = augma_json_get_int(osd, "max_fps", cfg->max_fps);
        const char *cs = augma_json_get_str(osd, "color_scheme", NULL);
        if (cs && strcmp(cs, "dark") == 0) cfg->color_scheme = AUGMA_SCHEME_DARK;
        else if (cs && strcmp(cs, "light") == 0) cfg->color_scheme = AUGMA_SCHEME_LIGHT;
    }

    extract_ui_fields(cfg, augma_json_get_obj(merged_prof, "ui"));
    extract_remote_fields(&cfg->remote, augma_json_get_obj(merged_prof, "remote"));
    cfg->startup_mode_nvram = augma_json_get_bool(merged_prof, "startup_mode_nvram", false);
    struct json_object *caps = augma_json_get_obj(merged_prof, "capabilities");
    if (caps) {
        struct json_object *decs = augma_json_get_obj(caps, "decoders");
        if (decs) {
            static const struct { const char *key; size_t offset; } CODEC_MAP[] = {
                { "mpeg2", offsetof(AugmaDecoderCaps, mpeg2) },
                { "h264",  offsetof(AugmaDecoderCaps, h264)  },
                { "hevc",  offsetof(AugmaDecoderCaps, hevc)  },
            };
            for (size_t c = 0; c < sizeof(CODEC_MAP) / sizeof(CODEC_MAP[0]); c++) {
                AugmaDecoderCap *cap = (AugmaDecoderCap *)((char *)&cfg->decoders + CODEC_MAP[c].offset);
                struct json_object *val = NULL;
                if (!json_object_object_get_ex(decs, CODEC_MAP[c].key, &val) || !val) continue;
                size_t len = json_object_is_type(val, json_type_array) ? json_object_array_length(val) : 1;
                for (size_t i = 0; i < len; i++) {
                    struct json_object *item = json_object_is_type(val, json_type_array)
                        ? json_object_array_get_idx(val, i) : val;
                    const char *s = json_object_get_string(item);
                    if (!s) continue;
                    int w = 0, h = 0;
                    double fps = 0.0;
                    if (sscanf(s, "%dx%d@%lf", &w, &h, &fps) >= 2 && w > 0 && h > 0) {
                        cap->defined = true;
                        if (w > cap->max_width)  cap->max_width  = w;
                        if (h > cap->max_height) cap->max_height = h;
                        if (fps > cap->max_fps)  cap->max_fps    = fps;
                    }
                }
            }
        }
    }

    /* Apply top-level config overrides */
    bool state_dir_from_json = false;
    if (root) {
        const char *km = augma_json_get_str(root, "keymap", NULL);
        if (km && km[0]) augma_strlcpy(cfg->keymap, km, sizeof(cfg->keymap));
        augma_strlcpy(cfg->theme, augma_json_get_str(root, "theme", cfg->theme), sizeof(cfg->theme));
        const char *rcs = augma_json_get_str(root, "color_scheme", NULL);
        if (rcs && strcmp(rcs, "dark") == 0) cfg->color_scheme = AUGMA_SCHEME_DARK;
        else if (rcs && strcmp(rcs, "light") == 0) cfg->color_scheme = AUGMA_SCHEME_LIGHT;
        augma_strlcpy(cfg->locale, augma_json_get_str(root, "locale", cfg->locale), sizeof(cfg->locale));
        const char *sd = augma_json_get_str(root, "state_dir", NULL);
        if (sd && sd[0]) {
            augma_strlcpy(cfg->state_dir, sd, sizeof(cfg->state_dir));
            state_dir_from_json = true;
        }
        struct json_object *fonts = augma_json_get_obj(root, "fonts");
        if (fonts) {
            const char *fui = augma_json_get_str(fonts, "ui", NULL);
            if (fui && fui[0]) augma_strlcpy(cfg->font_ui, fui, sizeof(cfg->font_ui));
        }
        extract_ui_fields(cfg, augma_json_get_obj(root, "ui"));
        extract_remote_fields(&cfg->remote, augma_json_get_obj(root, "remote"));

        struct json_object *plugins = augma_json_get_arr(root, "plugins");
        if (plugins && json_object_array_length(plugins) > 0) {
            AUGMA_INFO("config", "config.plugins has %zu entries (reserved for v2 overlays)",
                       json_object_array_length(plugins));
        }
    }

    if (!force_profile || strcmp(force_profile, "preview") != 0) {
        if (!state_dir_from_json) {
            const char *env_sd = getenv("AUGMA_STATE_DIR");
            if (env_sd && env_sd[0]) {
                augma_strlcpy(cfg->state_dir, env_sd, sizeof(cfg->state_dir));
            }
        }
        resolve_runtime_state_dir(cfg->state_dir, sizeof(cfg->state_dir));
    }

    /* TV JSON: merge root.tv and profile.tv (profile.tv wins for preview profile forcing mock) */
    struct json_object *root_tv = augma_json_get_obj(root, "tv");
    struct json_object *prof_tv = augma_json_get_obj(merged_prof, "tv");
    if (force_profile && strcmp(force_profile, "preview") == 0) {
        cfg->tv_json = augma_json_merge(root_tv, prof_tv);
    } else {
        cfg->tv_json = augma_json_merge(prof_tv, root_tv);
    }
    extract_tv_fields(cfg, cfg->tv_json);

    /* Multi-route players array, with legacy single "player": {} fallback */
    struct json_object *players_arr = augma_json_get_arr(merged_prof, "players");
    if (players_arr) {
        cfg->players_json = json_object_get(players_arr);
    } else {
        cfg->players_json = json_object_new_array();
        struct json_object *single = augma_json_get_obj(merged_prof, "player");
        if (single) {
            json_object_array_add(cfg->players_json, json_object_get(single));
        } else {
            struct json_object *defp = json_object_new_object();
            json_object_object_add(defp, "adapter", json_object_new_string("noop"));
            json_object_array_add(cfg->players_json, defp);
        }
    }


    /* Device modules array */
    struct json_object *dev = augma_json_get_obj(merged_prof, "device");
    struct json_object *mods = augma_json_get_arr(dev, "modules");
    if (mods) {
        cfg->device_modules_json = json_object_get(mods);
    } else {
        cfg->device_modules_json = json_object_new_array();
    }

    json_object_put(merged_prof);
    if (root) json_object_put(root);
    return true;
}

void augma_config_free(AugmaConfig *cfg) {
    if (!cfg) return;
    if (cfg->tv_json) json_object_put(cfg->tv_json);
    if (cfg->players_json) json_object_put(cfg->players_json);
    if (cfg->device_modules_json) json_object_put(cfg->device_modules_json);
    memset(cfg, 0, sizeof(*cfg));
}

void augma_state_load(const char *state_dir, AugmaPersistedState *st) {
    memset(st, 0, sizeof(*st));
    st->banner_timeout_ms = -1;
    st->autoplay = -1;
    st->volume = -1;
    if (!state_dir || !state_dir[0]) return;
    char path[384];
    snprintf(path, sizeof(path), "%s/state.json", state_dir);
    pthread_mutex_lock(&g_state_mutex);
    struct json_object *obj = augma_json_load_file(path, NULL, 0);
    pthread_mutex_unlock(&g_state_mutex);
    if (!obj) return;
    const char *th = augma_json_get_str(obj, "theme", NULL);
    if (th) augma_strlcpy(st->theme, th, sizeof(st->theme));
    const char *cs = augma_json_get_str(obj, "color_scheme", NULL);
    if (cs) augma_strlcpy(st->color_scheme, cs, sizeof(st->color_scheme));
    st->banner_timeout_ms = augma_json_get_int(obj, "banner_timeout_ms", -1);
    const char *ta = augma_json_get_str(obj, "tv_adapter", NULL);
    if (ta) augma_strlcpy(st->tv_adapter, ta, sizeof(st->tv_adapter));
    const char *te = augma_json_get_str(obj, "tv_endpoint", NULL);
    if (te) augma_strlcpy(st->tv_endpoint, te, sizeof(st->tv_endpoint));
    const char *tpm = augma_json_get_str(obj, "tv_priority_mode", NULL);
    if (tpm) augma_strlcpy(st->tv_priority_mode, tpm, sizeof(st->tv_priority_mode));
    st->last_service = (uint64_t)augma_json_get_int64(obj, "last_service", 0);
    st->autoplay = augma_json_get_int(obj, "autoplay", -1);
    st->startup_standby = augma_json_get_bool(obj, "startup_standby", false);
    augma_strlcpy(st->power_action, augma_json_get_str(obj, "power_action", ""), sizeof(st->power_action));
    st->volume = augma_json_get_int(obj, "volume", -1);
    if (st->volume > 100) st->volume = 100;
    st->muted = augma_json_get_bool(obj, "muted", false);
    st->caption_enabled = augma_json_get_bool(obj, "caption_enabled", false);
    augma_strlcpy(st->caption_language, augma_json_get_str(obj, "caption_language", ""), sizeof(st->caption_language));
    st->n_hidden_services = 0;
    struct json_object *harr = augma_json_get_arr(obj, "hidden_services");
    if (harr) {
        size_t nh = json_object_array_length(harr);
        for (size_t i = 0; i < nh && st->n_hidden_services < AUGMA_MAX_HIDDEN_SERVICES; i++) {
            struct json_object *el = json_object_array_get_idx(harr, i);
            if (!el) continue;
            uint64_t sid = (uint64_t)json_object_get_int64(el);
            if (sid != 0) st->hidden_services[st->n_hidden_services++] = sid;
        }
    }
    json_object_put(obj);
}

bool augma_state_save(const char *state_dir, const AugmaPersistedState *st) {
    if (!state_dir || !state_dir[0] || !st) return false;
    char path[384];
    snprintf(path, sizeof(path), "%s/state.json", state_dir);

    pthread_mutex_lock(&g_state_mutex);
    /* Preserve sibling sections (endpoints, broadcast_clock, xcode6, etc.) in state.json */
    struct json_object *obj = augma_json_load_file(path, NULL, 0);
    if (!obj || !json_object_is_type(obj, json_type_object)) {
        if (obj) json_object_put(obj);
        obj = json_object_new_object();
    }
    if (st->theme[0]) json_object_object_add(obj, "theme", json_object_new_string(st->theme));
    if (st->color_scheme[0]) json_object_object_add(obj, "color_scheme", json_object_new_string(st->color_scheme));
    if (st->banner_timeout_ms >= 0) {
        json_object_object_add(obj, "banner_timeout_ms", json_object_new_int(st->banner_timeout_ms));
    }
    if (st->tv_adapter[0]) json_object_object_add(obj, "tv_adapter", json_object_new_string(st->tv_adapter));
    if (st->tv_endpoint[0]) json_object_object_add(obj, "tv_endpoint", json_object_new_string(st->tv_endpoint));
    if (st->tv_priority_mode[0]) json_object_object_add(obj, "tv_priority_mode", json_object_new_string(st->tv_priority_mode));
    if (st->last_service) json_object_object_add(obj, "last_service", json_object_new_int64((int64_t)st->last_service));
    json_object_object_add(obj, "caption_enabled", json_object_new_boolean(st->caption_enabled));
    if (st->caption_language[0]) json_object_object_add(obj, "caption_language", json_object_new_string(st->caption_language));
    if (st->autoplay >= 0) json_object_object_add(obj, "autoplay", json_object_new_int(st->autoplay));
    json_object_object_add(obj, "startup_standby", json_object_new_boolean(st->startup_standby));
    if (st->power_action[0]) json_object_object_add(obj, "power_action", json_object_new_string(st->power_action));
    if (st->volume >= 0) {
        json_object_object_add(obj, "volume", json_object_new_int(st->volume));
        json_object_object_add(obj, "muted", json_object_new_boolean(st->muted));
    }
    struct json_object *harr = json_object_new_array();
    for (size_t i = 0; i < st->n_hidden_services && i < AUGMA_MAX_HIDDEN_SERVICES; i++) {
        if (st->hidden_services[i] != 0) {
            json_object_array_add(harr, json_object_new_int64((int64_t)st->hidden_services[i]));
        }
    }
    json_object_object_add(obj, "hidden_services", harr);
    bool ok = augma_json_save_file(path, obj);
    json_object_put(obj);
    pthread_mutex_unlock(&g_state_mutex);
    return ok;
}

struct json_object *augma_state_load_section(const char *state_dir, const char *key) {
    if (!state_dir || !state_dir[0] || !key || !key[0]) return NULL;
    char path[384];
    snprintf(path, sizeof(path), "%s/state.json", state_dir);
    pthread_mutex_lock(&g_state_mutex);
    struct json_object *root = augma_json_load_file(path, NULL, 0);
    struct json_object *out = NULL;
    if (root && json_object_is_type(root, json_type_object)) {
        struct json_object *val = NULL;
        if (json_object_object_get_ex(root, key, &val) && val) {
            out = json_object_get(val);
        }
    }
    if (root) json_object_put(root);
    pthread_mutex_unlock(&g_state_mutex);
    return out;
}

bool augma_state_save_section(const char *state_dir, const char *key, struct json_object *val) {
    if (!state_dir || !state_dir[0] || !key || !key[0]) return false;
    char path[384];
    snprintf(path, sizeof(path), "%s/state.json", state_dir);
    pthread_mutex_lock(&g_state_mutex);
    struct json_object *root = augma_json_load_file(path, NULL, 0);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        root = json_object_new_object();
    }
    if (val) {
        json_object_object_add(root, key, json_object_get(val));
    } else {
        json_object_object_del(root, key);
    }
    bool ok = augma_json_save_file(path, root);
    json_object_put(root);
    pthread_mutex_unlock(&g_state_mutex);
    return ok;
}
