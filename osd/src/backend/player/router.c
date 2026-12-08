#include "backend/player/router.h"
#include "core/log.h"
#include "core/registry.h"
#include "util/json_util.h"
#include <stdlib.h>
#include <string.h>

#define MAX_ROUTES 8

struct AugmaPlayerRouter {
    AugmaHost *host;
    AugmaPlayerRoute routes[MAX_ROUTES];
    size_t n_routes;
    int active_route;      /* -1 if none */
    int pending_route;     /* -1 if none */
    AugmaService pending_svc;
    AugmaStreamRequest pending_req;
    bool switching;
    AugmaPlayerDoneCb stop_cb;
    void *stop_ud;

    bool has_volume;
    uint8_t volume;
    bool muted;
    uint16_t gain_q15;
};

static uint32_t parse_formats(struct json_object *cfg, AugmaPlayerBackend *p) {
    struct json_object *arr = augma_json_get_arr(cfg, "formats");
    uint32_t mask = 0;
    if (arr) {
        size_t n = json_object_array_length(arr);
        for (size_t i = 0; i < n; i++) {
            struct json_object *v = json_object_array_get_idx(arr, i);
            if (!v || !json_object_is_type(v, json_type_string)) continue;
            const char *s = json_object_get_string(v);
            if (strcmp(s, "tlv") == 0) mask |= AUGMA_FMT_TLV;
            else if (strcmp(s, "ts") == 0) mask |= AUGMA_FMT_TS;
        }
    }
    if (mask == 0 && p && p->ops->accepted_formats) {
        mask = p->ops->accepted_formats(p);
    }
    return mask ? mask : (AUGMA_FMT_TS | AUGMA_FMT_TLV);
}

static void add_route_obj(AugmaPlayerRouter *r, struct json_object *obj) {
    if (!obj || !json_object_is_type(obj, json_type_object) || r->n_routes >= MAX_ROUTES) return;
    AugmaPlayerRoute *rt = &r->routes[r->n_routes];
    memset(rt, 0, sizeof(*rt));

    const char *name = augma_json_get_str(obj, "name", NULL);
    const char *adapter = augma_json_get_str(obj, "adapter", "noop");
    augma_strlcpy(rt->name, (name && name[0]) ? name : adapter, sizeof(rt->name));
    rt->enabled = augma_json_get_bool(obj, "enabled", true);

    struct json_object *types = augma_json_get_arr(obj, "types");
    if (types) {
        size_t n = json_object_array_length(types);
        for (size_t i = 0; i < n && rt->n_types < 8; i++) {
            struct json_object *t = json_object_array_get_idx(types, i);
            if (t && json_object_is_type(t, json_type_string)) {
                augma_strlcpy(rt->types[rt->n_types++], json_object_get_string(t), 8);
            }
        }
    }

    if (rt->enabled) {
        const AugmaPlayerBackendOps *ops = augma_find_player_backend(adapter);
        if (!ops) {
            AUGMA_WARN("player-router", "route '%s': unknown adapter '%s', disabling route", rt->name, adapter);
            rt->enabled = false;
        } else {
            AugmaError cerr = {0};
            rt->player = ops->create(r->host, obj, &cerr);
            if (!rt->player) {
                AUGMA_WARN("player-router", "route '%s' (%s) init failed: %s — disabling route",
                           rt->name, adapter, cerr.why[0] ? cerr.why : cerr.code);
                rt->enabled = false;
            }
        }
    }

    rt->formats = parse_formats(obj, rt->player);
    r->n_routes++;
}

AugmaPlayerRouter *augma_player_router_create(AugmaHost *h, struct json_object *players_or_player,
                                              AugmaError *err) {
    (void)err;
    AugmaPlayerRouter *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->host = h;
    r->active_route = -1;
    r->pending_route = -1;

    if (players_or_player) {
        if (json_object_is_type(players_or_player, json_type_array)) {
            size_t n = json_object_array_length(players_or_player);
            for (size_t i = 0; i < n; i++) {
                add_route_obj(r, json_object_array_get_idx(players_or_player, i));
            }
        } else if (json_object_is_type(players_or_player, json_type_object)) {
            add_route_obj(r, players_or_player);
        }
    }

    if (r->n_routes == 0) {
        struct json_object *def = json_object_new_object();
        json_object_object_add(def, "name", json_object_new_string("default-noop"));
        json_object_object_add(def, "adapter", json_object_new_string("noop"));
        add_route_obj(r, def);
        json_object_put(def);
    }
    return r;
}

void augma_player_router_destroy(AugmaPlayerRouter *r) {
    if (!r) return;
    for (size_t i = 0; i < r->n_routes; i++) {
        if (r->routes[i].player && r->routes[i].player->ops->destroy) {
            r->routes[i].player->ops->destroy(r->routes[i].player);
        }
    }
    free(r);
}

static bool route_matches_type(const AugmaPlayerRoute *rt, const char *type) {
    if (rt->n_types == 0) return true;
    if (!type || !type[0]) return false;
    for (size_t i = 0; i < rt->n_types; i++) {
        if (strcmp(rt->types[i], type) == 0) return true;
    }
    return false;
}

int augma_player_router_resolve(AugmaPlayerRouter *r, AugmaTvBackend *tv, const AugmaService *s,
                                const AugmaTuneOptions *opt, AugmaStreamRequest *req, AugmaError *err) {
    if (!r || !tv || !s) return -1;
    for (size_t i = 0; i < r->n_routes; i++) {
        const AugmaPlayerRoute *rt = &r->routes[i];
        if (!rt->enabled || !rt->player) continue;
        if (!route_matches_type(rt, s->type)) continue;
        AugmaStreamRequest tmp = {0};
        AugmaError local_err = {0};
        if (tv->ops->stream_request &&
            tv->ops->stream_request(tv, s, rt->formats, opt, &tmp, &local_err)) {
            if (req) *req = tmp;
            return (int)i;
        }
    }
    if (err) {
        const char *fmt = (s->native_format == AUGMA_FMT_TLV) ? "TLV" : "TS";
        augma_error_set(err, AUGMA_ERR_STREAM_FORMAT, "%s/%s: no player route", s->type, fmt);
    }
    return -1;
}

static void on_old_route_stopped(void *ud) {
    AugmaPlayerRouter *r = ud;
    r->switching = false;
    int next = r->pending_route;
    r->pending_route = -1;

    AugmaPlayerDoneCb scb = r->stop_cb;
    void *sud = r->stop_ud;
    r->stop_cb = NULL;
    r->stop_ud = NULL;

    if (next < 0 || (size_t)next >= r->n_routes) {
        r->active_route = -1;
        if (scb) scb(sud);
        return;
    }
    if (scb) scb(sud);
    AugmaPlayerRoute *rt = &r->routes[next];
    if (!rt->enabled || !rt->player) {
        r->active_route = -1;
        return;
    }
    r->active_route = next;
    if (r->has_volume && rt->player->ops->set_volume) {
        rt->player->ops->set_volume(rt->player, r->volume, r->muted, r->gain_q15);
    }
    if (rt->player->ops->play) {
        rt->player->ops->play(rt->player, &r->pending_svc, &r->pending_req);
    }
}

void augma_player_router_play(AugmaPlayerRouter *r, AugmaTvBackend *tv, const AugmaService *s,
                              const AugmaTuneOptions *opt) {
    if (!r || !tv || !s) return;
    AugmaStreamRequest req = {0};
    AugmaError err = {0};
    int idx = augma_player_router_resolve(r, tv, s, opt, &req, &err);
    if (idx < 0) {
        if (r->host && r->host->emit) {
            r->host->emit(r->host, AUGMA_EV_ERROR, &err);
        }
        return;
    }

    if (r->switching) {
        r->pending_route = idx;
        r->pending_svc = *s;
        r->pending_req = req;
        return;
    }

    if (r->active_route >= 0 && r->active_route != idx) {
        AugmaPlayerRoute *old_rt = &r->routes[r->active_route];
        r->pending_route = idx;
        r->pending_svc = *s;
        r->pending_req = req;
        r->switching = true;
        if (old_rt->player && old_rt->player->ops->stop) {
            old_rt->player->ops->stop(old_rt->player, on_old_route_stopped, r);
        } else {
            on_old_route_stopped(r);
        }
        return;
    }

    r->active_route = idx;
    AugmaPlayerRoute *rt = &r->routes[idx];
    if (r->has_volume && rt->player && rt->player->ops->set_volume) {
        rt->player->ops->set_volume(rt->player, r->volume, r->muted, r->gain_q15);
    }
    if (rt->player && rt->player->ops->play) {
        rt->player->ops->play(rt->player, s, &req);
    }
}

void augma_player_router_stop(AugmaPlayerRouter *r, AugmaPlayerDoneCb cb, void *ud) {
    if (!r) {
        if (cb) cb(ud);
        return;
    }
    r->pending_route = -1;
    if (r->switching) {
        r->stop_cb = cb;
        r->stop_ud = ud;
        return;
    }
    if (r->active_route >= 0 && (size_t)r->active_route < r->n_routes) {
        AugmaPlayerRoute *rt = &r->routes[r->active_route];
        r->active_route = -1;
        if (rt->player && rt->player->ops->stop) {
            rt->player->ops->stop(rt->player, cb, ud);
            return;
        }
    }
    if (cb) cb(ud);
}

void augma_player_router_status(AugmaPlayerRouter *r, AugmaPlayerStatus *out) {
    memset(out, 0, sizeof(*out));
    out->state = AUGMA_PLAYER_IDLE;
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return;
    AugmaPlayerRoute *rt = &r->routes[r->active_route];
    if (rt->player && rt->player->ops->status) {
        rt->player->ops->status(rt->player, out);
    }
}

uint32_t augma_player_router_caps(AugmaPlayerRouter *r) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return 0;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return (p && p->ops->caps) ? p->ops->caps(p) : 0;
}

bool augma_player_router_clock(AugmaPlayerRouter *r, int64_t *pts_us) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return false;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->clock && p->ops->clock(p, pts_us);
}

bool augma_player_router_audio_next(AugmaPlayerRouter *r) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return false;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->audio_next && p->ops->audio_next(p);
}

bool augma_player_router_set_video_rect(AugmaPlayerRouter *r, const AugmaVideoRectMsg *rect) {
    if (!r || !rect || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return false;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->set_video_rect && p->ops->set_video_rect(p, rect);
}

void augma_player_router_set_volume(AugmaPlayerRouter *r, uint8_t volume, bool muted, uint16_t gain_q15) {
    if (!r) return;
    r->has_volume = true;
    r->volume = volume;
    r->muted = muted;
    r->gain_q15 = gain_q15;
    for (size_t i = 0; i < r->n_routes; i++) {
        AugmaPlayerBackend *p = r->routes[i].player;
        if (r->routes[i].enabled && p && p->ops->set_volume) {
            p->ops->set_volume(p, volume, muted, gain_q15);
        }
    }
}

bool augma_player_router_attach_feed(AugmaPlayerRouter *r, int feed_fd) {
    if (!r || feed_fd < 0 || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return false;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->attach_feed && p->ops->attach_feed(p, feed_fd);
}

bool augma_player_router_detach_feed(AugmaPlayerRouter *r) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return false;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->detach_feed && p->ops->detach_feed(p);
}

AugmaStreamFormat augma_player_router_stream_format(AugmaPlayerRouter *r) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return AUGMA_FMT_UNKNOWN;
    AugmaPlayerBackend *p = r->routes[r->active_route].player;
    return p && p->ops->stream_format ? p->ops->stream_format(p) : AUGMA_FMT_UNKNOWN;
}

size_t augma_player_router_badges(AugmaPlayerRouter *r, AugmaBadge *out, size_t max) {
    if (!r || r->active_route < 0 || (size_t)r->active_route >= r->n_routes) return 0;
    AugmaPlayerRoute *rt = &r->routes[r->active_route];
    if (rt->player && rt->player->ops->badges) {
        return rt->player->ops->badges(rt->player, out, max);
    }
    return 0;
}

size_t augma_player_router_count(AugmaPlayerRouter *r) {
    return r ? r->n_routes : 0;
}

const AugmaPlayerRoute *augma_player_router_at(AugmaPlayerRouter *r, size_t i) {
    if (!r || i >= r->n_routes) return NULL;
    return &r->routes[i];
}
