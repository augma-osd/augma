#pragma once
#include "core/host.h"
#include "core/settings.h"

struct json_object;

typedef struct {
    uint64_t id;             /* Mirakurun/mirakc Service.id */
    uint16_t network_id;
    uint16_t service_id;
    uint32_t stream_id;      /* 0 if unknown */
    char type[8];            /* "GR", "GR-ALT", "BS", "CS", "SKY", "BS4K", ... */
    char channel[16];        /* physical channel, e.g. "BS15_0", "27" */
    char name[64];
    uint16_t number;         /* display/zap number */
    uint8_t  remote_key;     /* remoteControlKeyId, 0 = none */
    uint8_t  service_type;   /* ARIB service_type: 0x01 TV, 0xAD UHD TV */
    AugmaStreamFormat native_format;
    bool sole_channel_service;
    bool has_logo;
} AugmaService;

typedef struct {
    uint64_t id;
    uint64_t service;
    uint32_t event_id;
    int64_t  start_ms;
    int32_t  duration_ms;    /* <= 1 => unknown */
    char title[160];
    char synopsis[512];
    char video[24];          /* "2160p HEVC" or "" */
    char transfer[16];       /* "bt2100-hlg" or "" */
    bool is_free;
} AugmaProgram;

typedef struct {
    char url[384];
    char headers[4][96];
    size_t n_headers;
    AugmaStreamFormat format;
    char expect_content_type[48];
    char channel_spec[64];
} AugmaStreamRequest;

enum {
    AUGMA_TV_CAP_EPG           = 1u << 0,
    AUGMA_TV_CAP_LOGO          = 1u << 1,
    AUGMA_TV_CAP_FORMAT_SELECT = 1u << 2,
    AUGMA_TV_CAP_SCAN          = 1u << 3,
    AUGMA_TV_CAP_RESTART       = 1u << 4,
    AUGMA_TV_CAP_TUNERS        = 1u << 5,
};

typedef struct {
    int32_t priority;
    bool has_priority;
} AugmaTuneOptions;

typedef struct {
    char tuner_name[48];
    char channel_type[8];
    char channel[16];
    uint64_t service;            /* AugmaService.id that holder is watching (0 if unknown) */
    char service_text[64];       /* "BS4K 101 NHK BSプレミアム4K" or "BS15_0" */
    char agents[96];             /* "EPGStation, KonomiTV" (users[].agent, ours excluded) */
    int32_t max_priority;        /* device.getPriority() among external users */
} AugmaTunerHolder;

typedef struct {
    bool conflict;               /* false -> tune normally */
    AugmaTunerHolder holders[4];
    size_t n_holders;
    int32_t force_priority;      /* min(min holder priority + 1, max_force_priority) */
    bool force_allowed;          /* false if every holder priority >= max_force_priority */
} AugmaTunePreflight;

typedef void (*AugmaTvDoneCb)(void *ud, bool ok, const AugmaError *err);
typedef void (*AugmaTvPreflightCb)(void *ud, const AugmaTunePreflight *pf, const AugmaError *err);
typedef struct AugmaTvBackend { const struct AugmaTvBackendOps *ops; } AugmaTvBackend;

typedef struct AugmaTvBackendOps {
    const char *name;
    AugmaTvBackend *(*create)(AugmaHost *h, struct json_object *cfg, AugmaError *err);
    void (*destroy)(AugmaTvBackend *b);
    uint32_t (*caps)(AugmaTvBackend *b);
    void (*refresh)(AugmaTvBackend *b, AugmaTvDoneCb cb, void *ud);
    size_t (*service_count)(AugmaTvBackend *b);
    const AugmaService *(*service_at)(AugmaTvBackend *b, size_t i);
    void (*fetch_programs)(AugmaTvBackend *b, uint64_t service, AugmaTvDoneCb cb, void *ud);
    void (*fetch_program_window)(AugmaTvBackend *b, const uint64_t *services, size_t count);
    size_t (*programs)(AugmaTvBackend *b, uint64_t service, int64_t from_ms,
                       const AugmaProgram **out, size_t max);
    bool (*stream_request)(AugmaTvBackend *b, const AugmaService *s, uint32_t accepted_formats,
                           const AugmaTuneOptions *opt, AugmaStreamRequest *out, AugmaError *err);
    void (*preflight)(AugmaTvBackend *b, const AugmaService *s, AugmaTvPreflightCb cb, void *ud);
    void (*set_priority)(AugmaTvBackend *b, int32_t priority);
    const AugmaSettingsProvider *(*settings)(AugmaTvBackend *b);
    size_t (*badges)(AugmaTvBackend *b, const AugmaService *s, AugmaBadge *out, size_t max);
    size_t (*summary)(AugmaTvBackend *b, char out[][64], size_t max);
    bool (*logo_url)(AugmaTvBackend *b, const AugmaService *s, char *out, size_t n);
    bool (*scan_info)(AugmaTvBackend *b, char *ch, size_t ch_sz, int *pct, int *eta_s);
} AugmaTvBackendOps;

extern const AugmaTvBackendOps augma_tv_mock;
#ifdef AUGMA_HAVE_CURL
extern const AugmaTvBackendOps augma_tv_mirakurun;
#endif

/* Helpers for deterministic preview screenshots 06 / 13 */
void augma_tv_mock_freeze_scan(AugmaTvBackend *b, const char *band,
                               const char *current_ch, int progress_pct, int new_count);
void augma_tv_mock_set_tuner_busy(AugmaTvBackend *b, bool busy);
