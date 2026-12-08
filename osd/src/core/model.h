#pragma once
#include "backend/device/device.h"
#include "backend/player/player.h"
#include "backend/tv/tv.h"
#include "core/settings.h"
#include "core/view.h"
#include <string.h>

typedef struct AugmaModel AugmaModel;

struct AugmaModel {
    AugmaTvBackend        *tv;
    AugmaPlayerBackend    *active_player;
    AugmaDevice           *device;
    AugmaSettingsRegistry *settings;
    const char            *locale;
    AugmaColorScheme       color_scheme;
    bool                   os_telemetry;
    char                   about_player[96];

    /* Current playback & service state */
    uint64_t current_service;
    AugmaLiveState live_state;
    bool tv_loaded;
    bool tv_failed;

    /* Master audio volume & mute state */
    int32_t audio_volume; /* 0..100 */
    bool audio_muted;
    bool audio_switch_supported;

    /* Data broadcast & video geometry state */
    bool databroadcast_active;
    bool databroadcast_supported;
    AugmaVideoRectMsg video_rect;

    /* Active remote capability & label profile */
    AugmaRemoteProfile remote;

    /* Multi-route playability & logo lookup callbacks (provided by app) */
    void *route_ud;
    bool (*is_service_playable)(void *ud, const AugmaService *s);
    bool (*is_service_hidden)(void *ud, uint64_t service_id);
    size_t (*player_badges)(void *ud, AugmaBadge *out, size_t max);
    void *(*service_logo)(void *ud, const AugmaService *s);

    /* Inline settings status feedback (e.g. "✓ 設定を適用しました") */
    AugmaSettingStatus inline_status;
    AugmaSettingCategory inline_status_cat;
};

size_t augma_model_service_count(const AugmaModel *m);
const AugmaService *augma_model_service_at(const AugmaModel *m, size_t idx);
const AugmaService *augma_model_find_service(const AugmaModel *m, uint64_t id);
bool   augma_model_service_playable(const AugmaModel *m, const AugmaService *s);
bool   augma_model_service_hidden(const AugmaModel *m, uint64_t service_id);
static inline bool augma_service_is_8k(const AugmaService *s) {
    if (!s) return false;
    return strcmp(s->type, "BS8K") == 0 ||
           strstr(s->name, "8K") != NULL ||
           strstr(s->name, "８Ｋ") != NULL;
}
size_t augma_model_programs(const AugmaModel *m, uint64_t service, int64_t from_ms,
                            const AugmaProgram **out, size_t max);
size_t augma_model_collect_badges(const AugmaModel *m, const AugmaService *s,
                                  AugmaBadge *out, size_t max);
void   augma_model_collect_summary(const AugmaModel *m, char out[2][64]);
void   augma_model_format_number(const AugmaService *s, char out[8]);
void  *augma_model_service_logo(const AugmaModel *m, const AugmaService *s);
