#pragma once
#include "core/loop.h"
#include "core/types.h"
#include "core/worker.h"

typedef enum {
    AUGMA_EV_CHANNELS_CHANGED = 0,
    AUGMA_EV_PROGRAMS_CHANGED,
    AUGMA_EV_SETTINGS_CHANGED,
    AUGMA_EV_STATUS_CHANGED,
    AUGMA_EV_PLAYER_STATE,
    AUGMA_EV_AUDIO_TRACK,
    AUGMA_EV_AUDIO_MONO,
    AUGMA_EV_ERROR,
    AUGMA_EV_RECEIVER_VOLUME,
    AUGMA_EV_DEVICE_WARNING,
    AUGMA_EV_OTA_AVAILABLE,
} AugmaEventType;

typedef struct AugmaHost AugmaHost;
struct AugmaStreamTap;
struct AugmaHost {
    AugmaLoop   *loop;
    AugmaWorker *worker;
    AugmaWorker *window_worker;
    const char  *state_dir;
    const char  *locale;
    bool startup_standby;
    bool root_overlayfs;
    void (*emit)(AugmaHost *h, AugmaEventType ev, const void *payload);
    void *app;
    const struct AugmaStreamTap *stream_taps;
    size_t n_stream_taps;
    size_t (*prepare_stream)(AugmaHost *h, uint16_t service_id,
                             struct AugmaStreamTap *taps, size_t capacity);
    void (*begin_media_events)(AugmaHost *h, uint16_t service_id);
    void (*media_event)(AugmaHost *h, uint32_t type, const void *payload, size_t size);
};
