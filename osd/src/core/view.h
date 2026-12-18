#pragma once
#include "core/settings.h"
#include "core/types.h"

typedef enum {
    SCREEN_IDLE = 0,
    SCREEN_SPLASH,
    SCREEN_INFO_BANNER,
    SCREEN_CHANNEL_DRAWER,
    SCREEN_QUICK_TOOLS,
    SCREEN_SETTINGS,
    SCREEN_ABOUT,
    SCREEN_TUNER_CONFLICT,
    SCREEN_SCAN_WIZARD,
    SCREEN_OTA,
    SCREEN_NUMERIC_ZAP,
    SCREEN_STANDBY,
} AugmaScreen;

typedef enum {
    VIEW_LOADING = 0,
    VIEW_READY,
    VIEW_EMPTY,
    VIEW_FAILED,
} AugmaDataState;

typedef enum {
    LIVE_IDLE = 0,
    LIVE_TUNING,
    LIVE_PLAYING,
    LIVE_STALLED,
    LIVE_FAILED,
} AugmaLiveState;

typedef struct {
    bool valid;
    int64_t start_ms;
    int32_t duration_ms;     /* <= 1 => unknown */
    char title[160];
    char synopsis[512];
} AugmaViewProgram;

typedef struct {
    char network[8];         /* "BS4K", "BS", "CS", "GR" */
    char number_text[8];     /* "211", "011" */
    char remote_key_text[4]; /* "1".."12" or "" */
    char name[64];
    bool is_uhd;
    bool is_playing;
    bool playable;           /* false => greyed + "非対応" */
    void *logo;              /* borrowed cairo_surface_t * (read-only), or NULL */
    AugmaViewProgram now;
} AugmaViewChannel;

typedef struct {
    char label[64];
    char hint[96];
    AugmaSettingType type;
    uint32_t flags;
    bool editing;
    char value_text[96];
    int32_t value_i;
    int32_t min;
    int32_t max;
    AugmaActionState action_state;
    int32_t progress_pct;
    AugmaBadgeStyle style;
} AugmaViewSettingRow;

typedef struct {
    AugmaScreen screen;
    AugmaColorScheme color_scheme;
    float transition_t;      /* 0.0..1.0 cubic ease-out over 160 ms; 1.0 when settled */
    uint32_t serial;
    int64_t wall_ms;
    int64_t screen_enter_ms;

    /* now playing — banner + drawer header */
    AugmaViewChannel current;
    AugmaLiveState live;
    AugmaDataState epg;
    AugmaViewProgram now;
    AugmaViewProgram next;
    AugmaBadge badges[AUGMA_MAX_BADGES];
    size_t n_badges;
    char summary[2][64];

    struct {
        char tabs[6][8];
        size_t n_tabs;
        size_t active_tab;
        AugmaViewChannel rows[9];
        size_t n_rows;
        size_t focus_row;
        size_t first_index;
        size_t total;
        AugmaDataState list;
        char insp_pills[3][16];
        void *insp_logo;         /* borrowed cairo_surface_t *, or NULL */
        AugmaDataState insp;
        AugmaViewProgram insp_now;
        AugmaViewProgram insp_next;
        AugmaViewProgram insp_later;
    } drawer;

    struct {
        struct {
            char title[32];
            char subtitle[48];
            AugmaSettingCategory icon;
        } cats[AUGMA_CAT__COUNT];
        size_t n_cats;
        size_t active_cat;
        bool rail_focused;
        bool logout_focused;
        bool about_card_open;
        bool sources_open;
        int local_editor;
        AugmaViewSettingRow rows[7];
        size_t n_rows;
        size_t focus_row;
        size_t first_index;
        size_t total;
        AugmaSettingStatus status;
        char footer_hint[128];
        bool text_editing;
        char text_value[256];
        size_t text_key;
        bool text_qwerty;
        bool qr_active;
        char qr_title[64];
        char qr_text[256];
    } settings;

    struct {
        AugmaActionState state;
        bool ready;
        char error_code[40];
        char message[256];
    } ota;

    struct {
        AugmaViewSettingRow rows[5];
        size_t n_rows;
        size_t focus_row;
    } tools;

    struct {
        bool direct_mode;        /* true = 3桁入力, false = 12-key mode */
        char band[8];            /* band the digits resolve in, e.g. "BS4K" */
        char digits[4];
        size_t n_digits;
        char match_text[64];
        bool matched;
        void *logo;              /* borrowed cairo_surface_t *, or NULL */
        int64_t deadline_ms;
        int32_t timeout_ms;
    } zap;

    struct {
        bool visible;
        bool is_error;
        AugmaError err;
        int64_t deadline_ms;
    } alert;

    struct {
        bool visible;
        int32_t level;       /* 0..100 */
        bool muted;
        int64_t deadline_ms;
    } volume;

    struct {
        bool easter_egg_unlocked;
        char version[32];
        char profile[96];
        char renderer[96];
        char tuner[96];
        char player[96];
        char cas[96];
        char net_mem[96];
        char remote[96];
    } about;

    struct {
        bool active;
        uint64_t target_service;
        AugmaViewChannel target;
        char holder_tuner[48];
        char holder_channel_type[8];
        char holder_service_text[64];
        char holder_agents[96];
        int32_t holder_max_priority;
        uint64_t holder_service;
        void *holder_logo;
        int32_t force_priority;
        bool force_allowed;
        size_t focus_row;        /* 0..n_options-1 */
    } conflict;

    struct {
        bool active;
        size_t tab;              /* 0: tuner, 1: scan, 2: hdmi, 3: welcome */
        bool scanning;
        bool syncing;
        bool completed;
        bool has_error;
        bool can_scan;
        bool has_next_band;
        char tuner_summary[256];
        char band[16];
        char band_summary[64];
        char next_band[16];
        char error_msg[128];
        int32_t progress_pct;
        int32_t eta_s;
        int32_t locked_count;
        int32_t added_count;
        char current_ch[48];
        struct {
            uint64_t service_id;
            char ch_label[16];
            char freq_label[24];
            char name[64];
            char status[24];
            bool is_new;
            bool hidden;
        } items[12];
        size_t n_items;
        size_t total_items;
        size_t scroll_offset;
        size_t ch_cursor;
        struct {
            char name[64];
            char model[64];
            char device[48];
            char types[32];
            int adapter_idx;
            bool enabled;
            bool online;
            bool pinned;
        } tuners[8];
        size_t n_tuners;
        size_t tuner_cursor;
        struct {
            char id[64];
            char label[64];
            char value[48];
            char hint[96];
            bool editable;
        } hdmi_items[8];
        size_t n_hdmi_items;
        size_t hdmi_cursor;
        char welcome_tuner[128];
        char welcome_ch[128];
        char welcome_hdmi[128];
        bool nav_focused;
        size_t focus_row;        /* bottom buttons */
        bool action_open;
        size_t action_cursor;
        char action_title[96];
        struct {
            char label[64];
            char badge[24];
            bool active;
            bool danger;
            bool disabled;
        } actions[8];
        size_t n_actions;
    } scan_wizard;

    bool os_telemetry;
    uint16_t insp_service_id;
    bool databroadcast_active;
    bool databroadcast_supported;
    AugmaVideoRectMsg video_rect;
    AugmaRemoteProfile remote;
} AugmaView;

static inline const char *augma_osk_keys(bool qwerty) {
    return qwerty ? "1234567890qwertyuiopasdfghjkl-zxcvbnm._~:/?&=%+@#"
                  : "abcdefghijklmnopqrstuvwxyz0123456789-._~:/?&=%+@#";
}
