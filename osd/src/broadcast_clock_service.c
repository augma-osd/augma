#include "core/i18n.h"
#include "broadcast_clock_service.h"
#include "broadcast_clock.h"
#include "core/config.h"
#include "core/loop.h"
#include "util/json_util.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef AUGMA_HAVE_ARIBTLV
#include <aribtlv/aribtlv.h>
#endif

struct AugmaClockService {
    atomic_int refs;
    pthread_mutex_t mutex;
    pthread_mutex_t parse_mutex;
    pthread_cond_t cond;
    pthread_t thread;
    const AugmaSystemOps *sys;
    bool stopping, enabled, pending, parse_active;
    int64_t sample, sample_ms, last_ms;
    char state_dir[384], status[96];
    AugmaBroadcastClock ts;
    AugmaStreamTap tap;
    AugmaSettingsProvider provider;
    AugmaSettingDesc desc[2];
#ifdef AUGMA_HAVE_ARIBTLV
    aribtlv_demuxer *tlv;
#endif
};

static void sample(void *ud, int64_t seconds) {
    AugmaClockService *s = ud;
    pthread_mutex_lock(&s->mutex);
    int64_t now = (int64_t)augma_monotonic_ms();
    if (s->enabled && !s->pending && (!s->last_ms || now - s->last_ms >= 1800000)) {
        s->sample = seconds;
        s->sample_ms = now;
        s->pending = true;
        pthread_cond_signal(&s->cond);
    }
    pthread_mutex_unlock(&s->mutex);
}

void augma_clock_service_sample(AugmaClockService *service, int64_t unix_seconds) {
    if (service) sample(service, unix_seconds);
}

#ifdef AUGMA_HAVE_ARIBTLV
static void ntp(void *ud, const aribtlv_transport_ntp_clock *clock) {
    if (clock->transmit_time.timescale) {
        sample(ud, clock->transmit_time.value / clock->transmit_time.timescale - INT64_C(2208988800));
    }
}
#endif

static void on_bytes(void *ud, const uint8_t *p, size_t n, AugmaStreamFormat fmt) {
    AugmaClockService *s = ud;
    pthread_mutex_lock(&s->parse_mutex);
    pthread_mutex_lock(&s->mutex);
    bool due = s->enabled && !s->pending &&
               (!s->last_ms || (int64_t)augma_monotonic_ms() - s->last_ms >= 1800000);
    pthread_mutex_unlock(&s->mutex);
    if (!due) {
        s->parse_active = false;
        pthread_mutex_unlock(&s->parse_mutex);
        return;
    }
    if (!s->parse_active) {
        augma_broadcast_clock_init(&s->ts);
#ifdef AUGMA_HAVE_ARIBTLV
        if (s->tlv) aribtlv_demuxer_reset(s->tlv);
#endif
        s->parse_active = true;
    }
    if (fmt == AUGMA_FMT_TS) augma_broadcast_clock_feed(&s->ts, p, n, augma_monotonic_ms(), sample, s);
#ifdef AUGMA_HAVE_ARIBTLV
    if (fmt == AUGMA_FMT_TLV && s->tlv) aribtlv_demuxer_push(s->tlv, p, n);
#endif
    pthread_mutex_unlock(&s->parse_mutex);
}

static void retain(void *ud) {
    AugmaClockService *s = ud;
    atomic_fetch_add(&s->refs, 1);
}

void augma_clock_service_release(void *ud) {
    AugmaClockService *s = ud;
    if (!s || atomic_fetch_sub(&s->refs, 1) != 1) return;
    pthread_mutex_lock(&s->mutex);
    s->stopping = true;
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->mutex);
    pthread_join(s->thread, NULL);
#ifdef AUGMA_HAVE_ARIBTLV
    if (s->tlv) aribtlv_demuxer_destroy(s->tlv);
#endif
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->parse_mutex);
    pthread_mutex_destroy(&s->mutex);
    free(s);
}

static const char *status_text_for(AugmaClockSyncStatus st) {
    switch (st) {
    case AUGMA_CLOCK_SYNCED:            return _("clock.sync.completed");
    case AUGMA_CLOCK_ALREADY_SYNCED:    return _("clock.sync.already_synced");
    case AUGMA_CLOCK_NTP_ACTIVE:        return _("clock.sync.network_active");
    case AUGMA_CLOCK_UNAVAILABLE:       return _("clock.sync.unavailable");
    case AUGMA_CLOCK_PERMISSION_DENIED: return _("clock.sync.permission_denied");
    case AUGMA_CLOCK_UNSUPPORTED:
    default:                            return _("clock.sync.systemd_required");
    }
}

static void *run(void *ud) {
    AugmaClockService *s = ud;
    pthread_mutex_lock(&s->mutex);
    while (!s->stopping) {
        while (!s->pending && !s->stopping) pthread_cond_wait(&s->cond, &s->mutex);
        if (s->stopping) break;
        int64_t t = s->sample, stamp = s->sample_ms;
        s->pending = false;
        s->last_ms = stamp;
        pthread_mutex_unlock(&s->mutex);

        int64_t target_sec = t + ((int64_t)augma_monotonic_ms() - stamp) / 1000;
        AugmaClockSyncStatus st = (s->sys && s->sys->sync_wall_clock)
            ? s->sys->sync_wall_clock(NULL, target_sec)
            : AUGMA_CLOCK_UNSUPPORTED;

        pthread_mutex_lock(&s->mutex);
        augma_strlcpy(s->status, status_text_for(st), sizeof(s->status));
    }
    pthread_mutex_unlock(&s->mutex);
    return NULL;
}

static size_t count(void *p) { (void)p; return 2; }
static const AugmaSettingDesc *describe(void *p, size_t i) {
    AugmaClockService *s = p;
    return i < 2 ? &s->desc[i] : NULL;
}

static bool get(void *p, const char *id, AugmaSettingValue *v) {
    AugmaClockService *s = p;
    memset(v, 0, sizeof(*v));
    v->progress_pct = -1;
    pthread_mutex_lock(&s->mutex);
    if (!strcmp(id, "clock.enabled")) v->i = s->enabled;
    else if (!strcmp(id, "clock.status")) augma_strlcpy(v->text, s->status, sizeof(v->text));
    else { pthread_mutex_unlock(&s->mutex); return false; }
    pthread_mutex_unlock(&s->mutex);
    return true;
}

static void set(void *p, const char *id, const AugmaSettingValue *v, AugmaSettingResultCb cb, void *ud) {
    AugmaClockService *s = p;
    if (strcmp(id, "clock.enabled")) {
        if (cb) cb(ud, id, false, NULL, _("clock.settings.change_failed"));
        return;
    }
    struct json_object *o = json_object_new_object();
    json_object_object_add(o, "enabled", json_object_new_boolean(v->i != 0));
    bool ok = augma_state_save_section(s->state_dir, "broadcast_clock", o);
    json_object_put(o);
    if (ok) {
        pthread_mutex_lock(&s->mutex);
        s->enabled = v->i != 0;
        s->pending = false;
        s->last_ms = 0;
    augma_strlcpy(s->status, s->enabled ? _("clock.sync.waiting") : _("clock.sync.disabled"), sizeof(s->status));
        pthread_mutex_unlock(&s->mutex);
    }
    if (cb) cb(ud, id, ok, NULL, ok ? _("clock.settings.saved") : _("clock.settings.save_failed"));
}

AugmaClockService *augma_clock_service_new(const char *state_dir, const AugmaSystemOps *sys) {
    AugmaClockService *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->sys = sys ? sys : &augma_system_posix;
    atomic_init(&s->refs, 1);
    pthread_mutex_init(&s->mutex, NULL);
    pthread_mutex_init(&s->parse_mutex, NULL);
    pthread_cond_init(&s->cond, NULL);
    augma_strlcpy(s->state_dir, state_dir, sizeof(s->state_dir));
    struct json_object *o = augma_state_load_section(s->state_dir, "broadcast_clock");
    if (o) {
        s->enabled = augma_json_get_bool(o, "enabled", false);
        json_object_put(o);
    }
    augma_strlcpy(s->status, s->enabled ? _("clock.sync.waiting") : _("clock.sync.disabled"), sizeof(s->status));
    augma_broadcast_clock_init(&s->ts);
#ifdef AUGMA_HAVE_ARIBTLV
    aribtlv_callbacks callbacks = { .struct_size = sizeof(callbacks), .on_transport_ntp_clock = ntp };
    aribtlv_config config;
    aribtlv_config_init(&config);
    config.collect_application_resources = 0;
    s->tlv = aribtlv_demuxer_create(&config, &callbacks, s);
#endif
    s->tap = (AugmaStreamTap){ .ud = s, .on_bytes = on_bytes, .retain = retain, .release = augma_clock_service_release };
    s->desc[0] = (AugmaSettingDesc){ .id = "clock.enabled", .label = NI_("clock.sync.enabled_label"), .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_TOGGLE, .order = 70 };
    s->desc[1] = (AugmaSettingDesc){ .id = "clock.status", .label = NI_("clock.sync.status_label"), .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_INFO, .flags = AUGMA_SETTING_F_VOLATILE, .order = 71 };
    s->provider = (AugmaSettingsProvider){ .name = "broadcast-clock", .self = s, .count = count, .describe = describe, .get = get, .set = set };
    if (pthread_create(&s->thread, NULL, run, s) != 0) {
        pthread_cond_destroy(&s->cond);
        pthread_mutex_destroy(&s->parse_mutex);
        pthread_mutex_destroy(&s->mutex);
        free(s);
        return NULL;
    }
    return s;
}

const AugmaStreamTap *augma_clock_service_tap(AugmaClockService *s) { return &s->tap; }
const AugmaSettingsProvider *augma_clock_service_settings(AugmaClockService *s) { return &s->provider; }
