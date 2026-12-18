#include "core/i18n.h"
#include "backend/tv/tv.h"
#include "core/loop.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void augma_mock_build_data(int64_t anchor_ms,
                                  AugmaService *services, size_t max_services, size_t *out_n_services,
                                  AugmaProgram *programs, size_t max_programs, size_t *out_n_programs);

typedef struct {
    AugmaTvBackend base;
    AugmaHost *host;
    bool fail_unreachable;
    bool fail_tuner_busy;

    AugmaService services[48];
    size_t n_services;
    AugmaProgram programs[160];
    size_t n_programs;

    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[6];
    AugmaSettingOption band_opts[4];

    int32_t scan_band_idx;
    bool scan_refresh;
    bool scanning;
    int scan_progress;
    int scan_new_count;
    char scan_channel[16];
    char scan_status_text[128];
    AugmaBadgeStyle scan_status_style;
    bool scan_status_visible;
    int scan_timer_id;
} MockTv;

static const char *const SCAN_CH_SEQ[] = {
    "BS01_0", "BS03_0", "BS07_0", "BS09_0", "BS13_0", "BS15_0", "BS17_0", "BS23_0"
};

static size_t mock_set_count(void *self) {
    (void)self;
    return 6;
}

static const AugmaSettingDesc *mock_set_describe(void *self, size_t idx) {
    MockTv *m = self;
    if (idx >= 6) return NULL;
    return &m->descs[idx];
}

static bool mock_set_get(void *self, const char *id, AugmaSettingValue *out) {
    MockTv *m = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;

    if (strcmp(id, "tv.health") == 0) {
        snprintf(out->text, sizeof(out->text),
                 _("tv.mock.status.summary"), m->n_services);
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "tv.scan.band") == 0) {
        out->i = m->scan_band_idx;
        return true;
    }
    if (strcmp(id, "tv.scan.refresh") == 0) {
        out->i = m->scan_refresh ? 1 : 0;
        return true;
    }
    if (strcmp(id, "tv.scan.run") == 0) {
        if (m->scanning) {
            augma_strlcpy(out->text, _("tv.mock.scan.cancel"), sizeof(out->text));
            out->action_state = AUGMA_ACTION_PENDING;
            out->progress_pct = m->scan_progress;
            out->style = AUGMA_BADGE_WARN;
        } else {
            augma_strlcpy(out->text, _("tv.mock.scan.start"), sizeof(out->text));
            out->action_state = AUGMA_ACTION_IDLE;
            out->style = AUGMA_BADGE_ACCENT;
        }
        return true;
    }
    if (strcmp(id, "tv.reload") == 0) {
        augma_strlcpy(out->text, _("tv.mock.channels.reload"), sizeof(out->text));
        out->action_state = AUGMA_ACTION_IDLE;
        return true;
    }
    if (strcmp(id, "tv.restart") == 0) {
        augma_strlcpy(out->text, _("tv.mock.server.restart"), sizeof(out->text));
        out->action_state = AUGMA_ACTION_IDLE;
        return true;
    }
    return false;
}

static void mock_set_set(void *self, const char *id, const AugmaSettingValue *v,
                         AugmaSettingResultCb cb, void *ud) {
    MockTv *m = self;
    if (strcmp(id, "tv.scan.band") == 0 && v->i >= 0 && v->i < 4) {
        m->scan_band_idx = v->i;
        if (cb) cb(ud, id, true, NULL, _("tv.mock.scan.band_changed"));
        return;
    }
    if (strcmp(id, "tv.scan.refresh") == 0) {
        m->scan_refresh = (v->i != 0);
        if (cb) cb(ud, id, true, NULL, _("tv.mock.scan.refresh_changed"));
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("tv.mock.settings.change_failed"));
}

static void on_mock_scan_tick(void *ud) {
    MockTv *m = ud;
    if (!m->scanning) return;
    m->scan_progress += 13;
    size_t step = (size_t)(m->scan_progress / 13) % 8;
    augma_strlcpy(m->scan_channel, SCAN_CH_SEQ[step], sizeof(m->scan_channel));
    if (m->scan_progress >= 30 && m->scan_new_count < 3) m->scan_new_count++;
    if (m->scan_progress >= 100) {
        m->scanning = false;
        m->scan_progress = 100;
        if (m->scan_timer_id > 0 && m->host && m->host->loop) {
            augma_loop_cancel_timer(m->host->loop, m->scan_timer_id);
            m->scan_timer_id = 0;
        }
        snprintf(m->scan_status_text, sizeof(m->scan_status_text),
                 _("tv.mock.scan.complete"),
                 m->band_opts[m->scan_band_idx].id, m->scan_new_count);
        m->scan_status_style = AUGMA_BADGE_OK;
        m->scan_status_visible = true;
    } else {
        snprintf(m->scan_status_text, sizeof(m->scan_status_text),
                 "◈ SCANNING [%s]: Ch %s  (+%d new)",
                 m->band_opts[m->scan_band_idx].id, m->scan_channel, m->scan_new_count);
        m->scan_status_style = AUGMA_BADGE_ACCENT;
        m->scan_status_visible = true;
    }
    if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
}

static void mock_set_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    MockTv *m = self;
    if (strcmp(id, "tv.scan.run") == 0) {
        if (m->scanning) {
            m->scanning = false;
            if (m->scan_timer_id > 0 && m->host && m->host->loop) {
                augma_loop_cancel_timer(m->host->loop, m->scan_timer_id);
                m->scan_timer_id = 0;
            }
        augma_strlcpy(m->scan_status_text, _("tv.mock.scan.stopped"), sizeof(m->scan_status_text));
            m->scan_status_style = AUGMA_BADGE_NEUTRAL;
            m->scan_status_visible = true;
            if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
            if (cb) cb(ud, id, true, NULL, _("tv.mock.scan.stopped"));
        } else {
            m->scanning = true;
            m->scan_progress = 8;
            m->scan_new_count = 0;
            augma_strlcpy(m->scan_channel, SCAN_CH_SEQ[0], sizeof(m->scan_channel));
            snprintf(m->scan_status_text, sizeof(m->scan_status_text),
                     "◌ SCANNING [%s]: Ch %s  (+%d new)",
                     m->band_opts[m->scan_band_idx].id, m->scan_channel, m->scan_new_count);
            m->scan_status_style = AUGMA_BADGE_ACCENT;
            m->scan_status_visible = true;
            if (m->host && m->host->loop) {
                m->scan_timer_id = augma_loop_add_timer(m->host->loop, 1000, true, on_mock_scan_tick, m);
            }
            if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
            if (cb) cb(ud, id, true, NULL, _("tv.mock.scan.started"));
        }
        return;
    }
    if (strcmp(id, "tv.reload") == 0) {
        augma_mock_build_data(augma_wall_ms(), m->services, 48, &m->n_services,
                              m->programs, 160, &m->n_programs);
        if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_CHANNELS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, _("tv.mock.channels.epg_reloaded"));
        return;
    }
    if (strcmp(id, "tv.restart") == 0) {
        if (cb) cb(ud, id, true, NULL, _("tv.mock.server.restarted"));
        return;
    }
        if (cb) cb(ud, id, false, NULL, _("tv.mock.operation.unsupported"));
}

static bool mock_set_status(void *self, AugmaSettingCategory cat, AugmaSettingStatus *out) {
    MockTv *m = self;
    if (cat != AUGMA_CAT_TUNER || !m->scan_status_visible) return false;
    out->visible = true;
    augma_strlcpy(out->text, m->scan_status_text, sizeof(out->text));
    out->progress_pct = m->scanning ? m->scan_progress : -1;
    out->style = m->scan_status_style;
    out->code[0] = '\0';
    return true;
}

static AugmaTvBackend *mock_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)err;
    MockTv *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->base.ops = &augma_tv_mock;
    m->host = h;
    const char *fail = augma_json_get_str(cfg, "fail", "none");
    m->fail_unreachable = (fail && strcmp(fail, "unreachable") == 0);
    m->fail_tuner_busy = (fail && strcmp(fail, "tuner_busy") == 0);

    const char *bands[4] = { "GR", "BS", "CS", "BS4K" };
    for (int i = 0; i < 4; i++) {
        augma_strlcpy(m->band_opts[i].id, bands[i], 32);
        augma_strlcpy(m->band_opts[i].label, bands[i], 48);
    }

    m->descs[0] = (AugmaSettingDesc){
        .id = "tv.health", .label = NI_("tv.mock.health.label"),
        .hint = NI_("tv.mock.health.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_HIDDEN, .order = 10,
    };
    m->descs[1] = (AugmaSettingDesc){
        .id = "tv.scan.band", .label = NI_("tv.mock.scan.band.label"),
        .hint = NI_("tv.mock.scan.band.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ENUM, .order = 20,
        .options = m->band_opts, .n_options = 4,
    };
    m->descs[2] = (AugmaSettingDesc){
        .id = "tv.scan.refresh", .label = NI_("tv.mock.scan.refresh.label"),
        .hint = NI_("tv.mock.scan.refresh.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_TOGGLE, .order = 30,
    };
    m->descs[3] = (AugmaSettingDesc){
        .id = "tv.scan.run", .label = NI_("tv.mock.scan.label"),
        .hint = NI_("tv.mock.scan.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM, .order = 40,
    };
    m->descs[4] = (AugmaSettingDesc){
        .id = "tv.reload", .label = NI_("tv.mock.reload.label"),
        .hint = NI_("tv.mock.reload.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 50,
    };
    m->descs[5] = (AugmaSettingDesc){
        .id = "tv.restart", .label = NI_("tv.mock.restart.label"),
        .hint = NI_("tv.mock.restart.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM, .order = 60,
    };

    m->provider = (AugmaSettingsProvider){
        .name = "tv",
        .self = m,
        .count = mock_set_count,
        .describe = mock_set_describe,
        .get = mock_set_get,
        .set = mock_set_set,
        .invoke = mock_set_invoke,
        .status = mock_set_status,
    };

    augma_mock_build_data(augma_wall_ms(), m->services, 48, &m->n_services,
                          m->programs, 160, &m->n_programs);
    return &m->base;
}

static void mock_destroy(AugmaTvBackend *b) {
    MockTv *m = (MockTv *)b;
    if (!m) return;
    if (m->scan_timer_id > 0 && m->host && m->host->loop) {
        augma_loop_cancel_timer(m->host->loop, m->scan_timer_id);
    }
    free(m);
}

static uint32_t mock_caps(AugmaTvBackend *b) {
    (void)b;
    return AUGMA_TV_CAP_EPG | AUGMA_TV_CAP_FORMAT_SELECT |
           AUGMA_TV_CAP_SCAN | AUGMA_TV_CAP_RESTART | AUGMA_TV_CAP_TUNERS;
}

static void mock_refresh(AugmaTvBackend *b, AugmaTvDoneCb cb, void *ud) {
    MockTv *m = (MockTv *)b;
    if (m->fail_unreachable) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_TUNER_UNREACHABLE, "http://192.0.2.1:40772");
        if (cb) cb(ud, false, &err);
        return;
    }
    augma_mock_build_data(augma_wall_ms(), m->services, 48, &m->n_services,
                          m->programs, 160, &m->n_programs);
    if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_CHANNELS_CHANGED, NULL);
    if (cb) cb(ud, true, NULL);
}

static size_t mock_service_count(AugmaTvBackend *b) {
    MockTv *m = (MockTv *)b;
    return m ? m->n_services : 0;
}

static const AugmaService *mock_service_at(AugmaTvBackend *b, size_t i) {
    MockTv *m = (MockTv *)b;
    if (!m || i >= m->n_services) return NULL;
    return &m->services[i];
}

static void mock_fetch_programs(AugmaTvBackend *b, uint64_t service, AugmaTvDoneCb cb, void *ud) {
    (void)b;
    (void)service;
    if (cb) cb(ud, true, NULL);
}

static size_t mock_programs(AugmaTvBackend *b, uint64_t service, int64_t from_ms,
                            const AugmaProgram **out, size_t max) {
    MockTv *m = (MockTv *)b;
    if (!m || !out || max == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < m->n_programs && n < max; i++) {
        const AugmaProgram *p = &m->programs[i];
        if (p->service != service) continue;
        int64_t end = p->start_ms + (int64_t)p->duration_ms;
        if (end > from_ms) {
            out[n++] = p;
        }
    }
    return n;
}

static bool mock_stream_request(AugmaTvBackend *b, const AugmaService *s, uint32_t accepted_formats,
                                const AugmaTuneOptions *opt, AugmaStreamRequest *out, AugmaError *err) {
    (void)b;
    if (!s) return false;
    AugmaStreamFormat fmt = s->native_format;
    if (!(accepted_formats & fmt)) {
        if (fmt == AUGMA_FMT_TLV && (accepted_formats & AUGMA_FMT_TS)) {
            fmt = AUGMA_FMT_TS;
        } else {
            if (err) {
                augma_error_set(err, AUGMA_ERR_STREAM_FORMAT, "%s %s",
                                s->type, fmt == AUGMA_FMT_TLV ? "TLV" : "TS");
            }
            return false;
        }
    }
    if (out) {
        memset(out, 0, sizeof(*out));
        snprintf(out->url, sizeof(out->url), "http://127.0.0.1:40772/api/services/%llu/stream?format=%s",
                 (unsigned long long)s->id, fmt == AUGMA_FMT_TLV ? "tlv" : "ts");
        if (opt && opt->has_priority) {
            snprintf(out->headers[0], sizeof(out->headers[0]), "X-Mirakurun-Priority: %d", opt->priority);
            out->n_headers = 1;
        }
        out->format = fmt;
        augma_strlcpy(out->expect_content_type,
                      fmt == AUGMA_FMT_TLV ? "application/octet-stream" : "video/MP2T",
                      sizeof(out->expect_content_type));
        snprintf(out->channel_spec, sizeof(out->channel_spec), "%s/%s/%u",
                 s->type, s->channel, (unsigned)s->service_id);
    }
    return true;
}

static void mock_preflight(AugmaTvBackend *b, const AugmaService *s, AugmaTvPreflightCb cb, void *ud) {
    MockTv *m = (MockTv *)b;
    AugmaTunePreflight pf;
    memset(&pf, 0, sizeof(pf));
    if (m && m->fail_tuner_busy && s) {
        const AugmaService *holder = NULL;
        for (size_t i = 0; i < m->n_services; i++) {
            if (strcmp(m->services[i].type, "BS4K") == 0 && m->services[i].number == 101) {
                holder = &m->services[i];
                break;
            }
        }
        if (!holder && m->n_services > 0) holder = &m->services[0];
        if (holder && holder->id != s->id) {
            pf.conflict = true;
            pf.n_holders = 1;
            augma_strlcpy(pf.holders[0].tuner_name, "XCode6-ISDB-S3-0", sizeof(pf.holders[0].tuner_name));
            augma_strlcpy(pf.holders[0].channel_type, holder->type, sizeof(pf.holders[0].channel_type));
            augma_strlcpy(pf.holders[0].channel, holder->channel, sizeof(pf.holders[0].channel));
            pf.holders[0].service = holder->id;
            snprintf(pf.holders[0].service_text, sizeof(pf.holders[0].service_text),
                     "%.7s %03u %.44s", holder->type, (unsigned)holder->number, holder->name);
            augma_strlcpy(pf.holders[0].agents, "KonomiTV/0.15.0-dev (192.0.2.20)",
                          sizeof(pf.holders[0].agents));
            pf.holders[0].max_priority = 0;
            pf.force_priority = 1;
            pf.force_allowed = true;
        }
    }
    if (cb) cb(ud, &pf, NULL);
}

static const AugmaSettingsProvider *mock_settings(AugmaTvBackend *b) {
    MockTv *m = (MockTv *)b;
    return m ? &m->provider : NULL;
}

static size_t mock_badges(AugmaTvBackend *b, const AugmaService *s, AugmaBadge *out, size_t max) {
    (void)b;
    if (!s || !out || max == 0) return 0;
    size_t n = 0;
    if (n < max) {
        augma_strlcpy(out[n].label, s->native_format == AUGMA_FMT_TLV ? "TLV/HEVC" : "TS/MPEG2", 24);
        out[n].style = AUGMA_BADGE_NEUTRAL;
        n++;
    }
    return n;
}

static size_t mock_summary(AugmaTvBackend *b, char out[][64], size_t max) {
    (void)b;
    if (!out || max == 0) return 0;
    augma_strlcpy(out[0], _("tv.mock.tuner.usage"), 64);
    return 1;
}

void augma_tv_mock_freeze_scan(AugmaTvBackend *b, const char *band,
                               const char *current_ch, int progress_pct, int new_count) {
    if (!b || b->ops != &augma_tv_mock) return;
    MockTv *m = (MockTv *)b;
    m->scanning = true;
    m->scan_progress = progress_pct;
    m->scan_new_count = new_count;
    for (int i = 0; i < 4; i++) {
        if (band && strcmp(m->band_opts[i].id, band) == 0) {
            m->scan_band_idx = i;
            break;
        }
    }
    augma_strlcpy(m->scan_channel, current_ch ? current_ch : "BS15_0", sizeof(m->scan_channel));
    snprintf(m->scan_status_text, sizeof(m->scan_status_text),
             "◈ SCANNING [%s]: Ch %s  (+%d new)",
             band ? band : "BS4K", m->scan_channel, new_count);
    m->scan_status_style = AUGMA_BADGE_ACCENT;
    m->scan_status_visible = true;
}

void augma_tv_mock_set_tuner_busy(AugmaTvBackend *b, bool busy) {
    if (!b || b->ops != &augma_tv_mock) return;
    ((MockTv *)b)->fail_tuner_busy = busy;
}

const AugmaTvBackendOps augma_tv_mock = {
    .name = "mock",
    .create = mock_create,
    .destroy = mock_destroy,
    .caps = mock_caps,
    .refresh = mock_refresh,
    .service_count = mock_service_count,
    .service_at = mock_service_at,
    .fetch_programs = mock_fetch_programs,
    .programs = mock_programs,
    .stream_request = mock_stream_request,
    .preflight = mock_preflight,
    .settings = mock_settings,
    .badges = mock_badges,
    .summary = mock_summary,
};
