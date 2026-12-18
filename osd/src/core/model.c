#include "core/i18n.h"
#include "core/model.h"
#include <stdio.h>
#include <string.h>

size_t augma_model_service_count(const AugmaModel *m) {
    if (!m || !m->tv || !m->tv->ops->service_count) return 0;
    return m->tv->ops->service_count(m->tv);
}

const AugmaService *augma_model_service_at(const AugmaModel *m, size_t idx) {
    if (!m || !m->tv || !m->tv->ops->service_at) return NULL;
    return m->tv->ops->service_at(m->tv, idx);
}

const AugmaService *augma_model_find_service(const AugmaModel *m, uint64_t id) {
    if (!id) return NULL;
    size_t n = augma_model_service_count(m);
    for (size_t i = 0; i < n; i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (s && s->id == id) return s;
    }
    return NULL;
}

bool augma_model_service_playable(const AugmaModel *m, const AugmaService *s) {
    if (!m || !s) return false;
    if (augma_model_service_hidden(m, s->id)) return false;
    if (m->is_service_playable) return m->is_service_playable(m->route_ud, s);
    return true;
}

bool augma_model_service_hidden(const AugmaModel *m, uint64_t service_id) {
    if (!m || !service_id) return false;
    if (m->is_service_hidden) return m->is_service_hidden(m->route_ud, service_id);
    return false;
}

size_t augma_model_programs(const AugmaModel *m, uint64_t service, int64_t from_ms,
                            const AugmaProgram **out, size_t max) {
    if (!m || !m->tv || !m->tv->ops->programs || !service) return 0;
    return m->tv->ops->programs(m->tv, service, from_ms, out, max);
}

size_t augma_model_collect_badges(const AugmaModel *m, const AugmaService *s,
                                  AugmaBadge *out, size_t max) {
    if (!m || !out || max == 0) return 0;
    size_t n = 0;
    if (m->device) {
        n += augma_device_badges(m->device, out + n, max - n);
    }
    size_t n_player = 0;
    if (n < max && m->player_badges) {
        n_player = m->player_badges(m->route_ud, out + n, max - n);
    } else if (n < max && m->active_player && m->active_player->ops->badges) {
        n_player = m->active_player->ops->badges(m->active_player, out + n, max - n);
    }
    n += n_player;
    /* TV backend badges report native stream format (TLV/TS); skip when the active player
     * already supplies the richer stream-format badge (e.g. TLV/HEVC or MPEG-TS). */
    if (n_player == 0 && n < max && m->tv && m->tv->ops->badges && s) {
        n += m->tv->ops->badges(m->tv, s, out + n, max - n);
    }
    if (n < max && m->databroadcast_active) {
        augma_strlcpy(out[n].label, _("model.data_broadcast"), sizeof(out[n].label));
        out[n].style = AUGMA_BADGE_ACCENT;
        n++;
    }
    if (n < max && m->audio_muted) {
        augma_strlcpy(out[n].label, "MUTE", sizeof(out[n].label));
        out[n].style = AUGMA_BADGE_ERR;
        n++;
    }
    return n;
}

void augma_model_collect_summary(const AugmaModel *m, char out[2][64]) {
    out[0][0] = '\0';
    out[1][0] = '\0';
    if (!m) return;
    size_t n = 0;
    if (m->device) {
        n += augma_device_summary(m->device, out + n, 2 - n);
    }
    if (n < 2 && m->tv && m->tv->ops->summary) {
        n += m->tv->ops->summary(m->tv, out + n, 2 - n);
    }
}

void augma_model_format_number(const AugmaService *s, char out[8]) {
    if (!s) {
        out[0] = '\0';
        return;
    }
    snprintf(out, 8, "%03u", (unsigned)s->number);
}

void *augma_model_service_logo(const AugmaModel *m, const AugmaService *s) {
    if (!m || !s || !m->service_logo) return NULL;
    return m->service_logo(m->route_ud, s);
}
