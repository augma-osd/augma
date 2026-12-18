#include "core/i18n.h"
#include "backend/tv/tv.h"
#include "core/tuner_hotplug.h"
#include "core/log.h"
#include "core/loop.h"
#include "util/http.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

typedef struct {
    uint16_t network_id;
    AugmaStreamFormat fmt;
} StreamIdEntry;

extern size_t augma_mirakurun_parse_streamids(struct json_object *arr, StreamIdEntry *out, size_t max);
extern size_t augma_mirakurun_parse_services(struct json_object *arr,
                                             char allowed_types[][8], size_t n_types,
                                             const int *allowed_stypes, size_t n_stypes,
                                             const StreamIdEntry *sids, size_t n_sids,
                                             AugmaService *out, size_t max);
extern size_t augma_mirakurun_parse_programs(struct json_object *arr, uint64_t svc_id, int64_t now_ms,
                                             AugmaProgram *out, size_t max);

#define MAX_SERVICES 256
#define MAX_PROG_SLOTS 32
#define MAX_PROG_PER_SVC 24

typedef struct {
    uint64_t service_id;
    AugmaProgram items[MAX_PROG_PER_SVC];
    size_t count;
    int64_t fetched_ms;
} ProgramCacheSlot;

typedef struct {
    AugmaTvBackend base;
    AugmaHost *host;
    bool destroyed;
    size_t pending_jobs;
    bool remote_direct, remote_bs4k_tlv;

    char base_url[256];
    int32_t priority;
    int32_t max_force_priority;
    bool decode;
    int32_t timeout_ms;
    char allowed_types[12][8];
    size_t n_allowed_types;
    int allowed_stypes[8];
    size_t n_allowed_stypes;

    /* Probed capabilities & state */
    uint32_t caps;
    char server_version[64];
    int tuners_total;
    int tuners_using;
    char tuner_types[12][8];
    size_t n_tuner_types;

    AugmaService services[MAX_SERVICES];
    size_t n_services;
    bool programs_inflight[MAX_SERVICES];
    ProgramCacheSlot prog_cache[MAX_PROG_SLOTS];
    size_t next_cache_slot;
    struct {
        uint64_t service_id;
        AugmaProgram items[3];
        size_t count;
    } window_cache[MAX_SERVICES];
    size_t n_window_cache;
    uint64_t window_pending[6];
    size_t window_pending_count;
    bool window_inflight;
    atomic_uint window_generation;

    /* Per-service "currently airing" EPG cache for all services (multi-service skip) */
    AugmaProgram now_cache[MAX_SERVICES];
    size_t n_now_cache;
    bool now_fetch_inflight;
    int64_t now_fetch_mono_ms;

    /* Scan state */
    bool is_scanning;
    char scan_status[24];
    char scan_type[16];
    char scan_current_ch[64];
    int scan_progress;
    int scan_eta_s;
    int scan_new_count;
    char scan_last_err[128];
    char scan_strip_text[128];
    AugmaBadgeStyle scan_strip_style;
    bool scan_strip_visible;
    int scan_poll_timer;
    bool scan_poll_inflight;
    int scan_poll_div;

    /* Restart polling */
    int restart_timer;
    int restart_ticks;

    /* Settings provider */
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[6];
    AugmaSettingOption band_opts[8];
    size_t n_band_opts;
    int32_t scan_band_idx;
    bool scan_refresh;
} MiraTv;

static void mira_job_free(MiraTv *m, void *job) {
    free(job);
    m->pending_jobs--;
    if (m->destroyed && !m->pending_jobs) free(m);
}

static void update_setting_flags(MiraTv *m) {
    bool has_scan = (m->caps & AUGMA_TV_CAP_SCAN) != 0;
    bool has_restart = (m->caps & AUGMA_TV_CAP_RESTART) != 0;

    m->n_band_opts = 0;
    for (size_t i = 0; i < m->n_allowed_types && m->n_band_opts < 8; i++) {
        bool ok = (m->n_tuner_types == 0);
        for (size_t t = 0; t < m->n_tuner_types; t++) {
            if (strcmp(m->tuner_types[t], m->allowed_types[i]) == 0) { ok = true; break; }
        }
        if (ok) {
            augma_strlcpy(m->band_opts[m->n_band_opts].id, m->allowed_types[i], 32);
            augma_strlcpy(m->band_opts[m->n_band_opts].label, m->allowed_types[i], 48);
            m->n_band_opts++;
        }
    }
    if (m->n_band_opts == 0) {
        augma_strlcpy(m->band_opts[0].id, "BS4K", 32);
        augma_strlcpy(m->band_opts[0].label, "BS4K", 48);
        m->n_band_opts = 1;
    }
    if (m->scan_band_idx >= (int32_t)m->n_band_opts) m->scan_band_idx = 0;
    m->descs[1].options = m->band_opts;
    m->descs[1].n_options = m->n_band_opts;

    m->descs[1].flags |= AUGMA_SETTING_F_HIDDEN;
    m->descs[2].flags |= AUGMA_SETTING_F_HIDDEN;
    if (has_scan || (m->caps & AUGMA_TV_CAP_TUNERS))
        m->descs[3].flags &= ~AUGMA_SETTING_F_HIDDEN;
    else
        m->descs[3].flags |= AUGMA_SETTING_F_HIDDEN;
    if (has_restart) m->descs[5].flags &= ~AUGMA_SETTING_F_HIDDEN;
    else m->descs[5].flags |= AUGMA_SETTING_F_HIDDEN;
}

static void start_scan_poller(MiraTv *m);
static void stop_scan_poller(MiraTv *m);
static void mira_refresh(AugmaTvBackend *b, AugmaTvDoneCb cb, void *ud);

/* --- Refresh job --- */
typedef struct {
    MiraTv *m;
    AugmaTvDoneCb cb;
    void *ud;

    bool ok;
    bool from_scan_poll;
    AugmaError err;
    uint32_t caps;
    char version[64];
    int tuners_total;
    int tuners_using;
    char tuner_types[12][8];
    size_t n_tuner_types;
    AugmaService services[MAX_SERVICES];
    size_t n_services;
    bool scan_active;
    char scan_type[16];
    char scan_ch[64];
    int scan_progress;
    int scan_eta_s;
    int scan_new;
} RefreshJob;

static void refresh_run(void *arg) {
    RefreshJob *j = arg;
    MiraTv *m = j->m;
    char url[384];
    long status = 0;
    int curl_rc = 0;
    char eb[128] = {0};

    /* 1. Probe GET /api/status first (fast offline on Mirakurun; /api/version runs `npm view`!) */
    bool server_alive = false;
    snprintf(url, sizeof(url), "%s/api/status", m->base_url);
    struct json_object *stj = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, eb, sizeof(eb));
    if (stj) {
        if (status == 200) {
            server_alive = true;
            const char *v = augma_json_get_str(stj, "version", NULL);
            if (v && v[0]) augma_strlcpy(j->version, v, sizeof(j->version));
        }
        json_object_put(stj);
    }

    /* Fall back to GET /api/version only when /api/status didn't report a version (e.g. mirakc) */
    if (!j->version[0]) {
        long vstatus = 0;
        snprintf(url, sizeof(url), "%s/api/version", m->base_url);
        struct json_object *ver = augma_http_get_json(url, m->timeout_ms, &vstatus, &curl_rc, eb, sizeof(eb));
        if (ver) {
            if (vstatus == 200) {
                server_alive = true;
                augma_strlcpy(j->version, augma_json_get_str(ver, "current", "unknown"), sizeof(j->version));
            }
            json_object_put(ver);
        } else if (!server_alive) {
            j->ok = false;
            if (vstatus >= 400) augma_error_set(&j->err, AUGMA_ERR_TUNER_HTTP, "%s (HTTP %ld)", m->base_url, vstatus);
            else augma_error_set(&j->err, AUGMA_ERR_TUNER_UNREACHABLE, "%s", m->base_url);
            return;
        }
    }
    if (!j->version[0]) augma_strlcpy(j->version, "unknown", sizeof(j->version));

    j->caps = AUGMA_TV_CAP_EPG;

    /* 2. GET /api/config/channels/scan (Mirakurun vs mirakc probe) */
    snprintf(url, sizeof(url), "%s/api/config/channels/scan", m->base_url);
    struct json_object *scan = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, NULL, 0);
    if (scan && status == 200) {
        j->caps |= AUGMA_TV_CAP_SCAN | AUGMA_TV_CAP_RESTART;
        j->scan_active = augma_json_get_bool(scan, "isScanning", false);
        augma_strlcpy(j->scan_type, augma_json_get_str(scan, "type", ""), sizeof(j->scan_type));
        augma_strlcpy(j->scan_ch, augma_json_get_str(scan, "currentChannel", ""), sizeof(j->scan_ch));
        j->scan_progress = augma_json_get_int(scan, "progress", 0);
        j->scan_new = augma_json_get_int(scan, "newCount", 0);
    }
    if (scan) json_object_put(scan);

    /* 3. GET /api/streamids (Mirakurun 4K fork probe) */
    StreamIdEntry sids[256];
    size_t n_sids = 0;
    snprintf(url, sizeof(url), "%s/api/streamids", m->base_url);
    struct json_object *sarr = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, NULL, 0);
    if (sarr && status == 200 && json_object_is_type(sarr, json_type_array)) {
        j->caps |= AUGMA_TV_CAP_FORMAT_SELECT;
        n_sids = augma_mirakurun_parse_streamids(sarr, sids, 256);
    }
    if (sarr) json_object_put(sarr);

    /* 4. GET /api/tuners */
    snprintf(url, sizeof(url), "%s/api/tuners", m->base_url);
    struct json_object *tuners = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, NULL, 0);
    if (tuners && status == 200 && json_object_is_type(tuners, json_type_array)) {
        j->caps |= AUGMA_TV_CAP_TUNERS;
        size_t nt = json_object_array_length(tuners);
        for (size_t i = 0; i < nt; i++) {
            struct json_object *to = json_object_array_get_idx(tuners, i);
            if (!augma_json_get_bool(to, "isAvailable", true)) continue;
            j->tuners_total++;
            if (augma_json_get_bool(to, "isUsing", false)) {
                j->tuners_using++;
                if (!j->scan_active) {
                    struct json_object *users = augma_json_get_arr(to, "users");
                    bool is_scan_user = false;
                    if (users) {
                        size_t nu = json_object_array_length(users);
                        for (size_t ui = 0; ui < nu; ui++) {
                            const char *uid = augma_json_get_str(json_object_array_get_idx(users, ui), "id", NULL);
                            if (uid && strstr(uid, "scan-services")) { is_scan_user = true; break; }
                        }
                    }
                    const char *cmd = augma_json_get_str(to, "command", NULL);
                    if (is_scan_user && cmd && cmd[0]) {
                        j->scan_active = true;
                        /* Extract last two tokens: "<type> <channel>" */
                        const char *last_sp = strrchr(cmd, ' ');
                        if (last_sp && last_sp > cmd) {
                            augma_strlcpy(j->scan_ch, last_sp + 1, sizeof(j->scan_ch));
                            const char *p = last_sp - 1;
                            while (p > cmd && *p != ' ') p--;
                            if (*p == ' ') p++;
                            size_t tlen = (size_t)(last_sp - p);
                            if (tlen >= sizeof(j->scan_type)) tlen = sizeof(j->scan_type) - 1;
                            memcpy(j->scan_type, p, tlen);
                            j->scan_type[tlen] = '\0';
                        } else {
                            augma_strlcpy(j->scan_ch, cmd, sizeof(j->scan_ch));
                        }
                    }
                }
            }
            struct json_object *types = augma_json_get_arr(to, "types");
            if (types) {
                size_t k = json_object_array_length(types);
                for (size_t ti = 0; ti < k; ti++) {
                    struct json_object *tv = json_object_array_get_idx(types, ti);
                    const char *ts = tv ? json_object_get_string(tv) : NULL;
                    if (!ts || !ts[0]) continue;
                    bool seen = false;
                    for (size_t u = 0; u < j->n_tuner_types; u++) {
                        if (strcmp(j->tuner_types[u], ts) == 0) { seen = true; break; }
                    }
                    if (!seen && j->n_tuner_types < 12) {
                        augma_strlcpy(j->tuner_types[j->n_tuner_types++], ts, 8);
                    }
                }
            }
        }
    }
    if (tuners) json_object_put(tuners);

    /* 4b. If mirakc scan-services is active, estimate progress & ETA from /api/channels */
    if (j->scan_active && j->scan_progress == 0 && j->scan_ch[0]) {
        snprintf(url, sizeof(url), "%s/api/channels", m->base_url);
        struct json_object *chs = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, NULL, 0);
        if (chs && status == 200 && json_object_is_type(chs, json_type_array)) {
            size_t nc = json_object_array_length(chs);
            for (size_t ci = 0; ci < nc; ci++) {
                struct json_object *co = json_object_array_get_idx(chs, ci);
                const char *ch_id = augma_json_get_str(co, "channel", NULL);
                const char *ch_type = augma_json_get_str(co, "type", NULL);
                const char *ch_name = augma_json_get_str(co, "name", NULL);
                if (ch_id && strcmp(ch_id, j->scan_ch) == 0 &&
                    (!j->scan_type[0] || !ch_type || strcmp(ch_type, j->scan_type) == 0)) {
                    size_t done = ci + 1;
                    j->scan_progress = nc > 0 ? (int)((done * 100) / nc) : 0;
                    j->scan_eta_s = (int)((nc - done) * 8);
                    if (ch_name && ch_name[0]) {
                        char disp[64];
                        snprintf(disp, sizeof(disp), "%s (%s)", j->scan_ch, ch_name);
                        augma_strlcpy(j->scan_ch, disp, sizeof(j->scan_ch));
                    }
                    break;
                }
            }
        }
        if (chs) json_object_put(chs);
    }

    /* 5. GET /api/services */
    snprintf(url, sizeof(url), "%s/api/services", m->base_url);
    struct json_object *svcs = augma_http_get_json(url, m->timeout_ms, &status, &curl_rc, eb, sizeof(eb));
    if (!svcs) {
        j->ok = false;
        augma_error_set(&j->err, AUGMA_ERR_TUNER_HTTP, "/api/services: %s", eb);
        return;
    }
    j->n_services = augma_mirakurun_parse_services(
        svcs, m->allowed_types, m->n_allowed_types,
        m->allowed_stypes, m->n_allowed_stypes,
        sids, n_sids, j->services, MAX_SERVICES);
    if (m->remote_direct) {
        for (size_t i = 0; i < j->n_services; i++) {
            if (!strcmp(j->services[i].type, "BS4K"))
                j->services[i].native_format = m->remote_bs4k_tlv ? AUGMA_FMT_TLV : AUGMA_FMT_TS;
        }
    }
    json_object_put(svcs);
    j->ok = true;
}

static void refresh_done(void *arg) {
    RefreshJob *j = arg;
    MiraTv *m = j->m;
    if (j->from_scan_poll) m->scan_poll_inflight = false;
    if (!m->destroyed && j->ok) {
        bool was_scanning = m->is_scanning;
        m->caps = j->caps;
        augma_strlcpy(m->server_version, j->version, sizeof(m->server_version));
        m->tuners_total = j->tuners_total;
        m->tuners_using = j->tuners_using;
        m->n_tuner_types = j->n_tuner_types;
        memcpy(m->tuner_types, j->tuner_types, sizeof(m->tuner_types));
        m->n_services = j->n_services;
        memcpy(m->services, j->services, j->n_services * sizeof(AugmaService));
        update_setting_flags(m);

        if (j->scan_active) {
            m->is_scanning = true;
            m->scan_progress = j->scan_progress;
            m->scan_eta_s = j->scan_eta_s;
            m->scan_new_count = j->scan_new;
            augma_strlcpy(m->scan_type, j->scan_type, sizeof(m->scan_type));
            augma_strlcpy(m->scan_current_ch, j->scan_ch, sizeof(m->scan_current_ch));
            if (j->caps & AUGMA_TV_CAP_SCAN) {
                snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                         "◈ SCANNING [%s]: Ch %s  (+%d new)",
                         m->scan_type, m->scan_current_ch, m->scan_new_count);
            } else {
                snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                         _("tv.scan.syncing"),
                         m->scan_type[0] ? m->scan_type : "mirakc",
                         m->scan_current_ch[0] ? m->scan_current_ch : _("tv.scan.fetching"),
                         m->n_services);
            }
            m->scan_strip_style = AUGMA_BADGE_ACCENT;
            m->scan_strip_visible = true;
            start_scan_poller(m);
        } else {
            m->is_scanning = false;
            m->scan_eta_s = 0;
            if (!(j->caps & AUGMA_TV_CAP_SCAN)) {
                stop_scan_poller(m);
                if (was_scanning) {
                    snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                             _("tv.scan.sync_complete"), m->n_services);
                    m->scan_strip_style = AUGMA_BADGE_OK;
                    m->scan_strip_visible = true;
                }
            }
        }
        if (m->host && m->host->emit) {
            m->host->emit(m->host, AUGMA_EV_CHANNELS_CHANGED, NULL);
            m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
            m->host->emit(m->host, AUGMA_EV_STATUS_CHANGED, NULL);
        }
    }
    if (!m->destroyed && j->cb) j->cb(j->ud, j->ok, j->ok ? NULL : &j->err);
    mira_job_free(m, j);
}

static void mira_refresh(AugmaTvBackend *b, AugmaTvDoneCb cb, void *ud) {
    MiraTv *m = (MiraTv *)b;
    RefreshJob *j = calloc(1, sizeof(*j));
    if (!j) return;
    j->m = m;
    j->cb = cb;
    j->ud = ud;
    m->pending_jobs++;
    augma_worker_submit(m->host->worker, refresh_run, refresh_done, j);
}

/* --- Programs job --- */
typedef struct {
    MiraTv *m;
    uint64_t svc_id;
    uint16_t nid;
    uint16_t sid;
    bool use_query;
    int64_t now_ms;
    AugmaTvDoneCb cb;
    void *ud;

    bool ok;
    AugmaProgram items[MAX_PROG_PER_SVC];
    size_t count;
} ProgJob;

static void prog_run(void *arg) {
    ProgJob *j = arg;
    char url[384];
    if (j->use_query) {
        snprintf(url, sizeof(url), "%s/api/programs?networkId=%u&serviceId=%u",
                 j->m->base_url, (unsigned)j->nid, (unsigned)j->sid);
    } else {
        snprintf(url, sizeof(url), "%s/api/services/%llu/programs",
                 j->m->base_url, (unsigned long long)j->svc_id);
    }
    struct json_object *arr = augma_http_get_json(url, j->m->timeout_ms, NULL, NULL, NULL, 0);
    if (arr) {
        j->count = augma_mirakurun_parse_programs(arr, j->svc_id, j->now_ms, j->items, MAX_PROG_PER_SVC);
        json_object_put(arr);
        j->ok = true;
    }
}

static void prog_done(void *arg) {
    ProgJob *j = arg;
    MiraTv *m = j->m;
    for (size_t i = 0; i < m->n_services; i++) {
        if (m->services[i].id == j->svc_id) { m->programs_inflight[i] = false; break; }
    }
    if (!m->destroyed && j->ok) {
        ProgramCacheSlot *slot = NULL;
        for (size_t i = 0; i < MAX_PROG_SLOTS; i++) {
            if (m->prog_cache[i].service_id == j->svc_id) {
                slot = &m->prog_cache[i];
                break;
            }
        }
        if (!slot) {
            slot = &m->prog_cache[m->next_cache_slot++ % MAX_PROG_SLOTS];
        }
        slot->service_id = j->svc_id;
        slot->count = j->count;
        slot->fetched_ms = (int64_t)augma_monotonic_ms();
        memcpy(slot->items, j->items, j->count * sizeof(AugmaProgram));

        int64_t wall_now = augma_wall_ms();
        for (size_t k = 0; k < j->count; k++) {
            const AugmaProgram *p = &j->items[k];
            int64_t end = p->start_ms + (p->duration_ms > 1 ? p->duration_ms : 3600000);
            if (p->start_ms <= wall_now && end > wall_now) {
                bool updated = false;
                for (size_t c = 0; c < m->n_now_cache; c++) {
                    if (m->now_cache[c].service == j->svc_id) {
                        m->now_cache[c] = *p;
                        updated = true;
                        break;
                    }
                }
                if (!updated && m->n_now_cache < MAX_SERVICES) {
                    m->now_cache[m->n_now_cache++] = *p;
                }
                break;
            }
        }
        if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_PROGRAMS_CHANGED, NULL);
    }
    if (!m->destroyed && j->cb) j->cb(j->ud, j->ok, NULL);
    mira_job_free(m, j);
}

static void mira_fetch_programs(AugmaTvBackend *b, uint64_t service, AugmaTvDoneCb cb, void *ud) {
    MiraTv *m = (MiraTv *)b;
    const AugmaService *s = NULL;
    size_t service_index = 0;
    for (size_t i = 0; i < m->n_services; i++) {
        if (m->services[i].id == service) { s = &m->services[i]; service_index = i; break; }
    }
    if (!s) {
        if (cb) cb(ud, false, NULL);
        return;
    }
    for (size_t i = 0; i < MAX_PROG_SLOTS; i++) {
        if (m->prog_cache[i].service_id == service &&
            (int64_t)augma_monotonic_ms() - m->prog_cache[i].fetched_ms < 60000) {
            if (cb) cb(ud, true, NULL);
            return;
        }
    }
    if (m->programs_inflight[service_index]) return;
    ProgJob *j = calloc(1, sizeof(*j));
    if (!j) return;
    j->m = m;
    j->svc_id = s->id;
    j->nid = s->network_id;
    j->sid = s->service_id;
    j->use_query = m->remote_direct || (m->caps & AUGMA_TV_CAP_SCAN) != 0;
    j->now_ms = augma_wall_ms();
    j->cb = cb;
    j->ud = ud;
    m->programs_inflight[service_index] = true;
    m->pending_jobs++;
    augma_worker_submit(m->host->worker, prog_run, prog_done, j);
}

typedef struct {
    MiraTv *m;
    unsigned generation;
    uint64_t services[6];
    size_t count;
    struct {
        uint64_t service;
        AugmaProgram items[3];
        size_t count;
    } rows[6];
    size_t n_rows;
} WindowJob;

static void window_run(void *arg) {
    WindowJob *j = arg;
    if (j->m->remote_direct) {
        for (size_t i = 0; i < j->count; i++) {
            if (atomic_load(&j->m->window_generation) != j->generation) break;
            uint64_t id = j->services[i];
            char url[384];
            snprintf(url, sizeof(url), "%s/api/programs?networkId=%u&serviceId=%u",
                     j->m->base_url, (unsigned)(id / 100000), (unsigned)(id % 100000));
            struct json_object *programs = augma_http_get_json(url, j->m->timeout_ms, NULL, NULL, NULL, 0);
            if (programs) {
                size_t row = j->n_rows++;
                j->rows[row].service = id;
                j->rows[row].count = augma_mirakurun_parse_programs(programs, id, augma_wall_ms(), j->rows[row].items, 3);
                json_object_put(programs);
            }
        }
        return;
    }
    struct json_object *request = json_object_new_object();
    struct json_object *ids = json_object_new_array();
    for (size_t i = 0; i < j->count; i++)
        json_object_array_add(ids, json_object_new_int64((int64_t)j->services[i]));
    json_object_object_add(request, "serviceIds", ids);
    char url[384];
    snprintf(url, sizeof(url), "%s/api/programs/window", j->m->base_url);
    AugmaHttpResp response;
    bool ok = augma_http_post_json(url, json_object_to_json_string(request), j->m->timeout_ms, &response);
    json_object_put(request);
    if (ok && response.http_status == 200 && response.body) {
        struct json_object *rows = json_tokener_parse(response.body);
        if (rows && json_object_is_type(rows, json_type_array)) {
            for (size_t i = 0; i < json_object_array_length(rows) && j->n_rows < 6; i++) {
                struct json_object *row = json_object_array_get_idx(rows, i);
                struct json_object *programs = augma_json_get_arr(row, "programs");
                size_t n = j->n_rows++;
                j->rows[n].service = (uint64_t)augma_json_get_int64(row, "serviceId", 0);
                if (programs) j->rows[n].count = augma_mirakurun_parse_programs(
                    programs, j->rows[n].service, augma_wall_ms(), j->rows[n].items, 3);
            }
        }
        if (rows) json_object_put(rows);
    }
    augma_http_resp_free(&response);
}

static void mira_fetch_program_window(AugmaTvBackend *b, const uint64_t *services, size_t count);

static void window_done(void *arg) {
    WindowJob *j = arg;
    MiraTv *m = j->m;
    m->window_inflight = false;
    if (!m->destroyed) {
        for (size_t i = 0; i < j->n_rows; i++) {
            size_t slot = 0;
            while (slot < m->n_window_cache && m->window_cache[slot].service_id != j->rows[i].service) slot++;
            if (slot == m->n_window_cache && slot < MAX_SERVICES) m->n_window_cache++;
            if (slot >= MAX_SERVICES) continue;
            m->window_cache[slot].service_id = j->rows[i].service;
            m->window_cache[slot].count = j->rows[i].count;
            memcpy(m->window_cache[slot].items, j->rows[i].items, sizeof(j->rows[i].items));
        }
        if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_PROGRAMS_CHANGED, NULL);
        if (m->window_pending_count) {
            uint64_t pending[6];
            size_t count = m->window_pending_count;
            memcpy(pending, m->window_pending, count * sizeof(*pending));
            m->window_pending_count = 0;
            mira_fetch_program_window(&m->base, pending, count);
        }
    }
    mira_job_free(m, j);
}

static void mira_fetch_program_window(AugmaTvBackend *b, const uint64_t *services, size_t count) {
    MiraTv *m = (MiraTv *)b;
    unsigned generation = atomic_fetch_add(&m->window_generation, 1) + 1;
    if (count > 6) count = 6;
    if (m->window_inflight) {
        memcpy(m->window_pending, services, count * sizeof(*services));
        m->window_pending_count = count;
        return;
    }
    WindowJob *j = calloc(1, sizeof(*j));
    if (!j) return;
    j->m = m;
    j->generation = generation;
    j->count = count;
    memcpy(j->services, services, count * sizeof(*services));
    m->window_inflight = true;
    m->pending_jobs++;
    augma_worker_submit(m->host->window_worker, window_run, window_done, j);
}

/* --- Scan polling & actions --- */
typedef struct {
    MiraTv *m;
    char method[8];
    char url[384];
    char setting_id[64];
    AugmaSettingResultCb cb;
    void *ud;

    bool ok;
    long status;
    bool is_scanning;
    char scan_status[24];
    char scan_type[16];
    char current_ch[32];
    int progress;
    int new_count;
    char last_log[128];
} ScanJob;

static void scan_job_run(void *arg) {
    ScanJob *j = arg;
    AugmaHttpResp r;
    bool ok = augma_http_request(j->method, j->url, NULL, 0, j->m->timeout_ms, &r);
    j->status = r.http_status;
    j->ok = ok && (r.http_status >= 200 && r.http_status < 300);
    if (r.body) {
        struct json_object *o = json_tokener_parse(r.body);
        if (o && json_object_is_type(o, json_type_object)) {
            j->is_scanning = augma_json_get_bool(o, "isScanning", false);
            augma_strlcpy(j->scan_status, augma_json_get_str(o, "status", ""), sizeof(j->scan_status));
            augma_strlcpy(j->scan_type, augma_json_get_str(o, "type", ""), sizeof(j->scan_type));
            augma_strlcpy(j->current_ch, augma_json_get_str(o, "currentChannel", ""), sizeof(j->current_ch));
            j->progress = augma_json_get_int(o, "progress", 0);
            j->new_count = augma_json_get_int(o, "newCount", 0);
            struct json_object *logs = augma_json_get_arr(o, "scanLog");
            if (logs && json_object_array_length(logs) > 0) {
                struct json_object *last = json_object_array_get_idx(logs, json_object_array_length(logs) - 1);
                if (last) augma_strlcpy(j->last_log, json_object_get_string(last), sizeof(j->last_log));
            }
            json_object_put(o);
        }
    }
    if (!j->ok && !j->last_log[0]) {
        snprintf(j->last_log, sizeof(j->last_log), "HTTP %ld %.96s", r.http_status, r.error_msg);
    }
    augma_http_resp_free(&r);
}

static void scan_poll_done(void *arg) {
    ScanJob *j = arg;
    MiraTv *m = j->m;
    m->scan_poll_inflight = false;
    if (m->destroyed) { mira_job_free(m, j); return; }

    if (!j->ok) {
        stop_scan_poller(m);
        m->is_scanning = false;
        if (j->status == 404 || !(m->caps & AUGMA_TV_CAP_SCAN)) {
            mira_job_free(m, j);
            return;
        }
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_SCAN_FAILED, "%s", j->last_log);
        augma_strlcpy(m->scan_strip_text, err.why, sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_ERR;
        m->scan_strip_visible = true;
        if (m->host && m->host->emit) {
            m->host->emit(m->host, AUGMA_EV_ERROR, &err);
            m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
        }
        mira_job_free(m, j);
        return;
    }

    m->is_scanning = j->is_scanning;
    m->scan_progress = j->progress;
    m->scan_new_count = j->new_count;
    if (j->scan_type[0]) augma_strlcpy(m->scan_type, j->scan_type, sizeof(m->scan_type));
    if (j->current_ch[0]) augma_strlcpy(m->scan_current_ch, j->current_ch, sizeof(m->scan_current_ch));

    if (m->is_scanning || strcmp(j->scan_status, "scanning") == 0) {
        m->is_scanning = true;
        snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                 "◈ SCANNING [%s]: Ch %s  (+%d new)",
                 m->scan_type, m->scan_current_ch, m->scan_new_count);
        m->scan_strip_style = AUGMA_BADGE_ACCENT;
        m->scan_strip_visible = true;
    } else if (strcmp(j->scan_status, "completed") == 0) {
        stop_scan_poller(m);
        snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                 _("tv.scan.complete_updated"),
                 m->scan_type, m->scan_new_count);
        m->scan_strip_style = AUGMA_BADGE_OK;
        m->scan_strip_visible = true;
        mira_refresh(&m->base, NULL, NULL);
    } else if (strcmp(j->scan_status, "cancelled") == 0) {
        stop_scan_poller(m);
        augma_strlcpy(m->scan_strip_text, _("tv.scan.stopped"), sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_NEUTRAL;
        m->scan_strip_visible = true;
    } else if (strcmp(j->scan_status, "error") == 0) {
        stop_scan_poller(m);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_SCAN_FAILED, "%s", j->last_log);
        augma_strlcpy(m->scan_strip_text, err.why, sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_ERR;
        m->scan_strip_visible = true;
        if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_ERROR, &err);
    }
    if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
    mira_job_free(m, j);
}

static void on_scan_poll_timer(void *ud) {
    MiraTv *m = ud;
    if (m->destroyed || !m->is_scanning) {
        stop_scan_poller(m);
        m->is_scanning = false;
        return;
    }
    if (m->scan_poll_inflight) return;
    if (!(m->caps & AUGMA_TV_CAP_SCAN)) {
        if ((++m->scan_poll_div % 2) != 0) return;
        m->scan_poll_inflight = true;
        RefreshJob *j = calloc(1, sizeof(*j));
        if (!j) { m->scan_poll_inflight = false; return; }
        j->m = m;
        j->from_scan_poll = true;
        m->pending_jobs++;
        augma_worker_submit(m->host->worker, refresh_run, refresh_done, j);
        return;
    }
    m->scan_poll_inflight = true;
    ScanJob *j = calloc(1, sizeof(*j));
    j->m = m;
    augma_strlcpy(j->method, "GET", sizeof(j->method));
    snprintf(j->url, sizeof(j->url), "%s/api/config/channels/scan", m->base_url);
    m->pending_jobs++;
    augma_worker_submit(m->host->worker, scan_job_run, scan_poll_done, j);
}

static void start_scan_poller(MiraTv *m) {
    if (m->scan_poll_timer <= 0 && m->host && m->host->loop) {
        m->scan_poll_div = 0;
        m->scan_poll_timer = augma_loop_add_timer(m->host->loop, 1000, true, on_scan_poll_timer, m);
    }
}

static void stop_scan_poller(MiraTv *m) {
    if (m->scan_poll_timer > 0 && m->host && m->host->loop) {
        augma_loop_cancel_timer(m->host->loop, m->scan_poll_timer);
        m->scan_poll_timer = 0;
    }
}

static void scan_cmd_done(void *arg) {
    ScanJob *j = arg;
    MiraTv *m = j->m;
    if (m->destroyed) { mira_job_free(m, j); return; }

    if (!j->ok) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_SCAN_FAILED, "%s", j->last_log);
        if (j->cb) j->cb(j->ud, j->setting_id, false, &err, NULL);
        mira_job_free(m, j);
        return;
    }
    if (strcmp(j->method, "PUT") == 0) {
        m->is_scanning = true;
        m->scan_progress = 0;
        m->scan_new_count = 0;
        augma_strlcpy(m->scan_type, m->band_opts[m->scan_band_idx].id, sizeof(m->scan_type));
        snprintf(m->scan_strip_text, sizeof(m->scan_strip_text),
                 _("tv.scan.starting"), m->scan_type);
        m->scan_strip_style = AUGMA_BADGE_ACCENT;
        m->scan_strip_visible = true;
        start_scan_poller(m);
        if (j->cb) j->cb(j->ud, j->setting_id, true, NULL, _("tv.scan.started"));
    } else if (strcmp(j->method, "DELETE") == 0) {
        stop_scan_poller(m);
        m->is_scanning = false;
        augma_strlcpy(m->scan_strip_text, _("tv.scan.stopped"), sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_NEUTRAL;
        m->scan_strip_visible = true;
        if (j->cb) j->cb(j->ud, j->setting_id, true, NULL, _("tv.scan.stopped"));
    }
    if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
    mira_job_free(m, j);
}

/* Restart polling */
static void on_restart_poll_timer(void *ud);

static void on_restart_refresh_done(void *ud, bool ok, const AugmaError *err) {
    (void)err;
    MiraTv *m = ud;
    if (m->destroyed) return;
    if (ok) {
        if (m->restart_timer > 0) {
            augma_loop_cancel_timer(m->host->loop, m->restart_timer);
            m->restart_timer = 0;
        }
        augma_strlcpy(m->scan_strip_text, _("tv.server.restart_complete"), sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_OK;
        m->scan_strip_visible = true;
        if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_SETTINGS_CHANGED, NULL);
    }
}

static void on_restart_poll_timer(void *ud) {
    MiraTv *m = ud;
    m->restart_ticks++;
    if (m->restart_ticks > 30) {
        augma_loop_cancel_timer(m->host->loop, m->restart_timer);
        m->restart_timer = 0;
        return;
    }
    mira_refresh(&m->base, on_restart_refresh_done, m);
}

static void restart_cmd_done(void *arg) {
    ScanJob *j = arg;
    MiraTv *m = j->m;
    if (!m->destroyed) {
        m->restart_ticks = 0;
        if (m->restart_timer > 0) augma_loop_cancel_timer(m->host->loop, m->restart_timer);
        m->restart_timer = augma_loop_add_timer(m->host->loop, 2000, true, on_restart_poll_timer, m);
        augma_strlcpy(m->scan_strip_text, _("tv.server.restart_waiting"), sizeof(m->scan_strip_text));
        m->scan_strip_style = AUGMA_BADGE_WARN;
        m->scan_strip_visible = true;
        if (j->cb) j->cb(j->ud, j->setting_id, true, NULL, _("tv.server.restarting"));
    }
    mira_job_free(m, j);
}

/* --- SettingsProvider --- */
static size_t ms_count(void *self) { (void)self; return 6; }
static const AugmaSettingDesc *ms_describe(void *self, size_t idx) {
    MiraTv *m = self;
    return idx < 6 ? &m->descs[idx] : NULL;
}

static bool ms_get(void *self, const char *id, AugmaSettingValue *out) {
    MiraTv *m = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "tv.health") == 0) {
        const char *flavor = (m->caps & AUGMA_TV_CAP_SCAN)
                             ? ((m->caps & AUGMA_TV_CAP_FORMAT_SELECT) ? "Mirakurun (4K)" : "Mirakurun")
                             : "mirakc";
        snprintf(out->text, sizeof(out->text), _("tv.status.summary"),
                 flavor, m->server_version[0] ? m->server_version : "--",
                 m->tuners_using, m->tuners_total, m->n_services);
        out->style = m->n_services > 0 ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "tv.scan.band") == 0) { out->i = m->scan_band_idx; return true; }
    if (strcmp(id, "tv.scan.refresh") == 0) { out->i = m->scan_refresh ? 1 : 0; return true; }
    if (strcmp(id, "tv.scan.run") == 0) {
        augma_strlcpy(out->text, _("tv.action.open_wizard"), sizeof(out->text));
        out->action_state = AUGMA_ACTION_IDLE;
        out->style = AUGMA_BADGE_ACCENT;
        return true;
    }
    if (strcmp(id, "tv.reload") == 0) {
        augma_strlcpy(out->text, _("tv.action.reload_channels"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "tv.restart") == 0) {
        augma_strlcpy(out->text, _("tv.action.restart_server"), sizeof(out->text));
        return true;
    }
    return false;
}

static void ms_set(void *self, const char *id, const AugmaSettingValue *v,
                   AugmaSettingResultCb cb, void *ud) {
    MiraTv *m = self;
    if (strcmp(id, "tv.scan.band") == 0 && v->i >= 0 && (size_t)v->i < m->n_band_opts) {
        m->scan_band_idx = v->i;
        if (cb) cb(ud, id, true, NULL, _("tv.scan.band_changed"));
        return;
    }
    if (strcmp(id, "tv.scan.refresh") == 0) {
        m->scan_refresh = (v->i != 0);
        if (cb) cb(ud, id, true, NULL, _("tv.scan.refresh_setting_changed"));
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("tv.settings.change_failed"));
}

typedef struct {
    AugmaSettingResultCb cb;
    void *ud;
    char id[64];
} ReloadCbCtx;

static void on_reload_done(void *ud, bool ok, const AugmaError *err) {
    ReloadCbCtx *rc = ud;
    if (rc->cb) {
        rc->cb(rc->ud, rc->id, ok, err, ok ? _("tv.channels.epg_updated") : NULL);
    }
    free(rc);
}

static void ms_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    MiraTv *m = self;
    if (strcmp(id, "tv.scan.run") == 0) {
        if (!(m->caps & AUGMA_TV_CAP_SCAN)) {
            bool started = augma_tuner_scan_bands_async(m->base_url, "ALL", -1);
            if (cb) cb(ud, id, started, NULL,
                       started ? _("tv.scan.all_bands_started")
                               : _("tv.tuner.none_available"));
            return;
        }
        ScanJob *j = calloc(1, sizeof(*j));
        j->m = m;
        j->cb = cb;
        j->ud = ud;
        augma_strlcpy(j->setting_id, id, sizeof(j->setting_id));
        if (m->is_scanning) {
            augma_strlcpy(j->method, "DELETE", sizeof(j->method));
            snprintf(j->url, sizeof(j->url), "%s/api/config/channels/scan", m->base_url);
        } else {
            augma_strlcpy(j->method, "PUT", sizeof(j->method));
            snprintf(j->url, sizeof(j->url), "%s/api/config/channels/scan?type=%s&async=true&refresh=%s",
                     m->base_url, m->band_opts[m->scan_band_idx].id, m->scan_refresh ? "true" : "false");
        }
        m->pending_jobs++;
        augma_worker_submit(m->host->worker, scan_job_run, scan_cmd_done, j);
        return;
    }
    if (strcmp(id, "tv.reload") == 0) {
        ReloadCbCtx *rc = calloc(1, sizeof(*rc));
        rc->cb = cb;
        rc->ud = ud;
        augma_strlcpy(rc->id, id, sizeof(rc->id));
        mira_refresh(&m->base, on_reload_done, rc);
        return;
    }
    if (strcmp(id, "tv.restart") == 0) {
        ScanJob *j = calloc(1, sizeof(*j));
        j->m = m;
        j->cb = cb;
        j->ud = ud;
        augma_strlcpy(j->setting_id, id, sizeof(j->setting_id));
        augma_strlcpy(j->method, "PUT", sizeof(j->method));
        snprintf(j->url, sizeof(j->url), "%s/api/restart", m->base_url);
        m->pending_jobs++;
        augma_worker_submit(m->host->worker, scan_job_run, restart_cmd_done, j);
        return;
    }
}

static bool ms_status(void *self, AugmaSettingCategory cat, AugmaSettingStatus *out) {
    MiraTv *m = self;
    if (cat != AUGMA_CAT_TUNER || !m->scan_strip_visible) return false;
    out->visible = true;
    augma_strlcpy(out->text, m->scan_strip_text, sizeof(out->text));
    out->progress_pct = m->is_scanning ? m->scan_progress : -1;
    out->style = m->scan_strip_style;
    out->code[0] = '\0';
    return true;
}

/* --- Backend Ops --- */
static AugmaTvBackend *mira_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)err;
    MiraTv *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->base.ops = &augma_tv_mirakurun;
    m->host = h;

    const char *url = augma_json_get_str(cfg, "url", NULL);
    if (!url || !url[0]) {
        const char *ep_name = augma_json_get_str(cfg, "endpoint", "");
        struct json_object *eps = augma_json_get_arr(cfg, "endpoints");
        if (eps) {
            size_t n = json_object_array_length(eps);
            for (size_t i = 0; i < n; i++) {
                struct json_object *e = json_object_array_get_idx(eps, i);
                if (i == 0 || strcmp(augma_json_get_str(e, "name", ""), ep_name) == 0) {
                    url = augma_json_get_str(e, "url", url);
                }
            }
        }
    }
    augma_strlcpy(m->base_url, (url && url[0]) ? url : "http://127.0.0.1:40772", sizeof(m->base_url));
    size_t ulen = strlen(m->base_url);
    while (ulen > 1 && m->base_url[ulen - 1] == '/') m->base_url[--ulen] = '\0';

    m->priority = augma_json_get_int(cfg, "priority", 1);
    if (m->priority < 0) m->priority = 0;
    m->max_force_priority = augma_json_get_int(cfg, "max_force_priority", 2);
    m->decode = augma_json_get_bool(cfg, "decode", true);
    m->remote_direct = augma_json_get_bool(cfg, "remote_direct", false);
    m->remote_bs4k_tlv = augma_json_get_bool(cfg, "remote_bs4k_tlv", false);
    m->timeout_ms = augma_json_get_int(cfg, "timeout_ms", 5000);

    struct json_object *ctypes = augma_json_get_arr(cfg, "channel_types");
    if (ctypes && json_object_array_length(ctypes) > 0) {
        size_t n = json_object_array_length(ctypes);
        for (size_t i = 0; i < n && m->n_allowed_types < 12; i++) {
            struct json_object *v = json_object_array_get_idx(ctypes, i);
            if (v) augma_strlcpy(m->allowed_types[m->n_allowed_types++], json_object_get_string(v), 8);
        }
    } else {
        const char *def[4] = { "GR", "BS", "CS", "BS4K" };
        for (int i = 0; i < 4; i++) augma_strlcpy(m->allowed_types[m->n_allowed_types++], def[i], 8);
    }

    struct json_object *stypes = augma_json_get_arr(cfg, "service_types");
    if (stypes && json_object_array_length(stypes) > 0) {
        size_t n = json_object_array_length(stypes);
        for (size_t i = 0; i < n && m->n_allowed_stypes < 8; i++) {
            struct json_object *v = json_object_array_get_idx(stypes, i);
            if (v) m->allowed_stypes[m->n_allowed_stypes++] = json_object_get_int(v);
        }
    } else {
        m->allowed_stypes[0] = 1;
        m->allowed_stypes[1] = 173;
        m->n_allowed_stypes = 2;
    }

    m->descs[0] = (AugmaSettingDesc){
        .id = "tv.health", .label = NI_("tv.health.label"),
        .hint = NI_("tv.health.hint"),
        .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_HIDDEN, .order = 10,
    };
    m->descs[1] = (AugmaSettingDesc){
        .id = "tv.scan.band", .label = NI_("tv.scan.band.label"),
        .hint = NI_("tv.scan.band.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ENUM,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 20,
    };
    m->descs[2] = (AugmaSettingDesc){
        .id = "tv.scan.refresh", .label = NI_("tv.scan.refresh.label"),
        .hint = NI_("tv.scan.refresh.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_TOGGLE,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 30,
    };
    m->descs[3] = (AugmaSettingDesc){
        .id = "tv.scan.run", .label = NI_("tv.scan.wizard.label"),
        .hint = NI_("tv.scan.wizard.hint"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 10,
    };
    m->descs[4] = (AugmaSettingDesc){
        .id = "tv.reload", .label = NI_("tv.reload.label"),
        .hint = NI_("tv.reload.hint"),
        .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_ACTION, .order = 50,
    };
    m->descs[5] = (AugmaSettingDesc){
        .id = "tv.restart", .label = NI_("tv.restart.label"),
        .hint = NI_("tv.restart.hint"),
        .category = AUGMA_CAT_SOURCES, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_HIDDEN | AUGMA_SETTING_F_DANGER, .order = 60,
    };
    update_setting_flags(m);

    m->provider = (AugmaSettingsProvider){
        .name = "tv",
        .self = m,
        .count = ms_count,
        .describe = ms_describe,
        .get = ms_get,
        .set = ms_set,
        .invoke = ms_invoke,
        .status = ms_status,
    };
    return &m->base;
}

static void mira_destroy(AugmaTvBackend *b) {
    MiraTv *m = (MiraTv *)b;
    if (!m) return;
    m->destroyed = true;
    stop_scan_poller(m);
    if (m->restart_timer > 0 && m->host && m->host->loop) {
        augma_loop_cancel_timer(m->host->loop, m->restart_timer);
    }
    if (!m->pending_jobs) free(m);
}

static uint32_t mira_caps(AugmaTvBackend *b) { return ((MiraTv *)b)->caps; }
static size_t mira_service_count(AugmaTvBackend *b) { return ((MiraTv *)b)->n_services; }
static const AugmaService *mira_service_at(AugmaTvBackend *b, size_t i) {
    MiraTv *m = (MiraTv *)b;
    return i < m->n_services ? &m->services[i] : NULL;
}

static size_t mira_programs(AugmaTvBackend *b, uint64_t service, int64_t from_ms,
                            const AugmaProgram **out, size_t max) {
    MiraTv *m = (MiraTv *)b;
    if (!m || !out || max == 0) return 0;
    for (size_t i = 0; i < MAX_PROG_SLOTS; i++) {
        if (m->prog_cache[i].service_id != service ||
            (int64_t)augma_monotonic_ms() - m->prog_cache[i].fetched_ms >= 60000) continue;
        size_t n = 0;
        for (size_t k = 0; k < m->prog_cache[i].count && n < max; k++) {
            const AugmaProgram *p = &m->prog_cache[i].items[k];
            int64_t end = p->start_ms + (p->duration_ms > 1 ? p->duration_ms : 3600000);
            if (end > from_ms) out[n++] = p;
        }
        return n;
    }
    for (size_t i = 0; i < m->n_window_cache; i++) {
        if (m->window_cache[i].service_id != service) continue;
        size_t n = 0;
        for (size_t k = 0; k < m->window_cache[i].count && n < max; k++) {
            const AugmaProgram *p = &m->window_cache[i].items[k];
            int64_t end = p->start_ms + (p->duration_ms > 1 ? p->duration_ms : 3600000);
            if (end > from_ms) out[n++] = p;
        }
        return n;
    }
    for (size_t i = 0; i < m->n_now_cache; i++) {
        if (m->now_cache[i].service != service) continue;
        const AugmaProgram *p = &m->now_cache[i];
        int64_t end = p->start_ms + (p->duration_ms > 1 ? p->duration_ms : 3600000);
        if (end > from_ms) {
            out[0] = p;
            return 1;
        }
        return 0;
    }
    return 0;
}

static bool mira_stream_request(AugmaTvBackend *b, const AugmaService *s, uint32_t accepted_formats,
                                const AugmaTuneOptions *opt, AugmaStreamRequest *out, AugmaError *err) {
    MiraTv *m = (MiraTv *)b;
    if (!m || !s) return false;

    AugmaStreamFormat fmt = s->native_format;
    if (!(accepted_formats & fmt)) {
        if (fmt == AUGMA_FMT_TLV && (m->caps & AUGMA_TV_CAP_FORMAT_SELECT) &&
            (accepted_formats & AUGMA_FMT_TS)) {
            fmt = AUGMA_FMT_TS;
        } else {
            if (err) {
                augma_error_set(err, AUGMA_ERR_STREAM_FORMAT, "%s %s → player unsupported",
                                s->type, fmt == AUGMA_FMT_TLV ? "TLV" : "TS");
            }
            return false;
        }
    }

    int32_t prio = (opt && opt->has_priority) ? opt->priority : m->priority;

    if (out) {
        memset(out, 0, sizeof(*out));
        if (fmt == AUGMA_FMT_TLV && s->sole_channel_service && !strncmp(m->base_url, "unix://", 7)) {
            snprintf(out->url, sizeof(out->url), "%s/api/channels/%s/%s/stream?decode=%d",
                     m->base_url, s->type, s->channel, m->decode ? 1 : 0);
        } else if (m->caps & AUGMA_TV_CAP_FORMAT_SELECT) {
            snprintf(out->url, sizeof(out->url), "%s/api/services/%llu/stream?decode=%d&format=%s",
                     m->base_url, (unsigned long long)s->id, m->decode ? 1 : 0,
                     fmt == AUGMA_FMT_TLV ? "tlv" : "ts");
            augma_strlcpy(out->expect_content_type,
                          fmt == AUGMA_FMT_TLV ? "application/octet-stream" : "video/MP2T",
                          sizeof(out->expect_content_type));
        } else {
            int dec = (fmt == AUGMA_FMT_TLV) ? 0 : (m->decode ? 1 : 0);
            snprintf(out->url, sizeof(out->url), "%s/api/services/%llu/stream?decode=%d",
                     m->base_url, (unsigned long long)s->id, dec);
            out->expect_content_type[0] = '\0';
        }
        snprintf(out->headers[0], sizeof(out->headers[0]), "X-Mirakurun-Priority: %d", prio);
        out->n_headers = 1;
        out->format = fmt;
        snprintf(out->channel_spec, sizeof(out->channel_spec), "%s/%s/%u",
                 s->type, s->channel, (unsigned)s->service_id);
    }
    return true;
}

/* --- Preflight job (BLUEPRINT §6.4b) --- */
typedef struct {
    MiraTv *m;
    AugmaService target;
    int32_t our_priority;
    int32_t max_force_priority;
    char base_url[256];
    AugmaTvPreflightCb cb;
    void *ud;

    AugmaTunePreflight pf;
    /* Resolved on loop thread against m->services[] */
    uint64_t holder_url_svc_ids[4];
    uint16_t holder_sids[4];
} PreflightJob;

static void preflight_run(void *arg) {
    PreflightJob *j = arg;
    memset(&j->pf, 0, sizeof(j->pf));

    char url[384];
    snprintf(url, sizeof(url), "%s/api/tuners", j->base_url);
    long status = 0;
    struct json_object *arr = augma_http_get_json(url, 1500, &status, NULL, NULL, 0);
    if (!arr || status != 200 || !json_object_is_type(arr, json_type_array)) {
        if (arr) json_object_put(arr);
        return; /* fail open */
    }

    bool any_candidate = false;
    bool has_clear_candidate = false;
    int32_t min_holder_prio = 0x7fffffff;

    size_t nt = json_object_array_length(arr);
    for (size_t i = 0; i < nt; i++) {
        struct json_object *to = json_object_array_get_idx(arr, i);
        if (!to || !json_object_is_type(to, json_type_object)) continue;
        if (!augma_json_get_bool(to, "isAvailable", true)) continue;
        if (augma_json_get_bool(to, "isFault", false)) continue;

        /* Check if tuner supports target.type */
        bool supports = false;
        struct json_object *types = augma_json_get_arr(to, "types");
        if (types) {
            size_t k = json_object_array_length(types);
            for (size_t ti = 0; ti < k; ti++) {
                struct json_object *tv = json_object_array_get_idx(types, ti);
                const char *ts = tv ? json_object_get_string(tv) : NULL;
                if (ts && strcmp(ts, j->target.type) == 0) { supports = true; break; }
            }
        }
        if (!supports) continue;
        any_candidate = true;

        if (augma_json_get_bool(to, "isFree", false) || !augma_json_get_bool(to, "isUsing", false)) {
            has_clear_candidate = true;
            break;
        }

        struct json_object *users = augma_json_get_arr(to, "users");
        if (!users || json_object_array_length(users) == 0) {
            has_clear_candidate = true;
            break;
        }

        bool has_external = false;
        bool same_channel = false;
        int32_t ext_max_prio = -2;
        char agents[96] = {0};
        char h_ctype[8] = {0};
        char h_ch[16] = {0};
        uint64_t url_sid = 0;
        uint16_t ss_sid = 0;

        size_t nu = json_object_array_length(users);
        for (size_t u = 0; u < nu; u++) {
            struct json_object *uo = json_object_array_get_idx(users, u);
            if (!uo || !json_object_is_type(uo, json_type_object)) continue;
            const char *agent = augma_json_get_str(uo, "agent", "");
            const char *uid = augma_json_get_str(uo, "id", "");
            int32_t uprio = augma_json_get_int(uo, "priority", 0);

            /* Check streamSetting.channel for same-channel sharing */
            struct json_object *ss = augma_json_get_obj(uo, "streamSetting");
            if (ss) {
                struct json_object *ch = augma_json_get_obj(ss, "channel");
                if (ch) {
                    const char *ct = augma_json_get_str(ch, "type", "");
                    const char *cn = augma_json_get_str(ch, "channel", "");
                    if (ct[0] && cn[0]) {
                        if (!h_ctype[0]) {
                            augma_strlcpy(h_ctype, ct, sizeof(h_ctype));
                            augma_strlcpy(h_ch, cn, sizeof(h_ch));
                        }
                        if (strcmp(ct, j->target.type) == 0 && strcmp(cn, j->target.channel) == 0) {
                            same_channel = true;
                        }
                    }
                }
                int sid = augma_json_get_int(ss, "serviceId", 0);
                if (sid > 0 && !ss_sid) ss_sid = (uint16_t)sid;
            }
            const char *uurl = augma_json_get_str(uo, "url", "");
            if (uurl[0] && !url_sid) {
                const char *p = strstr(uurl, "/services/");
                if (p) url_sid = strtoull(p + 10, NULL, 10);
            }

            /* Exclude augma-osd's own stream */
            if (strncmp(agent, "augma-osd", 9) == 0) continue;

            has_external = true;
            if (uprio > ext_max_prio) ext_max_prio = uprio;
            char label[96] = {0};
            char host_ip[64] = {0};
            if (uid && uid[0] && strncmp(uid, "unix:", 5) != 0 &&
                (strchr(uid, '.') || strchr(uid, '['))) {
                if (uid[0] == '[') {
                    const char *rb = strchr(uid, ']');
                    if (rb && (size_t)(rb - uid - 1) < sizeof(host_ip)) {
                        memcpy(host_ip, uid + 1, (size_t)(rb - uid - 1));
                        host_ip[rb - uid - 1] = '\0';
                    }
                } else {
                    const char *colon = strchr(uid, ':');
                    size_t len = colon ? (size_t)(colon - uid) : strlen(uid);
                    if (len >= sizeof(host_ip)) len = sizeof(host_ip) - 1;
                    memcpy(host_ip, uid, len);
                    host_ip[len] = '\0';
                }
            }
            if (agent && agent[0] && host_ip[0] && strstr(agent, host_ip) == NULL) {
                snprintf(label, sizeof(label), "%s (%s)", agent, host_ip);
            } else if (agent && agent[0]) {
                augma_strlcpy(label, agent, sizeof(label));
            } else if (host_ip[0]) {
                augma_strlcpy(label, host_ip, sizeof(label));
            } else if (uid && uid[0]) {
                augma_strlcpy(label, uid, sizeof(label));
            } else {
                augma_strlcpy(label, "external", sizeof(label));
            }
            if (strstr(agents, label) == NULL) {
                if (agents[0]) strncat(agents, ", ", sizeof(agents) - strlen(agents) - 1);
                strncat(agents, label, sizeof(agents) - strlen(agents) - 1);
            }
        }

        if (!has_external || same_channel || ext_max_prio < j->our_priority) {
            has_clear_candidate = true;
            break;
        }

        if (j->pf.n_holders < 4) {
            size_t idx = j->pf.n_holders++;
            AugmaTunerHolder *h = &j->pf.holders[idx];
            augma_strlcpy(h->tuner_name, augma_json_get_str(to, "name", "Tuner"), sizeof(h->tuner_name));
            augma_strlcpy(h->channel_type, h_ctype[0] ? h_ctype : j->target.type, sizeof(h->channel_type));
            augma_strlcpy(h->channel, h_ch, sizeof(h->channel));
            augma_strlcpy(h->agents, agents[0] ? agents : "external client", sizeof(h->agents));
            h->max_priority = ext_max_prio;
            j->holder_url_svc_ids[idx] = url_sid;
            j->holder_sids[idx] = ss_sid;
            if (ext_max_prio < min_holder_prio) min_holder_prio = ext_max_prio;
        }
    }

    json_object_put(arr);

    if (any_candidate && !has_clear_candidate && j->pf.n_holders > 0) {
        j->pf.conflict = true;
        int32_t want_prio = min_holder_prio + 1;
        j->pf.force_allowed = (want_prio <= j->max_force_priority);
        j->pf.force_priority = j->pf.force_allowed ? want_prio : j->max_force_priority;
    }
}

static void preflight_done(void *arg) {
    PreflightJob *j = arg;
    MiraTv *m = j->m;
    if (!m->destroyed) {
        for (size_t i = 0; i < j->pf.n_holders; i++) {
            AugmaTunerHolder *h = &j->pf.holders[i];
            const AugmaService *found = NULL;
            if (j->holder_url_svc_ids[i]) {
                for (size_t s = 0; s < m->n_services; s++) {
                    if (m->services[s].id == j->holder_url_svc_ids[i]) { found = &m->services[s]; break; }
                }
            }
            if (!found && j->holder_sids[i]) {
                for (size_t s = 0; s < m->n_services; s++) {
                    if (m->services[s].service_id == j->holder_sids[i] &&
                        strcmp(m->services[s].type, h->channel_type) == 0) {
                        found = &m->services[s];
                        break;
                    }
                }
            }
            if (!found && h->channel[0]) {
                for (size_t s = 0; s < m->n_services; s++) {
                    if (strcmp(m->services[s].type, h->channel_type) == 0 &&
                        strcmp(m->services[s].channel, h->channel) == 0) {
                        found = &m->services[s];
                        break;
                    }
                }
            }
            if (found) {
                h->service = found->id;
                snprintf(h->service_text, sizeof(h->service_text), "%.7s %03u %.44s",
                         found->type, (unsigned)found->number, found->name);
            } else if (h->channel[0]) {
                snprintf(h->service_text, sizeof(h->service_text), "%.7s %.15s",
                         h->channel_type, h->channel);
            } else {
                augma_strlcpy(h->service_text, h->tuner_name, sizeof(h->service_text));
            }
        }
        if (j->cb) j->cb(j->ud, &j->pf, NULL);
    }
    mira_job_free(m, j);
}

static void mira_preflight(AugmaTvBackend *b, const AugmaService *s, AugmaTvPreflightCb cb, void *ud) {
    MiraTv *m = (MiraTv *)b;
    if (!m || !s || !(m->caps & AUGMA_TV_CAP_TUNERS)) {
        AugmaTunePreflight empty = {0};
        if (cb) cb(ud, &empty, NULL);
        return;
    }
    PreflightJob *j = calloc(1, sizeof(*j));
    if (!j) {
        AugmaTunePreflight empty = {0};
        if (cb) cb(ud, &empty, NULL);
        return;
    }
    j->m = m;
    j->target = *s;
    j->our_priority = m->priority;
    j->max_force_priority = m->max_force_priority;
    augma_strlcpy(j->base_url, m->base_url, sizeof(j->base_url));
    j->cb = cb;
    j->ud = ud;
    m->pending_jobs++;
    augma_worker_submit(m->host->worker, preflight_run, preflight_done, j);
}

static void mira_set_priority(AugmaTvBackend *b, int32_t priority) {
    MiraTv *m = (MiraTv *)b;
    if (!m) return;
    m->priority = priority < 0 ? 0 : priority;
}

static const AugmaSettingsProvider *mira_settings(AugmaTvBackend *b) {
    return &((MiraTv *)b)->provider;
}

static size_t mira_badges(AugmaTvBackend *b, const AugmaService *s, AugmaBadge *out, size_t max) {
    (void)b;
    if (!s || !out || max == 0) return 0;
    size_t n = 0;
    if (n < max) {
        augma_strlcpy(out[n].label, s->native_format == AUGMA_FMT_TLV ? "TLV" : "TS", 24);
        out[n].style = AUGMA_BADGE_NEUTRAL;
        n++;
    }
    return n;
}

static size_t mira_summary(AugmaTvBackend *b, char out[][64], size_t max) {
    MiraTv *m = (MiraTv *)b;
    if (!out || max == 0) return 0;
    if (m->tuners_total > 0) {
        snprintf(out[0], 64, _("tv.tuner.usage"), m->tuners_using, m->tuners_total);
    } else {
        augma_strlcpy(out[0], m->n_services > 0 ? _("tv.tuner.connected") : _("tv.tuner.disconnected"), 64);
    }
    return 1;
}

static bool mira_logo_url(AugmaTvBackend *b, const AugmaService *s, char *out, size_t n) {
    MiraTv *m = (MiraTv *)b;
    if (!m || !s || !s->has_logo || !out || n == 0) return false;
    snprintf(out, n, "%s/api/services/%llu/logo", m->base_url, (unsigned long long)s->id);
    return true;
}

static bool mira_scan_info(AugmaTvBackend *b, char *ch, size_t ch_sz, int *pct, int *eta_s) {
    MiraTv *m = (MiraTv *)b;
    if (!m || !m->is_scanning) return false;
    if (ch && ch_sz > 0) {
        if (m->scan_type[0] && m->scan_current_ch[0]) {
            snprintf(ch, ch_sz, "%s / %s", m->scan_type, m->scan_current_ch);
        } else {
            augma_strlcpy(ch, m->scan_current_ch[0] ? m->scan_current_ch : "...", ch_sz);
        }
    }
    if (pct) *pct = m->scan_progress;
    if (eta_s) *eta_s = m->scan_eta_s;
    return true;
}

const AugmaTvBackendOps augma_tv_mirakurun = {
    .name = "mirakurun",
    .create = mira_create,
    .destroy = mira_destroy,
    .caps = mira_caps,
    .refresh = mira_refresh,
    .service_count = mira_service_count,
    .service_at = mira_service_at,
    .fetch_programs = mira_fetch_programs,
    .fetch_program_window = mira_fetch_program_window,
    .programs = mira_programs,
    .stream_request = mira_stream_request,
    .preflight = mira_preflight,
    .set_priority = mira_set_priority,
    .settings = mira_settings,
    .badges = mira_badges,
    .summary = mira_summary,
    .logo_url = mira_logo_url,
    .scan_info = mira_scan_info,
};
