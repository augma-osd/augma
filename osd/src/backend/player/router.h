#pragma once
#include "backend/player/player.h"
#include "backend/tv/tv.h"

struct json_object;

typedef struct {
    char name[32];
    char types[8][8];
    size_t n_types;
    uint32_t formats;
    bool enabled;
    AugmaPlayerBackend *player;
} AugmaPlayerRoute;

typedef struct AugmaPlayerRouter AugmaPlayerRouter;

AugmaPlayerRouter *augma_player_router_create(AugmaHost *h, struct json_object *players_or_player,
                                              AugmaError *err);
void   augma_player_router_destroy(AugmaPlayerRouter *r);

int    augma_player_router_resolve(AugmaPlayerRouter *r, AugmaTvBackend *tv, const AugmaService *s,
                                   const AugmaTuneOptions *opt, AugmaStreamRequest *req, AugmaError *err);
void   augma_player_router_play(AugmaPlayerRouter *r, AugmaTvBackend *tv, const AugmaService *s,
                                const AugmaTuneOptions *opt);
void   augma_player_router_stop(AugmaPlayerRouter *r, AugmaPlayerDoneCb cb, void *ud);
void   augma_player_router_status(AugmaPlayerRouter *r, AugmaPlayerStatus *out);
uint32_t augma_player_router_caps(AugmaPlayerRouter *r);
bool   augma_player_router_clock(AugmaPlayerRouter *r, int64_t *pts_us);
bool   augma_player_router_audio_next(AugmaPlayerRouter *r);
bool   augma_player_router_set_video_rect(AugmaPlayerRouter *r, const AugmaVideoRectMsg *rect);
void   augma_player_router_set_volume(AugmaPlayerRouter *r, uint8_t volume, bool muted, uint16_t gain_q15);
bool   augma_player_router_attach_feed(AugmaPlayerRouter *r, int feed_fd);
bool   augma_player_router_detach_feed(AugmaPlayerRouter *r);
AugmaStreamFormat augma_player_router_stream_format(AugmaPlayerRouter *r);
size_t augma_player_router_badges(AugmaPlayerRouter *r, AugmaBadge *out, size_t max);
size_t augma_player_router_count(AugmaPlayerRouter *r);
const AugmaPlayerRoute *augma_player_router_at(AugmaPlayerRouter *r, size_t i);
