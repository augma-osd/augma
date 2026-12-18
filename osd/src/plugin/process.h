#pragma once
#include "core/loop.h"
#include "core/settings.h"
#include "plugin/session.h"
#include <stdint.h>

typedef struct AugmaProcessPlugins AugmaProcessPlugins;

AugmaProcessPlugins *augma_process_plugins_new(AugmaLoop *loop, const char *state_dir, const char *locale,
                                               const AugmaPluginSessionCallbacks *callbacks);
void augma_process_plugins_free(AugmaProcessPlugins *plugins);
const AugmaSettingsProvider *augma_process_plugins_settings(AugmaProcessPlugins *plugins);
void augma_process_plugins_play(AugmaProcessPlugins *plugins, uint16_t network_id, uint16_t service_id);
void augma_process_plugins_stop(AugmaProcessPlugins *plugins);
void augma_process_plugins_set_osd_visible(AugmaProcessPlugins *plugins, bool visible);
bool augma_process_plugins_can_activate(AugmaProcessPlugins *plugins, const char *activation);
bool augma_process_plugins_needs_feed(AugmaProcessPlugins *plugins, const char *activation);
bool augma_process_plugins_open(AugmaProcessPlugins *plugins, const char *activation,
                                const AugmaPluginSession *metadata, AugmaError *err);
bool augma_process_plugins_active(AugmaProcessPlugins *plugins);
bool augma_process_plugins_key(AugmaProcessPlugins *plugins, AugmaPluginKey key);
void augma_process_plugins_close(AugmaProcessPlugins *plugins);
