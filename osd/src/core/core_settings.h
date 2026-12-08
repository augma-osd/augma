#pragma once
#include "core/config.h"
#include "core/settings.h"

typedef struct AugmaCoreSettings AugmaCoreSettings;

typedef struct {
    void *ud;
    void (*on_theme_changed)(void *ud, const char *theme_name);
    void (*on_color_scheme_changed)(void *ud, AugmaColorScheme scheme);
    void (*on_banner_timeout_changed)(void *ud, int32_t timeout_ms);
    void (*on_startup_changed)(void *ud, bool autoplay, bool standby);
    bool (*on_startup_mode_changed)(void *ud, bool standby);
    void (*on_tv_changed)(void *ud, const char *adapter, const char *endpoint);
    void (*on_tv_priority_mode_changed)(void *ud, const char *mode);
    bool (*on_endpoints_changed)(void *ud, const AugmaTvEndpoint *items, size_t count, const char *selected);
    void (*on_os_telemetry_changed)(void *ud, bool enabled);
    void (*on_open_about)(void *ud);
    void (*on_volume_changed)(void *ud, int32_t volume);
    void (*on_mute_changed)(void *ud, bool muted);
    void (*on_audio_next)(void *ud);
    bool (*on_open_databroadcast)(void *ud);
    bool (*on_factory_reset)(void *ud, char *error, size_t error_size);
    bool factory_reset_available;
    bool (*on_local_config_upsert)(void *ud, const char *kind, const char *name,
                                   const char *value, const char *types,
                                   char *error, size_t error_size);
    size_t (*get_hidden_count)(void *ud);
    void (*on_unhide_all_channels)(void *ud);
} AugmaCoreSettingsCallbacks;

AugmaCoreSettings *augma_core_settings_new(const AugmaConfig *cfg,
                                           const AugmaCoreSettingsCallbacks *cbs);
void augma_core_settings_free(AugmaCoreSettings *cs);
void augma_core_settings_sources(AugmaCoreSettings *cs, const AugmaConfig *cfg);
void augma_core_settings_set_renderer_info(AugmaCoreSettings *cs, const char *info);
void augma_core_settings_set_audio(AugmaCoreSettings *cs, int32_t volume, bool muted);
void augma_core_settings_set_remote(AugmaCoreSettings *cs, const AugmaRemoteProfile *remote,
                                    bool databroadcast_supported);
const AugmaSettingsProvider *augma_core_settings_provider(AugmaCoreSettings *cs);
