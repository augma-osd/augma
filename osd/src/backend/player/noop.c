#include "backend/player/player.h"
#include "core/loop.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    AugmaPlayerBackend base;
    AugmaHost *host;
    AugmaPlayerStatus st;
    AugmaStreamFormat fmt;
} NoopPlayer;

static AugmaPlayerBackend *noop_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)cfg;
    (void)err;
    NoopPlayer *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->base.ops = &augma_player_noop;
    p->host = h;
    p->st.state = AUGMA_PLAYER_IDLE;
    p->fmt = AUGMA_FMT_UNKNOWN;
    return &p->base;
}

static void noop_destroy(AugmaPlayerBackend *p) {
    free(p);
}

static uint32_t noop_formats(AugmaPlayerBackend *p) {
    (void)p;
    return AUGMA_FMT_TS | AUGMA_FMT_TLV;
}

static uint32_t noop_caps(AugmaPlayerBackend *p) {
    (void)p;
    return 0;
}

static void noop_play(AugmaPlayerBackend *p, const AugmaService *s, const AugmaStreamRequest *req) {
    NoopPlayer *np = (NoopPlayer *)p;
    np->st.state = AUGMA_PLAYER_PLAYING;
    np->st.service = s ? s->id : 0;
    np->st.since_ms = (int64_t)augma_monotonic_ms();
    np->fmt = req ? req->format : AUGMA_FMT_UNKNOWN;
    if (np->host && np->host->emit) {
        np->host->emit(np->host, AUGMA_EV_PLAYER_STATE, &np->st);
    }
}

static void noop_stop(AugmaPlayerBackend *p, AugmaPlayerDoneCb cb, void *ud) {
    NoopPlayer *np = (NoopPlayer *)p;
    np->st.state = AUGMA_PLAYER_IDLE;
    np->st.service = 0;
    np->fmt = AUGMA_FMT_UNKNOWN;
    if (np->host && np->host->emit) {
        np->host->emit(np->host, AUGMA_EV_PLAYER_STATE, &np->st);
    }
    if (cb) cb(ud);
}

static void noop_status(AugmaPlayerBackend *p, AugmaPlayerStatus *out) {
    NoopPlayer *np = (NoopPlayer *)p;
    if (out) *out = np->st;
}

static AugmaStreamFormat noop_stream_format(AugmaPlayerBackend *p) {
    return ((NoopPlayer *)p)->fmt;
}

const AugmaPlayerBackendOps augma_player_noop = {
    .name = "noop",
    .create = noop_create,
    .destroy = noop_destroy,
    .accepted_formats = noop_formats,
    .caps = noop_caps,
    .play = noop_play,
    .stop = noop_stop,
    .status = noop_status,
    .stream_format = noop_stream_format,
};
