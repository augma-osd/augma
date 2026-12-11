#pragma once
#include <augma/protocol/player_ctl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUGMA_LOGICAL_W 1920
#define AUGMA_LOGICAL_H 1080
#define AUGMA_MAX_BADGES 8

typedef struct {
    int32_t x, y, w, h;
} AugmaRect;

typedef enum {
    ACT_NONE = 0,
    ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_OK, ACT_BACK,
    ACT_MENU, ACT_EPG, ACT_INFO, ACT_CH_UP, ACT_CH_DOWN,
    ACT_DIGIT_0, ACT_DIGIT_1, ACT_DIGIT_2, ACT_DIGIT_3, ACT_DIGIT_4,
    ACT_DIGIT_5, ACT_DIGIT_6, ACT_DIGIT_7, ACT_DIGIT_8, ACT_DIGIT_9,
    ACT_DIGIT_11, ACT_DIGIT_12,
    ACT_DIRECT_INPUT,
    ACT_BAND_GR, ACT_BAND_BS, ACT_BAND_CS, ACT_BAND_BS4K, ACT_BAND_NEXT,
    ACT_EXIT, ACT_TOOLS, ACT_DISPLAY, ACT_MUTE, ACT_VOL_UP, ACT_VOL_DOWN, ACT_DATA, ACT_OUTPUT_RESET,
    ACT_POWER, ACT_STANDBY, ACT_PLAY_PAUSE, ACT_STOP, ACT_AUDIO_TRACK, ACT_SUBTITLE,
    ACT_COLOR_BLUE, ACT_COLOR_RED, ACT_COLOR_GREEN, ACT_COLOR_YELLOW,
    ACT__COUNT
} AugmaAction;

const char *augma_action_name(AugmaAction a);
AugmaAction augma_action_from_name(const char *name);

/* Alias AugmaStreamFormat enumerators to canonical augma-protocol values (0, 1, 2). */
#define AUGMA_FMT_UNKNOWN AUGMA_STREAM_FMT_UNKNOWN
#define AUGMA_FMT_TS      AUGMA_STREAM_FMT_TS
#define AUGMA_FMT_TLV     AUGMA_STREAM_FMT_TLV

typedef enum {
    AUGMA_SCHEME_LIGHT = 0,
    AUGMA_SCHEME_DARK = 1,
} AugmaColorScheme;

typedef enum {
    AUGMA_BADGE_NEUTRAL = 0,
    AUGMA_BADGE_ACCENT,
    AUGMA_BADGE_OK,
    AUGMA_BADGE_WARN,
    AUGMA_BADGE_ERR,
} AugmaBadgeStyle;

typedef struct {
    char label[24];
    AugmaBadgeStyle style;
} AugmaBadge;

/* Remote / input capability profile (auto-derived from keymap + profile.remote overrides). */
typedef enum {
    AUGMA_NUMPAD_NONE     = 0,
    AUGMA_NUMPAD_DIGITS10 = 1, /* 0..9 only */
    AUGMA_NUMPAD_JP12     = 2, /* 1..9, 10/0, 11, 12 */
} AugmaNumpadKind;

typedef enum {
    AUGMA_RCAP_POWER        = 1u << 0,
    AUGMA_RCAP_INFO         = 1u << 1,
    AUGMA_RCAP_DISPLAY      = 1u << 2,
    AUGMA_RCAP_OUTPUT_RESET = 1u << 3,
    AUGMA_RCAP_SUBTITLE     = 1u << 4,
    AUGMA_RCAP_DIRECT_INPUT = 1u << 5,
    AUGMA_RCAP_DIGITS_10    = 1u << 6,
    AUGMA_RCAP_DIGITS_12    = 1u << 7,
    AUGMA_RCAP_AUDIO_TRACK  = 1u << 8,
    AUGMA_RCAP_MUTE         = 1u << 9,
    AUGMA_RCAP_VOLUME       = 1u << 10,
    AUGMA_RCAP_CH_STEP      = 1u << 11,
    AUGMA_RCAP_BAND_KEYS    = 1u << 12,
    AUGMA_RCAP_DATA         = 1u << 13,
    AUGMA_RCAP_EPG          = 1u << 14,
    AUGMA_RCAP_MENU         = 1u << 15,
    AUGMA_RCAP_TOOLS        = 1u << 16,
    AUGMA_RCAP_EXIT         = 1u << 17,
    AUGMA_RCAP_COLOR_KEYS   = 1u << 18,
    AUGMA_RCAP_TRANSPORT    = 1u << 19,
} AugmaRemoteCaps;

typedef struct {
    char ok[16];
    char back[16];
    char exit[16];
    char menu[16];
    char tools[16];
    char epg[16];
    char info[16];
    char display[16];
    char ch_step[16];
    char data[16];
    char direct_input[16];
    char subtitle[16];
    char audio_track[16];
    char output_reset[24];
    char band[16];
    char colors[16];
} AugmaRemoteLabels;

typedef struct {
    char id[32];
    char name[64];
    AugmaNumpadKind numpad;
    bool numpad_explicit;
    uint32_t caps;
    bool caps_explicit;
    AugmaRemoteLabels labels;
} AugmaRemoteProfile;

/* Stable error codes (strings shown verbatim in the alert pill, never renumbered). */
#define AUGMA_ERR_TUNER_UNREACHABLE      "ERR_TUNER_UNREACHABLE"
#define AUGMA_ERR_TUNER_HTTP             "ERR_TUNER_HTTP"
#define AUGMA_ERR_NO_TUNER_AVAILABLE     "ERR_NO_TUNER_AVAILABLE"
#define AUGMA_ERR_NO_SIGNAL              "ERR_NO_SIGNAL"
#define AUGMA_ERR_SCRAMBLED              "ERR_SCRAMBLED"
#define AUGMA_ERR_STREAM_OPEN            "ERR_STREAM_OPEN"
#define AUGMA_ERR_STREAM_EOF             "ERR_STREAM_EOF"
#define AUGMA_ERR_TUNER_PREEMPTED        "ERR_TUNER_PREEMPTED"
#define AUGMA_ERR_STREAM_FORMAT          "ERR_STREAM_FORMAT_UNSUPPORTED"
#define AUGMA_ERR_CH_NOT_FOUND           "ERR_CH_NOT_FOUND"
#define AUGMA_ERR_PLAYER_EXIT            "ERR_PLAYER_EXIT"
#define AUGMA_ERR_DEVICE_APPLY           "ERR_DEVICE_APPLY"
#define AUGMA_ERR_CAS_OFFLINE            "ERR_CAS_OFFLINE"
#define AUGMA_ERR_SCAN_FAILED            "ERR_SCAN_FAILED"
#define AUGMA_ERR_CONFIG                 "ERR_CONFIG"
#define AUGMA_ERR_DBCAST_UNAVAILABLE     "ERR_DBCAST_UNAVAILABLE"
#define AUGMA_ERR_DBCAST_PLUGIN_MISSING  "ERR_DBCAST_PLUGIN_MISSING"
#define AUGMA_ERR_DBCAST_FEED_UNSUPPORTED "ERR_DBCAST_FEED_UNSUPPORTED"
#define AUGMA_ERR_PLUGIN_UNAVAILABLE     "ERR_PLUGIN_UNAVAILABLE"
#define AUGMA_ERR_DBCAST_CLOSED          "ERR_DBCAST_CLOSED"

typedef struct {
    char code[40];     /* one of AUGMA_ERR_* */
    char what[96];     /* short title (filled by core/errors.c from code) */
    char why[256];     /* plain-language cause (template from code + detail) */
    char next[192];    /* what the user can do (filled by core/errors.c) */
    char detail[160];  /* backend-supplied specifics: URL, HTTP status, exit code */
} AugmaError;

void augma_error_set(AugmaError *e, const char *code, const char *detail_fmt, ...)
    __attribute__((format(printf, 3, 4)));
void augma_error_set_locale(const char *locale);

size_t augma_strlcpy(char *dst, const char *src, size_t n);
