#pragma once
#include "core/types.h"
#include <json-c/json.h>

typedef struct AugmaKeymap AugmaKeymap;

#define AUGMA_MAX_ENDPOINTS 8

typedef struct {
    char name[32];
    char url[256];
    bool tuner_enabled, decoded, stream_tlv;
    int gr, bs_cs, bs4k;
} AugmaTvEndpoint;

typedef struct {
    bool    defined;
    int32_t max_width;
    int32_t max_height;
    double  max_fps;
} AugmaDecoderCap;

typedef struct {
    AugmaDecoderCap mpeg2;
    AugmaDecoderCap h264;
    AugmaDecoderCap hevc;
} AugmaDecoderCaps;

static inline bool augma_decoder_supports_8k(const AugmaDecoderCaps *d) {
    if (!d || !d->hevc.defined) return true;
    return d->hevc.max_width >= 7680 && d->hevc.max_height >= 4320;
}

typedef struct {
    char config_path[512];
    char profile_id[64];
    char profile_display_name[64];
    char keymap[128];
    char theme[32];
    AugmaColorScheme color_scheme;
    char locale[8];
    char font_ui[256];
    char state_dir[256];
    bool startup_mode_nvram;
    AugmaDecoderCaps decoders;

    /* Wayland / OSD surface */
    char wl_socket[128];
    char osd_surface[16];
    double overscan_inset_pct;
    int32_t max_fps;

    /* TV */
    char tv_adapter[32];
    AugmaTvEndpoint endpoints[AUGMA_MAX_ENDPOINTS];
    size_t n_endpoints;
    char tv_endpoint[32];
    char tv_priority_mode[16]; /* "local" | "remote" */
    int32_t tv_priority;
    int32_t tv_max_force_priority;
    bool tv_preflight;
    bool tv_decode;
    int32_t tv_timeout_ms;
    int32_t epg_refresh_s;

    /* UI */
    int32_t splash_timeout_ms;
    int32_t banner_timeout_ms;
    int32_t zap_timeout_ms;
    int32_t direct_timeout_ms;
    int32_t alert_timeout_ms;
    int32_t volume_timeout_ms;
    int32_t repeat_hz;
    char power_action[16];
    bool autoplay;
    bool startup_standby;
    bool transitions;
    char zap_mode[16];
    bool zap_mode_explicit;
    char color_bands[4][8]; /* BLUE, RED, GREEN, YELLOW */

    /* Remote capability & label profile */
    AugmaRemoteProfile remote;

    /* Raw JSON subtrees for backends/devices/players (owned by AugmaConfig) */
    struct json_object *tv_json;
    struct json_object *players_json;        /* always a json array of route objects */
    struct json_object *databroadcast_json;  /* json object or NULL */
    struct json_object *device_modules_json; /* json array */
} AugmaConfig;

void augma_resolve_default_config_path(char *out, size_t n);
bool augma_config_load(AugmaConfig *cfg, const char *config_path, const char *force_profile);
void augma_config_free(AugmaConfig *cfg);

void augma_remote_init_defaults(AugmaRemoteProfile *r);
void augma_remote_derive_from_keymap(AugmaRemoteProfile *r, const AugmaKeymap *km);
void augma_remote_format_summary(const AugmaRemoteProfile *r, char *out, size_t n);

#define AUGMA_MAX_HIDDEN_SERVICES 256

/* Persisted state overlay (${state_dir}/state.json) */
typedef struct {
    char theme[32];
    char color_scheme[16]; /* "light" | "dark" | "" */
    int32_t banner_timeout_ms; /* -1 if unset */
    char tv_adapter[32];
    char tv_endpoint[32];
    char tv_priority_mode[16]; /* "local" | "remote" | "" */
    uint64_t last_service;
    int32_t autoplay; /* -1 if unset */
    bool startup_standby;
    char power_action[16];
    int32_t volume;            /* -1 if unset, else 0..100 */
    bool muted;
    bool caption_enabled;
    char caption_language[48];
    uint64_t hidden_services[AUGMA_MAX_HIDDEN_SERVICES];
    size_t n_hidden_services;
} AugmaPersistedState;

void augma_state_load(const char *state_dir, AugmaPersistedState *st);
bool augma_state_save(const char *state_dir, const AugmaPersistedState *st);

/* Thread-safe section helpers inside unified ${state_dir}/state.json.
 * augma_state_load_section returns an owned json_object ref (caller calls json_object_put) or NULL. */
struct json_object *augma_state_load_section(const char *state_dir, const char *key);
bool augma_state_save_section(const char *state_dir, const char *key, struct json_object *val);
