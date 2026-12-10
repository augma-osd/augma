#pragma once
#include "core/loop.h"
#include "core/settings.h"
#include <stdint.h>

typedef struct AugmaProcessPlugins AugmaProcessPlugins;

AugmaProcessPlugins *augma_process_plugins_new(AugmaLoop *loop, const char *state_dir);
void augma_process_plugins_free(AugmaProcessPlugins *plugins);
const AugmaSettingsProvider *augma_process_plugins_settings(AugmaProcessPlugins *plugins);
void augma_process_plugins_play(AugmaProcessPlugins *plugins, uint16_t network_id, uint16_t service_id);
void augma_process_plugins_stop(AugmaProcessPlugins *plugins);
