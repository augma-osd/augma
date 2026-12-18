#include "core/i18n.h"
#include "caption/session.h"
#include "caption/b24.h"
#include "caption/b62.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct AugmaCaptionSession {
    pthread_mutex_t lock;
    AugmaCaptionRender *render;
    AugmaB24 *b24;
    AugmaB62 *b62;
    AugmaStreamTap tap;
    bool enabled;
    atomic_uint refs;
    uint64_t track_ids[8];
    char track_languages[8][48];
    size_t n_tracks;
    size_t selected;
    AugmaStreamFormat format;
    unsigned b24_language;
    char preferred_language[48];
    bool preference_applied;
    bool direct_tlv;
};

static void retain(void *ud) { atomic_fetch_add(&((AugmaCaptionSession *)ud)->refs, 1); }
static void release(void *ud) { augma_caption_session_free(ud); }

static void on_b24(void *ud, const aribcc_caption_t *caption) {
    AugmaCaptionSession *s = ud;
    augma_caption_render_append_b24(s->render, caption);
}
static void on_b62(void *ud, const aribcc_b62_document_result_t *document) {
    AugmaCaptionSession *s = ud;
    augma_caption_render_append_b62(s->render, document);
}
static void on_track(void *ud, uint64_t id, const char *language, int removed) {
    AugmaCaptionSession *s = ud;
    size_t i = 0;
    while (i < s->n_tracks && s->track_ids[i] != id) i++;
    if (removed) {
        if (i < s->n_tracks) {
            for (size_t j = i + 1; j < s->n_tracks; j++) {
                s->track_ids[j-1] = s->track_ids[j];
                memcpy(s->track_languages[j-1], s->track_languages[j], sizeof(s->track_languages[0]));
            }
            s->n_tracks--;
            if (s->selected >= s->n_tracks) s->selected = 0;
        }
    } else if (i == s->n_tracks && i < 8) {
        s->track_ids[i] = id;
        snprintf(s->track_languages[i], sizeof(s->track_languages[i]), "%s", language && *language ? language : _("caption.unspecified"));
        s->n_tracks++;
    }
}
void augma_caption_session_tlv_track(AugmaCaptionSession *s, uint64_t id, const char *language, int removed) {
    pthread_mutex_lock(&s->lock);
    s->format = AUGMA_FMT_TLV;
    s->direct_tlv = true;
    on_track(s, id, language, removed);
    if (!s->preference_applied && s->preferred_language[0]) {
        for (size_t i = 0; i < s->n_tracks; i++)
            if (!strcmp(s->track_languages[i], s->preferred_language)) {
                s->selected = i; s->preference_applied = true; break;
            }
    }
    pthread_mutex_unlock(&s->lock);
}
void augma_caption_session_tlv_au(AugmaCaptionSession *s, const aribtlv_access_unit *unit) {
    pthread_mutex_lock(&s->lock);
    if (s->n_tracks && s->track_ids[s->selected] == unit->track_id)
        augma_b62_access_unit(s->b62, unit);
    pthread_mutex_unlock(&s->lock);
}
static void on_bytes(void *ud, const uint8_t *data, size_t len, AugmaStreamFormat format) {
    AugmaCaptionSession *s = ud;
    pthread_mutex_lock(&s->lock);
    s->format = format;
    if (format == AUGMA_FMT_TS) augma_b24_feed(s->b24, data, len);
    else if (format == AUGMA_FMT_TLV) augma_b62_push(s->b62, data, len);
    if (!s->preference_applied && s->preferred_language[0]) {
        if (format == AUGMA_FMT_TS) {
            for (unsigned lang = 1; lang <= 2; lang++) {
                uint32_t code = augma_b24_language_code(s->b24, lang);
                char name[4] = { (char)(code >> 16), (char)(code >> 8), (char)code, 0 };
                if (code && !strcmp(name, s->preferred_language)) {
                    if (lang != s->b24_language) {
                        augma_b24_set_language(s->b24, lang);
                        s->b24_language = lang;
                        augma_caption_render_flush(s->render);
                    }
                    s->preference_applied = true;
                    break;
                }
            }
        } else if (format == AUGMA_FMT_TLV) {
            for (size_t i = 0; i < s->n_tracks; i++) {
                if (!strcmp(s->track_languages[i], s->preferred_language) &&
                    augma_b62_select_track(s->b62, s->track_ids[i]) == 0) {
                    s->selected = i; augma_caption_render_flush(s->render);
                    s->preference_applied = true; break;
                }
            }
        }
    }
    pthread_mutex_unlock(&s->lock);
}
void augma_caption_session_ts(AugmaCaptionSession *s, const uint8_t *data, size_t size) {
    on_bytes(s, data, size, AUGMA_FMT_TS);
}
void augma_caption_session_b24(AugmaCaptionSession *s, const uint8_t *data, size_t size, int64_t pts_ms) {
    pthread_mutex_lock(&s->lock);
    s->format = AUGMA_FMT_TS;
    augma_b24_payload(s->b24, data, size, pts_ms);
    pthread_mutex_unlock(&s->lock);
    on_bytes(s, NULL, 0, AUGMA_FMT_TS);
}
AugmaCaptionSession *augma_caption_session_new(void) {
    AugmaCaptionSession *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    pthread_mutex_init(&s->lock, NULL);
    atomic_init(&s->refs, 1);
    s->b24_language = 1;
    s->render = augma_caption_render_new(1920, 1080);
    s->b24 = augma_b24_new(0, on_b24, s);
    s->b62 = augma_b62_new(on_b62, s);
    if (!s->render || !s->b24 || !s->b62) { augma_caption_session_free(s); return NULL; }
    augma_b62_set_track_callback(s->b62, on_track);
    s->tap = (AugmaStreamTap){ .ud = s, .on_bytes = on_bytes, .retain = retain, .release = release };
    return s;
}
void augma_caption_session_free(AugmaCaptionSession *s) {
    if (!s) return;
    if (atomic_fetch_sub(&s->refs, 1) != 1) return;
    if (s->b24) augma_b24_free(s->b24);
    if (s->b62) augma_b62_free(s->b62);
    augma_caption_render_free(s->render);
    pthread_mutex_destroy(&s->lock);
    free(s);
}
const AugmaStreamTap *augma_caption_session_tap(AugmaCaptionSession *s) { return &s->tap; }
void augma_caption_session_service(AugmaCaptionSession *s, uint16_t service_id) {
    pthread_mutex_lock(&s->lock);
    augma_b24_reset(s->b24, service_id);
    augma_b62_reset(s->b62);
    augma_caption_render_flush(s->render);
    pthread_mutex_unlock(&s->lock);
}
void augma_caption_session_enable(AugmaCaptionSession *s, bool enabled) {
    pthread_mutex_lock(&s->lock);
    s->enabled = enabled;
    pthread_mutex_unlock(&s->lock);
}
bool augma_caption_session_paint(AugmaCaptionSession *s, cairo_t *cr, int64_t pts) {
    pthread_mutex_lock(&s->lock);
    bool ok = !s->enabled || augma_caption_render_paint(s->render, cr, pts);
    pthread_mutex_unlock(&s->lock);
    return ok;
}
bool augma_caption_session_bounds(AugmaCaptionSession *s, int64_t pts, int *x, int *y, int *w, int *h,
                                  uint64_t *revision) {
    pthread_mutex_lock(&s->lock);
    bool ok = augma_caption_render_bounds(s->render, pts, x, y, w, h, revision);
    pthread_mutex_unlock(&s->lock);
    return ok;
}
int64_t augma_caption_session_next_ms(AugmaCaptionSession *s, int64_t pts) {
    pthread_mutex_lock(&s->lock);
    int64_t next = s->enabled ? augma_caption_render_next_ms(s->render, pts) : -1;
    pthread_mutex_unlock(&s->lock);
    return next;
}
size_t augma_caption_session_tracks(AugmaCaptionSession *s, AugmaSettingOption *out, size_t capacity, int *selected) {
    pthread_mutex_lock(&s->lock);
    if (s->format == AUGMA_FMT_TS) {
        size_t n = 0;
        *selected = 0;
        for (unsigned lang = 1; lang <= 2 && n < capacity; lang++) {
            uint32_t code = augma_b24_language_code(s->b24, lang);
            if (!code) continue;
            snprintf(out[n].id, sizeof(out[n].id), "%u", lang);
            snprintf(out[n].label, sizeof(out[n].label), "%c%c%c", (int)((code >> 16) & 255), (int)((code >> 8) & 255), (int)(code & 255));
            if (s->b24_language == lang) *selected = (int)n;
            n++;
        }
        pthread_mutex_unlock(&s->lock);
        return n;
    }
    size_t n = s->n_tracks < capacity ? s->n_tracks : capacity;
    for (size_t i = 0; i < n; i++) {
        snprintf(out[i].id, sizeof(out[i].id), "%llu", (unsigned long long)s->track_ids[i]);
        snprintf(out[i].label, sizeof(out[i].label), "%s", s->track_languages[i]);
    }
    *selected = (int)s->selected;
    pthread_mutex_unlock(&s->lock);
    return n;
}
bool augma_caption_session_select(AugmaCaptionSession *s, size_t index) {
    pthread_mutex_lock(&s->lock);
    if (s->format == AUGMA_FMT_TS) {
        size_t n = 0;
        for (unsigned lang = 1; lang <= 2; lang++) {
            if (!augma_b24_language_code(s->b24, lang)) continue;
            if (n++ == index) {
                augma_b24_set_language(s->b24, lang);
                s->b24_language = lang;
                augma_caption_render_flush(s->render);
                pthread_mutex_unlock(&s->lock);
                return true;
            }
        }
        pthread_mutex_unlock(&s->lock);
        return false;
    }
    bool ok = index < s->n_tracks && (s->direct_tlv || augma_b62_select_track(s->b62, s->track_ids[index]) == 0);
    if (ok) { s->selected = index; augma_caption_render_flush(s->render); }
    pthread_mutex_unlock(&s->lock);
    return ok;
}
void augma_caption_session_prefer_language(AugmaCaptionSession *s, const char *language) {
    pthread_mutex_lock(&s->lock);
    snprintf(s->preferred_language, sizeof(s->preferred_language), "%s", language);
    s->preference_applied = false;
    pthread_mutex_unlock(&s->lock);
}
