#pragma once
#include "core/loop.h"
#include "core/types.h"
#include <augma/protocol/plugin_ctl.h>

typedef struct AugmaPluginSessionHost AugmaPluginSessionHost;
enum { AUGMA_PLUGIN_FEED = 1u, AUGMA_PLUGIN_KEYS = 2u, AUGMA_PLUGIN_VIDEO = 4u };

typedef struct {
    void *ud;
    void (*on_ready)(void *ud);
    void (*on_video_rect)(void *ud, const AugmaVideoRectMsg *rect);
    void (*on_caption_subscription)(void *ud, bool subscribed);
    void (*on_exited)(void *ud, AugmaPluginExitReason reason, bool unexpected);
    bool (*attach_feed)(void *ud, int fd);
    void (*detach_feed)(void *ud);
} AugmaPluginSessionCallbacks;

AugmaPluginSessionHost *augma_plugin_session_new(AugmaLoop *loop, const char *executable, const char *locale,
                                                  unsigned capabilities, int cpu_quota_percent, int cpu_core,
                                                  const AugmaPluginSessionCallbacks *callbacks);
bool augma_plugin_session_active(AugmaPluginSessionHost *session);
bool augma_plugin_session_open(AugmaPluginSessionHost *session, const AugmaPluginSession *metadata,
                               AugmaError *err);
bool augma_plugin_session_key(AugmaPluginSessionHost *session, AugmaPluginKey key);
void augma_plugin_session_close(AugmaPluginSessionHost *session);
void augma_plugin_session_free(AugmaPluginSessionHost *session);
bool augma_action_to_plugin_key(AugmaAction action, AugmaPluginKey *key);
