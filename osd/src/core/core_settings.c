#include "core/i18n.h"
#include "core/core_settings.h"
#include "core/errors.h"
#include "theme/theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <arpa/inet.h>

struct AugmaCoreSettings {
    AugmaSettingsProvider provider;
    AugmaCoreSettingsCallbacks cbs;

    AugmaSettingDesc descs[48];
    size_t n_descs;

    int32_t audio_volume;
    bool audio_muted;

    AugmaSettingOption theme_opts[8];
    size_t n_theme_opts;
    int32_t theme_idx;

    AugmaSettingOption scheme_opts[2];
    int32_t scheme_idx;

    AugmaSettingOption timeout_opts[4];
    int32_t timeout_vals[4];
    int32_t timeout_idx;

    AugmaSettingOption adapter_opts[2];
    size_t n_adapter_opts;
    int32_t adapter_idx;

    AugmaSettingOption priority_opts[2];
    AugmaSettingOption stream_opts[2];
    int32_t priority_idx;

    AugmaSettingOption endpoint_opts[AUGMA_MAX_ENDPOINTS];
    AugmaTvEndpoint endpoints[AUGMA_MAX_ENDPOINTS];
    size_t n_endpoint_opts;
    int32_t endpoint_idx;
    char single_endpoint[256];
    char channel_name[64], channel_value[32];
    char tuner_name[64], tuner_device[128];
    AugmaSettingOption channel_types[4], tuner_types[3];
    int32_t channel_type, tuner_type;

    bool os_telemetry;
    bool autoplay, standby, startup_standby;
    AugmaSettingOption startup_opts[2];

    char profile_info[128];
    char renderer_info[128];
    char remote_info[96];
};

static bool endpoint_points_local(const AugmaTvEndpoint *ep) {
    if (strncmp(ep->url, "unix://", 7) == 0) return true;
    const char *host = strstr(ep->url, "://");
    if (!host) return false;
    host += 3;
    size_t n = strcspn(host, ":/?#");
    if ((n == 9 && strncmp(host, "localhost", n) == 0) ||
        strncmp(host, "[::1]", 5) == 0) return true;
    char address[INET_ADDRSTRLEN];
    if (n >= sizeof(address)) return false;
    memcpy(address, host, n);
    address[n] = '\0';
    struct in_addr ip;
    return inet_pton(AF_INET, address, &ip) == 1 && (ntohl(ip.s_addr) >> 24) == 127;
}

static bool endpoint_cannot_delete(const AugmaCoreSettings *cs) {
    return cs->n_endpoint_opts <= 1 || strcmp(cs->endpoints[cs->endpoint_idx].name, "local") == 0 ||
           endpoint_points_local(&cs->endpoints[cs->endpoint_idx]);
}

static bool selected_local(const AugmaCoreSettings *cs) {
    return cs->n_endpoint_opts > 0 && endpoint_points_local(&cs->endpoints[cs->endpoint_idx]);
}

static void cs_update_endpoints(AugmaCoreSettings *cs) {
    for (size_t i = 0; i < cs->n_endpoint_opts; i++) {
        augma_strlcpy(cs->endpoint_opts[i].id, cs->endpoints[i].name, 32);
        snprintf(cs->endpoint_opts[i].label, 48, "%.14s (%.29s)", cs->endpoints[i].name, cs->endpoints[i].url);
    }
    for (size_t i = 0; i < cs->n_descs; i++) {
        if (strcmp(cs->descs[i].id, "core.tv.endpoint") == 0)
            cs->descs[i].n_options = cs->n_endpoint_opts;
        if (!strcmp(cs->descs[i].id, "core.tv.tuner") || !strcmp(cs->descs[i].id, "core.tv.gr") ||
            !strcmp(cs->descs[i].id, "core.tv.bscs") || !strcmp(cs->descs[i].id, "core.tv.bs4k") || !strcmp(cs->descs[i].id, "core.tv.stream") ||
            !strcmp(cs->descs[i].id, "core.tv.url")) {
            if (selected_local(cs)) cs->descs[i].flags |= AUGMA_SETTING_F_READONLY;
            else cs->descs[i].flags &= ~AUGMA_SETTING_F_READONLY;
        }
        if (strcmp(cs->descs[i].id, "core.tv.delete") == 0) {
            if (endpoint_cannot_delete(cs)) cs->descs[i].flags |= AUGMA_SETTING_F_READONLY;
            else cs->descs[i].flags &= ~AUGMA_SETTING_F_READONLY;
            augma_strlcpy(cs->descs[i].hint,
                          endpoint_cannot_delete(cs) ? _("settings.endpoint.delete_last_unavailable") : _("settings.endpoint.delete_selected"),
                          sizeof(cs->descs[i].hint));
        }
        if (strcmp(cs->descs[i].id, "core.local.channel.save") == 0 ||
            strcmp(cs->descs[i].id, "core.local.tuner.save") == 0) {
            bool disabled = !selected_local(cs);
            if (strcmp(cs->descs[i].id, "core.local.channel.save") == 0)
                disabled |= !cs->channel_name[0] || !cs->channel_value[0];
            if (strcmp(cs->descs[i].id, "core.local.tuner.save") == 0)
                disabled |= !cs->tuner_name[0] || !cs->tuner_device[0];
            if (disabled) cs->descs[i].flags |= AUGMA_SETTING_F_READONLY;
            else cs->descs[i].flags &= ~AUGMA_SETTING_F_READONLY;
            augma_strlcpy(cs->descs[i].hint,
                          !selected_local(cs) ? _("settings.endpoint.select_local") :
                          disabled ? _("settings.endpoint.enter_name_and_input") : _("settings.endpoint.save_local"),
                          sizeof(cs->descs[i].hint));
        }
    }
}

void augma_core_settings_sources(AugmaCoreSettings *cs, const AugmaConfig *cfg) {
    if (!cs || !cfg || !cfg->n_endpoints) return;
    memcpy(cs->endpoints, cfg->endpoints, cfg->n_endpoints * sizeof(*cfg->endpoints));
    cs->n_endpoint_opts = cfg->n_endpoints;
    cs->endpoint_idx = 0;
    for (size_t i = 0; i < cfg->n_endpoints; i++)
        if (!strcmp(cfg->tv_endpoint, cfg->endpoints[i].name)) cs->endpoint_idx = (int32_t)i;
    cs_update_endpoints(cs);
}

static bool cs_commit_endpoints(AugmaCoreSettings *cs, AugmaTvEndpoint *items, size_t n, int selected) {
    if (!cs->cbs.on_endpoints_changed || !cs->cbs.on_endpoints_changed(cs->cbs.ud, items, n, items[selected].name)) return false;
    memcpy(cs->endpoints, items, n * sizeof(*items));
    cs->n_endpoint_opts = n;
    cs->endpoint_idx = selected;
    cs_update_endpoints(cs);
    return true;
}

static size_t cs_count(void *self) {
    AugmaCoreSettings *cs = self;
    return cs->n_descs;
}

static const AugmaSettingDesc *cs_describe(void *self, size_t idx) {
    AugmaCoreSettings *cs = self;
    if (idx >= cs->n_descs) return NULL;
    return &cs->descs[idx];
}

static bool cs_get(void *self, const char *id, AugmaSettingValue *out) {
    AugmaCoreSettings *cs = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;

    if (strcmp(id, "core.autoplay") == 0) { out->i = cs->autoplay; return true; }
    if (strcmp(id, "core.startup_mode") == 0) { out->i = cs->startup_standby; return true; }
    if (strcmp(id, "core.standby") == 0) { out->i = cs->standby; return true; }

    if (strcmp(id, "core.audio.volume") == 0) {
        out->i = cs->audio_volume;
        return true;
    }
    if (strcmp(id, "core.audio.mute") == 0) {
        out->i = cs->audio_muted ? 1 : 0;
        return true;
    }
    if (strcmp(id, "core.theme") == 0) {
        out->i = cs->theme_idx;
        return true;
    }
    if (strcmp(id, "core.color_scheme") == 0) {
        out->i = cs->scheme_idx;
        return true;
    }
    if (strcmp(id, "core.banner_timeout") == 0) {
        out->i = cs->timeout_idx;
        return true;
    }
    if (strcmp(id, "core.profile") == 0) {
        augma_strlcpy(out->text, cs->profile_info, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.renderer") == 0) {
        augma_strlcpy(out->text, cs->renderer_info, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.tv.adapter") == 0) {
        out->i = cs->adapter_idx;
        return true;
    }
    if (strcmp(id, "core.tv.priority_mode") == 0) {
        out->i = cs->priority_idx;
        return true;
    }
    if (strcmp(id, "core.tv.endpoint") == 0) {
        out->i = cs->endpoint_idx;
        return true;
    }
    if (!strcmp(id, "core.tv.tuner")) { out->i = cs->endpoints[cs->endpoint_idx].tuner_enabled; return true; }
    if (!strcmp(id, "core.tv.stream")) { out->i = cs->endpoints[cs->endpoint_idx].stream_tlv; return true; }
    if (!strcmp(id, "core.tv.gr")) { out->i = cs->endpoints[cs->endpoint_idx].gr; return true; }
    if (!strcmp(id, "core.tv.bscs")) { out->i = cs->endpoints[cs->endpoint_idx].bs_cs; return true; }
    if (!strcmp(id, "core.tv.bs4k")) { out->i = cs->endpoints[cs->endpoint_idx].bs4k; return true; }
    if (strcmp(id, "core.tv.url") == 0) {
        augma_strlcpy(out->text, cs->endpoints[cs->endpoint_idx].url, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.tv.add") == 0) return true;
    if (strcmp(id, "core.tv.delete") == 0) {
        augma_strlcpy(out->text, endpoint_cannot_delete(cs) ? _("settings.endpoint.delete_unavailable") : _("settings.endpoint.delete_action"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.tv.sources") == 0) {
        augma_strlcpy(out->text, _("settings.action.open"), sizeof(out->text));
        return true;
    }
    if (!strcmp(id, "core.local.channel.open") || !strcmp(id, "core.local.tuner.open")) {
        augma_strlcpy(out->text, _("settings.action.open"), sizeof(out->text)); return true;
    }
    if (!strcmp(id, "core.local.channel.type")) { out->i = cs->channel_type; return true; }
    if (!strcmp(id, "core.local.tuner.type")) { out->i = cs->tuner_type; return true; }
    if (!strcmp(id, "core.local.channel.name")) { augma_strlcpy(out->text, cs->channel_name, sizeof(out->text)); return true; }
    if (!strcmp(id, "core.local.channel.value")) { augma_strlcpy(out->text, cs->channel_value, sizeof(out->text)); return true; }
    if (!strcmp(id, "core.local.tuner.name")) { augma_strlcpy(out->text, cs->tuner_name, sizeof(out->text)); return true; }
    if (!strcmp(id, "core.local.tuner.device")) { augma_strlcpy(out->text, cs->tuner_device, sizeof(out->text)); return true; }
    if (!strcmp(id, "core.local.channel.save") || !strcmp(id, "core.local.tuner.save")) {
        augma_strlcpy(out->text, _("settings.action.save"), sizeof(out->text)); return true;
    }
    if (strcmp(id, "core.factory_reset") == 0) {
        augma_strlcpy(out->text, cs->cbs.factory_reset_available ? _("settings.endpoint.delete_last_unavailable0") : _("settings.endpoint.delete_last_unavailable1"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.os_telemetry") == 0) {
        out->i = cs->os_telemetry ? 1 : 0;
        return true;
    }
    if (strcmp(id, "core.remote") == 0) {
        augma_strlcpy(out->text, cs->remote_info, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.audio.cycle") == 0) {
        augma_strlcpy(out->text, _("settings.endpoint.delete_last_unavailable2"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "core.databroadcast.open") == 0) {
        augma_strlcpy(out->text, _("settings.endpoint.delete_last_unavailable3"), sizeof(out->text));
        out->style = AUGMA_BADGE_ACCENT;
        return true;
    }
    if (strcmp(id, "core.channels.hidden") == 0) {
        size_t nh = cs->cbs.get_hidden_count ? cs->cbs.get_hidden_count(cs->cbs.ud) : 0;
        snprintf(out->text, sizeof(out->text), _("settings.endpoint.delete_last_unavailable4"), nh);
        out->style = nh > 0 ? AUGMA_BADGE_WARN : AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "core.channels.unhide_all") == 0) {
        augma_strlcpy(out->text, _("settings.endpoint.delete_last_unavailable5"), sizeof(out->text));
        out->style = AUGMA_BADGE_ACCENT;
        return true;
    }
    if (strcmp(id, "core.about") == 0) {
        augma_strlcpy(out->text, _("settings.endpoint.delete_last_unavailable6"), sizeof(out->text));
        out->style = AUGMA_BADGE_ACCENT;
        return true;
    }
    if (strcmp(id, "core.project_url") == 0) {
        augma_strlcpy(out->text, "https://augma.huggy.moe/", sizeof(out->text));
        out->style = AUGMA_BADGE_ACCENT;
        return true;
    }
    return false;
}

static void cs_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    AugmaCoreSettings *cs = self;
    if (!strcmp(id, "core.local.channel.save") || !strcmp(id, "core.local.tuner.save")) {
        bool channel = !strcmp(id, "core.local.channel.save");
        char reason[256] = {0};
        bool ok = cs->cbs.on_local_config_upsert(cs->cbs.ud, channel ? "channel" : "tuner",
                    channel ? cs->channel_name : cs->tuner_name,
                    channel ? cs->channel_value : cs->tuner_device,
                    channel ? cs->channel_types[cs->channel_type].id : cs->tuner_types[cs->tuner_type].id,
                    reason, sizeof(reason));
        if (!ok) {
            AugmaError e;
            augma_error_info(&e, "ERR_LOCAL_CONFIG", _("settings.endpoint.delete_last_unavailable7"), reason, _("settings.endpoint.delete_last_unavailable8"));
            if (cb) cb(ud, id, false, &e, e.why);
        } else if (cb) cb(ud, id, true, NULL, _("settings.endpoint.delete_last_unavailable9"));
        return;
    }
    if (strcmp(id, "core.factory_reset") == 0) {
        char reason[256] = {0};
        bool ok = cs->cbs.on_factory_reset(cs->cbs.ud, reason, sizeof(reason));
        if (!ok) {
            AugmaError e;
            augma_error_info(&e, "ERR_FACTORY_RESET", _("settings.endpoint.delete_selected0"), reason,
                             _("settings.endpoint.delete_selected1"));
            if (cb) cb(ud, id, false, &e, e.why);
        } else if (cb) cb(ud, id, true, NULL, _("settings.endpoint.delete_selected2"));
        return;
    }
    if (strcmp(id, "core.channels.unhide_all") == 0) {
        if (cs->cbs.on_unhide_all_channels) cs->cbs.on_unhide_all_channels(cs->cbs.ud);
        if (cb) cb(ud, id, true, NULL, _("settings.endpoint.delete_selected3"));
        return;
    }
    if (strcmp(id, "core.tv.delete") == 0) {
        if (endpoint_cannot_delete(cs)) { if (cb) cb(ud, id, false, NULL, _("settings.endpoint.delete_last_unavailable")); return; }
        AugmaTvEndpoint items[AUGMA_MAX_ENDPOINTS];
        memcpy(items, cs->endpoints, sizeof(items));
        int idx = cs->endpoint_idx;
        memmove(&items[idx], &items[idx + 1], (cs->n_endpoint_opts - idx - 1) * sizeof(*items));
        size_t n = cs->n_endpoint_opts - 1;
        if ((size_t)idx >= n) idx = (int)n - 1;
        bool ok = cs_commit_endpoints(cs, items, n, idx);
        if (cb) cb(ud, id, ok, NULL, ok ? _("settings.endpoint.delete_selected4") : _("settings.endpoint.delete_selected5"));
        return;
    }
    if (strcmp(id, "core.audio.cycle") == 0) {
        if (cs->cbs.on_audio_next) {
            cs->cbs.on_audio_next(cs->cbs.ud);
        }
        if (cb) cb(ud, id, true, NULL, _("settings.endpoint.delete_selected6"));
        return;
    }
    if (strcmp(id, "core.databroadcast.open") == 0) {
        bool ok = cs->cbs.on_open_databroadcast && cs->cbs.on_open_databroadcast(cs->cbs.ud);
        if (cb) cb(ud, id, ok, NULL, ok ? _("settings.endpoint.delete_selected7") : _("settings.endpoint.delete_selected8"));
        return;
    }
    if (strcmp(id, "core.about") == 0) {
        if (cs->cbs.on_open_about) {
            cs->cbs.on_open_about(cs->cbs.ud);
        }
        if (cb) cb(ud, id, true, NULL, _("settings.endpoint.delete_selected9"));
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("settings.endpoint.select_local0"));
}

static void cs_set(void *self, const char *id, const AugmaSettingValue *v,
                   AugmaSettingResultCb cb, void *ud) {
    AugmaCoreSettings *cs = self;
    if (strncmp(id, "core.local.", 11) == 0) {
        if (!strcmp(id, "core.local.channel.name")) augma_strlcpy(cs->channel_name, v->text, sizeof(cs->channel_name));
        else if (!strcmp(id, "core.local.channel.value")) augma_strlcpy(cs->channel_value, v->text, sizeof(cs->channel_value));
        else if (!strcmp(id, "core.local.tuner.name")) augma_strlcpy(cs->tuner_name, v->text, sizeof(cs->tuner_name));
        else if (!strcmp(id, "core.local.tuner.device")) augma_strlcpy(cs->tuner_device, v->text, sizeof(cs->tuner_device));
        else if (!strcmp(id, "core.local.channel.type")) cs->channel_type = v->i;
        else if (!strcmp(id, "core.local.tuner.type")) cs->tuner_type = v->i;
        cs_update_endpoints(cs);
        if (cb) cb(ud, id, true, NULL, _("settings.endpoint.select_local1"));
        return;
    }
    if (strcmp(id, "core.tv.url") == 0 || strcmp(id, "core.tv.add") == 0) {
        bool add = strcmp(id, "core.tv.add") == 0;
        if ((strncmp(v->text, "http://", 7) != 0 && strncmp(v->text, "https://", 8) != 0) || (add && cs->n_endpoint_opts == AUGMA_MAX_ENDPOINTS)) {
            if (cb) cb(ud, id, false, NULL, _("settings.endpoint.select_local2"));
            return;
        }
        AugmaTvEndpoint items[AUGMA_MAX_ENDPOINTS];
        memcpy(items, cs->endpoints, sizeof(items));
        size_t n = cs->n_endpoint_opts;
        int idx = cs->endpoint_idx;
        if (add) {
            idx = (int)n++;
            memset(&items[idx], 0, sizeof(items[idx]));
            items[idx].decoded = true;
            items[idx].gr = items[idx].bs_cs = items[idx].bs4k = -1;
            for (int suffix = 1;; suffix++) {
                snprintf(items[idx].name, sizeof(items[idx].name), "server%d", suffix);
                bool exists = false;
                for (int i = 0; i < idx; i++) if (strcmp(items[i].name, items[idx].name) == 0) exists = true;
                if (!exists) break;
            }
        }
        augma_strlcpy(items[idx].url, v->text, sizeof(items[idx].url));
        bool ok = cs_commit_endpoints(cs, items, n, idx);
        if (cb) cb(ud, id, ok, NULL, ok ? _("settings.endpoint.select_local3") : _("settings.endpoint.delete_selected5"));
        return;
    }
    if (!strcmp(id, "core.tv.tuner") || !strcmp(id, "core.tv.stream") || !strcmp(id, "core.tv.gr") ||
        !strcmp(id, "core.tv.bscs") || !strcmp(id, "core.tv.bs4k")) {
        AugmaTvEndpoint items[AUGMA_MAX_ENDPOINTS];
        memcpy(items, cs->endpoints, sizeof(items));
        AugmaTvEndpoint *ep = &items[cs->endpoint_idx];
        if (!strcmp(id, "core.tv.tuner")) ep->tuner_enabled = v->i != 0;
        else if (!strcmp(id, "core.tv.stream")) ep->stream_tlv = v->i != 0;
        else if (!strcmp(id, "core.tv.gr")) ep->gr = v->i;
        else if (!strcmp(id, "core.tv.bscs")) ep->bs_cs = v->i;
        else ep->bs4k = v->i;
        bool ok = cs_commit_endpoints(cs, items, cs->n_endpoint_opts, cs->endpoint_idx);
        if (cb) cb(ud, id, ok, NULL, ok ? _("settings.endpoint.select_local4") : _("settings.endpoint.delete_selected5"));
        return;
    }
    if (strcmp(id, "core.startup_mode") == 0) {
        bool standby = v->i != 0;
        bool ok = cs->cbs.on_startup_mode_changed && cs->cbs.on_startup_mode_changed(cs->cbs.ud, standby);
        if (ok) cs->startup_standby = standby;
        if (cb) cb(ud, id, ok, NULL, ok ? _("settings.endpoint.select_local5") : _("settings.endpoint.select_local6"));
        return;
    }
    if (strcmp(id, "core.autoplay") == 0 || strcmp(id, "core.standby") == 0) {
        if (strcmp(id, "core.autoplay") == 0) cs->autoplay = v->i != 0;
        else cs->standby = v->i != 0;
        if (cs->cbs.on_startup_changed) cs->cbs.on_startup_changed(cs->cbs.ud, cs->autoplay, cs->standby);
        if (cb) cb(ud, id, true, NULL, _("settings.endpoint.select_local5"));
        return;
    }
    if (strcmp(id, "core.audio.volume") == 0) {
        int32_t vol = v->i;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        cs->audio_volume = vol;
        if (vol > 0) cs->audio_muted = false;
        if (cs->cbs.on_volume_changed) {
            cs->cbs.on_volume_changed(cs->cbs.ud, vol);
        }
        char msg[64];
        snprintf(msg, sizeof(msg), _("settings.endpoint.select_local7"), (int)vol);
        if (cb) cb(ud, id, true, NULL, msg);
        return;
    } else if (strcmp(id, "core.audio.mute") == 0) {
        cs->audio_muted = (v->i != 0);
        if (cs->cbs.on_mute_changed) {
            cs->cbs.on_mute_changed(cs->cbs.ud, cs->audio_muted);
        }
        if (cb) cb(ud, id, true, NULL,
                   cs->audio_muted ? _("settings.endpoint.select_local8")
                                   : _("settings.endpoint.select_local9"));
        return;
    } else if (strcmp(id, "core.theme") == 0) {
        if (v->i >= 0 && (size_t)v->i < cs->n_theme_opts) {
            cs->theme_idx = v->i;
            if (cs->cbs.on_theme_changed) {
                cs->cbs.on_theme_changed(cs->cbs.ud, cs->theme_opts[cs->theme_idx].id);
            }
            if (cb) cb(ud, id, true, NULL, _("settings.endpoint.enter_name_and_input0"));
            return;
        }
    } else if (strcmp(id, "core.color_scheme") == 0) {
        if (v->i == 0 || v->i == 1) {
            cs->scheme_idx = v->i;
            if (cs->cbs.on_color_scheme_changed) {
                cs->cbs.on_color_scheme_changed(cs->cbs.ud, (AugmaColorScheme)v->i);
            }
            if (cb) cb(ud, id, true, NULL,
                       v->i == 0 ? _("settings.endpoint.enter_name_and_input1")
                                 : _("settings.endpoint.enter_name_and_input2"));
            return;
        }
    } else if (strcmp(id, "core.banner_timeout") == 0) {
        if (v->i >= 0 && v->i < 4) {
            cs->timeout_idx = v->i;
            if (cs->cbs.on_banner_timeout_changed) {
                cs->cbs.on_banner_timeout_changed(cs->cbs.ud, cs->timeout_vals[cs->timeout_idx]);
            }
            if (cb) cb(ud, id, true, NULL, _("settings.endpoint.enter_name_and_input3"));
            return;
        }
    } else if (strcmp(id, "core.tv.adapter") == 0) {
        if (v->i >= 0 && (size_t)v->i < cs->n_adapter_opts) {
            cs->adapter_idx = v->i;
            const char *ep = (cs->n_endpoint_opts > 0 && cs->endpoint_idx >= 0 &&
                              (size_t)cs->endpoint_idx < cs->n_endpoint_opts)
                             ? cs->endpoint_opts[cs->endpoint_idx].id : "";
            if (cs->cbs.on_tv_changed) {
                cs->cbs.on_tv_changed(cs->cbs.ud, cs->adapter_opts[cs->adapter_idx].id, ep);
            }
            if (cb) cb(ud, id, true, NULL, _("settings.endpoint.enter_name_and_input4"));
            return;
        }
    } else if (strcmp(id, "core.tv.priority_mode") == 0) {
        if (v->i == 0 || v->i == 1) {
            cs->priority_idx = v->i;
            if (cs->cbs.on_tv_priority_mode_changed) {
                cs->cbs.on_tv_priority_mode_changed(cs->cbs.ud, cs->priority_opts[cs->priority_idx].id);
            }
            if (cb) cb(ud, id, true, NULL,
                       v->i == 0 ? _("settings.endpoint.enter_name_and_input5")
                                 : _("settings.endpoint.enter_name_and_input6"));
            return;
        }
    } else if (strcmp(id, "core.os_telemetry") == 0) {
        cs->os_telemetry = (v->i != 0);
        if (cs->cbs.on_os_telemetry_changed) {
            cs->cbs.on_os_telemetry_changed(cs->cbs.ud, cs->os_telemetry);
        }
        if (cb) cb(ud, id, true, NULL,
                   cs->os_telemetry ? _("settings.endpoint.enter_name_and_input7")
                                    : _("settings.endpoint.enter_name_and_input8"));
        return;
    } else if (strcmp(id, "core.tv.endpoint") == 0) {
        if (v->i >= 0 && (size_t)v->i < cs->n_endpoint_opts) {
            cs->endpoint_idx = v->i;
            cs_update_endpoints(cs);
            if (cs->cbs.on_tv_changed)
                cs->cbs.on_tv_changed(cs->cbs.ud, cs->adapter_opts[cs->adapter_idx].id,
                                      cs->endpoint_opts[cs->endpoint_idx].id);
            if (cb) cb(ud, id, true, NULL, _("settings.endpoint.enter_name_and_input9"));
            return;
        }
    }
    if (cb) cb(ud, id, false, NULL, _("settings.endpoint.save_local0"));
}

AugmaCoreSettings *augma_core_settings_new(const AugmaConfig *cfg,
                                           const AugmaCoreSettingsCallbacks *cbs) {
    AugmaCoreSettings *cs = calloc(1, sizeof(*cs));
    if (!cs) return NULL;
    if (cbs) cs->cbs = *cbs;
    cs->autoplay = cfg && cfg->autoplay;
    cs->startup_standby = cfg && cfg->startup_standby;
    cs->startup_opts[0] = (AugmaSettingOption){ "normal", NI_("settings.startup.normal") };
    cs->startup_opts[1] = (AugmaSettingOption){ "standby", NI_("settings.startup.standby") };
    cs->standby = cfg && strcmp(cfg->power_action, "none") != 0;
    cs->audio_volume = 100;
    cs->audio_muted = false;

    /* Themes */
    size_t nt = augma_theme_count();
    for (size_t i = 0; i < nt && i < 8; i++) {
        const AugmaThemeOps *ops = augma_theme_at(i);
        augma_strlcpy(cs->theme_opts[cs->n_theme_opts].id, ops->name, 32);
        augma_strlcpy(cs->theme_opts[cs->n_theme_opts].label, ops->display_name, 48);
        if (cfg && strcmp(cfg->theme, ops->name) == 0) cs->theme_idx = (int32_t)cs->n_theme_opts;
        cs->n_theme_opts++;
    }

    /* Color schemes */
    augma_strlcpy(cs->scheme_opts[0].id, "light", 32);
    augma_strlcpy(cs->scheme_opts[0].label, "Light (Augma Canonical)", 48);
    augma_strlcpy(cs->scheme_opts[1].id, "dark", 32);
    augma_strlcpy(cs->scheme_opts[1].label, "Dark (Cinema Night)", 48);
    cs->scheme_idx = (cfg && cfg->color_scheme == AUGMA_SCHEME_DARK) ? 1 : 0;

    /* Banner timeouts */
    const char *to_ids[4] = { "4000", "6000", "8000", "0" };
    const char *to_lbl[4] = { _("settings.timeout.4s"), _("settings.timeout.6s"), _("settings.timeout.8s"), _("settings.timeout.always") };
    int32_t to_val[4] = { 4000, 6000, 8000, 0 };
    for (int i = 0; i < 4; i++) {
        augma_strlcpy(cs->timeout_opts[i].id, to_ids[i], 32);
        augma_strlcpy(cs->timeout_opts[i].label, to_lbl[i], 48);
        cs->timeout_vals[i] = to_val[i];
        if (cfg && cfg->banner_timeout_ms == to_val[i]) cs->timeout_idx = i;
    }

    /* TV adapters */
    augma_strlcpy(cs->adapter_opts[0].id, "mirakurun", 32);
    augma_strlcpy(cs->adapter_opts[0].label, "Mirakurun / mirakc", sizeof(cs->adapter_opts[0].label));
    cs->n_adapter_opts = 1;
#ifdef AUGMA_HAVE_MOCK
    augma_strlcpy(cs->adapter_opts[1].id, "mock", 32);
    augma_strlcpy(cs->adapter_opts[1].label, "Mock (Demo)", sizeof(cs->adapter_opts[1].label));
    cs->n_adapter_opts = 2;
    cs->adapter_idx = (cfg && strcmp(cfg->tv_adapter, "mock") == 0) ? 1 : 0;
#endif

    /* Tuner priority mode (local=1 vs remote=0, both > EPG -1) */
    augma_strlcpy(cs->priority_opts[0].id, "local", 32);
    augma_strlcpy(cs->priority_opts[0].label, _("settings.priority.local"),
                  sizeof(cs->priority_opts[0].label));
    augma_strlcpy(cs->priority_opts[1].id, "remote", 32);
    augma_strlcpy(cs->priority_opts[1].label, _("settings.priority.remote"),
                  sizeof(cs->priority_opts[1].label));
    cs->priority_idx = (cfg && strcmp(cfg->tv_priority_mode, "remote") == 0) ? 1 : 0;

    cs->channel_types[0] = (AugmaSettingOption){ "GR", NI_("settings.broadcast.terrestrial") };
    cs->stream_opts[0] = (AugmaSettingOption){ "ts", "TS" };
    cs->stream_opts[1] = (AugmaSettingOption){ "tlv", "TLV" };
    cs->channel_types[1] = (AugmaSettingOption){ "BS", "BS" };
    cs->channel_types[2] = (AugmaSettingOption){ "CS", "CS" };
    cs->channel_types[3] = (AugmaSettingOption){ "BS4K", "BS4K" };
    cs->tuner_types[0] = (AugmaSettingOption){ "GR", NI_("settings.broadcast.terrestrial") };
    cs->tuner_types[1] = (AugmaSettingOption){ "BS,CS,BS4K", "BS / CS / BS4K" };
    cs->tuner_types[2] = (AugmaSettingOption){ "GR,BS,CS,BS4K", NI_("settings.broadcast.all") };

    /* Endpoints */
    if (cfg && cfg->n_endpoints > 0) {
        for (size_t i = 0; i < cfg->n_endpoints && i < AUGMA_MAX_ENDPOINTS; i++) {
            cs->endpoints[i] = cfg->endpoints[i];
            augma_strlcpy(cs->endpoint_opts[i].id, cfg->endpoints[i].name, 32);
            snprintf(cs->endpoint_opts[i].label, 48, "%.14s (%.29s)",
                     cfg->endpoints[i].name, cfg->endpoints[i].url);
            if (strcmp(cfg->tv_endpoint, cfg->endpoints[i].name) == 0) {
                cs->endpoint_idx = (int32_t)i;
            }
            cs->n_endpoint_opts++;
        }
        augma_strlcpy(cs->single_endpoint, cfg->endpoints[0].url, sizeof(cs->single_endpoint));
    } else {
        augma_strlcpy(cs->single_endpoint, "http://127.0.0.1:40772", sizeof(cs->single_endpoint));
    }

    struct utsname uts;
    if (uname(&uts) == 0) {
        snprintf(cs->profile_info, sizeof(cs->profile_info), "%s • %s",
                 cfg ? cfg->profile_display_name : "Augma", uts.release);
    } else {
        augma_strlcpy(cs->profile_info, cfg ? cfg->profile_display_name : "Augma",
                      sizeof(cs->profile_info));
    }
    augma_strlcpy(cs->renderer_info, "Wayland SHM ARGB8888 • 1920x1080", sizeof(cs->renderer_info));

    size_t idx = 0;
    /* VIDEO & AUDIO category items */
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.audio.volume",
        .label = NI_("settings.audio.volume"),
        .hint = NI_("settings.audio.volume_hint"),
        .category = AUGMA_CAT_DISPLAY,
        .type = AUGMA_SET_RANGE,
        .order = 110,
        .min = 0,
        .max = 100,
        .step = 5,
        .unit = "%",
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.audio.mute",
        .label = NI_("settings.audio.mute"),
        .hint = NI_("settings.audio.mute_hint"),
        .category = AUGMA_CAT_DISPLAY,
        .type = AUGMA_SET_TOGGLE,
        .order = 120,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.audio.cycle",
        .label = NI_("settings.audio.track"),
        .hint = NI_("settings.audio.track_hint"),
        .category = AUGMA_CAT_DISPLAY,
        .type = AUGMA_SET_ACTION,
        .order = 125,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.databroadcast.open",
        .label = NI_("settings.databroadcast.open"),
        .hint = NI_("settings.databroadcast.open_hint"),
        .category = AUGMA_CAT_PLUGIN,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_HIDDEN,
        .order = 30,
    };

    /* SOURCES category items (Mirakurun / mirakc endpoints & priority) */
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.tv.adapter",
        .label = NI_("settings.tv.backend"),
        .hint = NI_("settings.tv.backend_hint"),
        .category = AUGMA_CAT_SOURCES,
        .type = AUGMA_SET_ENUM,
        .order = -20,
        .options = cs->adapter_opts,
        .n_options = cs->n_adapter_opts,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.tv.priority_mode",
        .label = NI_("settings.tv.priority"),
        .hint = NI_("settings.tv.priority_hint"),
        .category = AUGMA_CAT_SOURCES,
        .type = AUGMA_SET_ENUM,
        .order = -15,
        .options = cs->priority_opts,
        .n_options = 2,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.tv.endpoint",
        .label = NI_("settings.tv.endpoint"),
        .hint = NI_("settings.tv.endpoint_hint"),
        .category = AUGMA_CAT_SOURCES,
        .type = AUGMA_SET_ENUM,
        .order = -10,
        .options = cs->endpoint_opts,
        .n_options = cs->n_endpoint_opts,
    };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.url", .label = NI_("settings.tv.url"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_TEXT, .order = -9 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.add", .label = NI_("settings.tv.add"), .hint = NI_("settings.tv.add_hint"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_TEXT, .order = -8 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.delete", .label = NI_("settings.tv.delete"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_ACTION, .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER, .order = -7 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.tuner", .label = NI_("settings.tv.remote_tuner"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_TOGGLE, .order = -6 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.stream", .label = NI_("settings.tv.bs4k_stream"), .hint = NI_("settings.tv.stream_hint"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_ENUM, .options = cs->stream_opts, .n_options = 2, .order = -6 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.gr", .label = NI_("settings.tv.gr_limit"), .hint = NI_("settings.tv.limit_hint"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_RANGE, .min = -1, .max = 32, .step = 1, .order = -5 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.bscs", .label = NI_("settings.tv.bscs_limit"), .hint = NI_("settings.tv.limit_hint"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_RANGE, .min = -1, .max = 32, .step = 1, .order = -4 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.bs4k", .label = NI_("settings.tv.bs4k_limit"), .hint = NI_("settings.tv.limit_hint"), .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_RANGE, .min = -1, .max = 32, .step = 1, .order = -3 };

    /* TUNER & CHANNELS overlay controls */
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.tv.sources", .label = "Mirakurun / mirakc", .hint = NI_("settings.endpoint.save_local1"), .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 40 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.channel.open", .label = NI_("settings.local_channel.save"), .hint = NI_("settings.local_channel.open_hint"), .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 110 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.tuner.open", .label = NI_("settings.local_tuner.save"), .hint = NI_("settings.local_tuner.open_hint"), .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 120 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.channel.type", .label = NI_("settings.local_channel.type"), .category = AUGMA_CAT_LOCAL_CHANNEL, .type = AUGMA_SET_ENUM, .order = 10, .options = cs->channel_types, .n_options = 4 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.channel.value", .label = NI_("settings.local_channel.value"), .hint = NI_("settings.local_channel.value_hint"), .category = AUGMA_CAT_LOCAL_CHANNEL, .type = AUGMA_SET_TEXT, .order = 20 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.channel.name", .label = NI_("settings.local_channel.name"), .category = AUGMA_CAT_LOCAL_CHANNEL, .type = AUGMA_SET_TEXT, .order = 30 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.channel.save", .label = NI_("settings.local_channel.save"), .category = AUGMA_CAT_LOCAL_CHANNEL, .type = AUGMA_SET_ACTION, .order = 40 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.tuner.name", .label = NI_("settings.local_tuner.name"), .category = AUGMA_CAT_LOCAL_TUNER, .type = AUGMA_SET_TEXT, .order = 10 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.tuner.device", .label = NI_("settings.local_tuner.device"), .hint = NI_("settings.local_tuner.device_hint"), .category = AUGMA_CAT_LOCAL_TUNER, .type = AUGMA_SET_TEXT, .order = 20 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.tuner.type", .label = NI_("settings.local_tuner.type"), .category = AUGMA_CAT_LOCAL_TUNER, .type = AUGMA_SET_ENUM, .order = 30, .options = cs->tuner_types, .n_options = 3 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.local.tuner.save", .label = NI_("settings.local_tuner.save"), .category = AUGMA_CAT_LOCAL_TUNER, .type = AUGMA_SET_ACTION, .order = 40 };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.channels.hidden",
        .label = NI_("settings.channels.hidden"),
        .hint = NI_("settings.channels.hidden_hint"),
        .category = AUGMA_CAT_TUNER,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_READONLY,
        .order = 45,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.channels.unhide_all",
        .label = NI_("settings.channels.unhide"),
        .hint = NI_("settings.channels.unhide_hint"),
        .category = AUGMA_CAT_TUNER,
        .type = AUGMA_SET_ACTION,
        .order = 46,
    };

    /* SYSTEM category items */
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.startup_mode", .label = NI_("settings.startup.mode"), .hint = NI_("settings.startup.mode_hint"), .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_ENUM, .order = 20, .options = cs->startup_opts, .n_options = 2 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.autoplay", .label = NI_("settings.startup.autoplay"), .hint = NI_("settings.startup.autoplay_hint"), .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_TOGGLE, .order = 21 };
    cs->descs[idx++] = (AugmaSettingDesc){ .id = "core.standby", .label = NI_("settings.startup.standby_toggle"), .hint = NI_("settings.startup.standby_hint"), .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_TOGGLE, .order = 22 };
    cs->descs[idx] = (AugmaSettingDesc){ .id = "core.factory_reset", .label = NI_("settings.factory_reset"), .category = AUGMA_CAT_ABOUT, .type = AUGMA_SET_ACTION, .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER | (cs->cbs.factory_reset_available ? 0 : AUGMA_SETTING_F_READONLY), .order = 80 };
    augma_strlcpy(cs->descs[idx].hint,
                  cs->cbs.factory_reset_available ? _("settings.factory_reset_hint") : _("settings.factory_reset_unavailable"),
                  sizeof(cs->descs[idx].hint));
    idx++;
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.theme",
        .label = NI_("settings.theme.hud"),
        .hint = NI_("settings.theme.hud_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_ENUM,
        .order = 10,
        .options = cs->theme_opts,
        .n_options = cs->n_theme_opts,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.color_scheme",
        .label = NI_("settings.theme.appearance"),
        .hint = NI_("settings.theme.appearance_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_ENUM,
        .order = 15,
        .options = cs->scheme_opts,
        .n_options = 2,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.banner_timeout",
        .label = NI_("settings.banner.timeout"),
        .hint = NI_("settings.banner.timeout_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_ENUM,
        .order = 20,
        .options = cs->timeout_opts,
        .n_options = 4,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.profile",
        .label = NI_("settings.system.profile"),
        .hint = NI_("settings.system.profile_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_HIDDEN,
        .order = 30,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.renderer",
        .label = NI_("settings.system.renderer"),
        .hint = NI_("settings.system.renderer_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_HIDDEN,
        .order = 40,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.os_telemetry",
        .label = NI_("settings.system.telemetry"),
        .hint = NI_("settings.system.telemetry_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_TOGGLE,
        .flags = AUGMA_SETTING_F_HIDDEN,
        .order = 85,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.remote",
        .label = NI_("settings.system.remote"),
        .hint = NI_("settings.system.remote_hint"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_READONLY,
        .order = 70,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.project_url",
        .label = NI_("settings.about.project_url"),
        .hint = NI_("settings.about.project_url_hint"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .order = 50,
    };
    cs->descs[idx++] = (AugmaSettingDesc){
        .id = "core.about",
        .label = NI_("settings.about.device"),
        .hint = NI_("settings.about.device_hint"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .order = 1,
    };
    cs->n_descs = idx;
    for (size_t i = 0; i < cs->n_descs; i++) {
        AugmaSettingDesc *d = &cs->descs[i];
        const char *label = _(d->label);
        const char *hint = d->hint[0] ? _(d->hint) : d->hint;
        if (label != d->label) augma_strlcpy(d->label, label, sizeof(d->label));
        if (hint != d->hint) augma_strlcpy(d->hint, hint, sizeof(d->hint));
    }
    AugmaSettingOption *localized_options[] = {
        &cs->startup_opts[0], &cs->startup_opts[1],
        &cs->channel_types[0], &cs->tuner_types[0], &cs->tuner_types[2],
    };
    for (size_t i = 0; i < sizeof(localized_options) / sizeof(localized_options[0]); i++) {
        AugmaSettingOption *option = localized_options[i];
        const char *label = _(option->label);
        if (label != option->label) augma_strlcpy(option->label, label, sizeof(option->label));
    }
    cs_update_endpoints(cs);
    if (cfg) {
        augma_core_settings_set_remote(cs, &cfg->remote, false);
    }

    cs->provider = (AugmaSettingsProvider){
        .name = "core",
        .self = cs,
        .count = cs_count,
        .describe = cs_describe,
        .get = cs_get,
        .set = cs_set,
        .invoke = cs_invoke,
    };
    return cs;
}

void augma_core_settings_free(AugmaCoreSettings *cs) {
    free(cs);
}

void augma_core_settings_set_renderer_info(AugmaCoreSettings *cs, const char *info) {
    if (cs && info) augma_strlcpy(cs->renderer_info, info, sizeof(cs->renderer_info));
}

void augma_core_settings_set_audio(AugmaCoreSettings *cs, int32_t volume, bool muted) {
    if (!cs) return;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    cs->audio_volume = volume;
    cs->audio_muted = muted;
}

void augma_core_settings_set_remote(AugmaCoreSettings *cs, const AugmaRemoteProfile *remote,
                                    bool databroadcast_supported) {
    if (!cs) return;
    if (remote) {
        augma_remote_format_summary(remote, cs->remote_info, sizeof(cs->remote_info));
    }
    for (size_t i = 0; i < cs->n_descs; i++) {
        if (strcmp(cs->descs[i].id, "core.audio.cycle") == 0 && remote) {
            if ((remote->caps & AUGMA_RCAP_AUDIO_TRACK) && remote->labels.audio_track[0]) {
                snprintf(cs->descs[i].hint, sizeof(cs->descs[i].hint),
                         _("settings.endpoint.save_local2"), remote->labels.audio_track);
            } else {
                augma_strlcpy(cs->descs[i].hint, _("settings.endpoint.save_local3"), sizeof(cs->descs[i].hint));
            }
        } else if (strcmp(cs->descs[i].id, "core.databroadcast.open") == 0) {
            if (databroadcast_supported) cs->descs[i].flags &= ~AUGMA_SETTING_F_HIDDEN;
            else cs->descs[i].flags |= AUGMA_SETTING_F_HIDDEN;
            if (remote) {
                if ((remote->caps & AUGMA_RCAP_DATA) && remote->labels.data[0]) {
                    snprintf(cs->descs[i].hint, sizeof(cs->descs[i].hint),
                             _("settings.endpoint.save_local4"), remote->labels.data);
                } else {
                    augma_strlcpy(cs->descs[i].hint, _("settings.endpoint.save_local5"), sizeof(cs->descs[i].hint));
                }
            }
        }
    }
}

const AugmaSettingsProvider *augma_core_settings_provider(AugmaCoreSettings *cs) {
    return cs ? &cs->provider : NULL;
}
