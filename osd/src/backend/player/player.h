#pragma once
#include "backend/tv/tv.h"
#include "core/host.h"
#include "core/settings.h"
#include <augma/protocol/ctl.h>
#include <augma/protocol/player_ctl.h>

struct json_object;

typedef enum {
    AUGMA_PLAYER_IDLE = 0,
    AUGMA_PLAYER_STARTING,
    AUGMA_PLAYER_PLAYING,
    AUGMA_PLAYER_STALLED,
    AUGMA_PLAYER_STOPPING,
    AUGMA_PLAYER_FAILED,
} AugmaPlayerState;

typedef struct {
    AugmaPlayerState state;
    uint64_t service;
    int64_t since_ms;
    uint64_t bytes_in;
    AugmaError error;
} AugmaPlayerStatus;

typedef void (*AugmaPlayerDoneCb)(void *ud);
typedef struct { unsigned int index, count; } AugmaAudioTrackStatus;
typedef struct AugmaPlayerBackend { const struct AugmaPlayerBackendOps *ops; } AugmaPlayerBackend;

typedef struct AugmaPlayerBackendOps {
    const char *name;
    AugmaPlayerBackend *(*create)(AugmaHost *h, struct json_object *cfg, AugmaError *err);
    void (*destroy)(AugmaPlayerBackend *p);
    uint32_t (*accepted_formats)(AugmaPlayerBackend *p);
    uint32_t (*caps)(AugmaPlayerBackend *p);
    void (*play)(AugmaPlayerBackend *p, const AugmaService *s, const AugmaStreamRequest *req);
    void (*stop)(AugmaPlayerBackend *p, AugmaPlayerDoneCb cb, void *ud);
    void (*status)(AugmaPlayerBackend *p, AugmaPlayerStatus *out);
    bool (*clock)(AugmaPlayerBackend *p, int64_t *pts_us);
    bool (*audio_next)(AugmaPlayerBackend *p);
    bool (*set_video_rect)(AugmaPlayerBackend *p, const AugmaVideoRectMsg *rect);
    bool (*set_volume)(AugmaPlayerBackend *p, uint8_t volume, bool muted, uint16_t gain_q15);
    bool (*attach_feed)(AugmaPlayerBackend *p, int feed_fd);
    bool (*detach_feed)(AugmaPlayerBackend *p);
    AugmaStreamFormat (*stream_format)(AugmaPlayerBackend *p);
    const AugmaSettingsProvider *(*settings)(AugmaPlayerBackend *p);
    size_t (*badges)(AugmaPlayerBackend *p, AugmaBadge *out, size_t max);
} AugmaPlayerBackendOps;

typedef struct {
    void *ud;
    void (*expand)(void *ud, const char *var, char *out, size_t n);
    const AugmaSettingsProvider *settings;
    size_t (*badges)(void *ud, AugmaStreamFormat fmt, AugmaBadge *out, size_t max);
} AugmaExecHooks;

AugmaPlayerBackend *augma_exec_player_create(AugmaHost *h, struct json_object *cfg,
                                             const AugmaExecHooks *hooks, AugmaError *err);

extern const AugmaPlayerBackendOps augma_player_noop;
#ifdef AUGMA_HAVE_EXEC_PLAYER
extern const AugmaPlayerBackendOps augma_player_exec;
#endif
