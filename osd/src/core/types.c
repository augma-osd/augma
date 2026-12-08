#include "core/types.h"
#include <string.h>

static const char *const ACTION_NAMES[ACT__COUNT] = {
    [ACT_NONE]         = "NONE",
    [ACT_UP]           = "UP",
    [ACT_DOWN]         = "DOWN",
    [ACT_LEFT]         = "LEFT",
    [ACT_RIGHT]        = "RIGHT",
    [ACT_OK]           = "OK",
    [ACT_BACK]         = "BACK",
    [ACT_MENU]         = "MENU",
    [ACT_EPG]          = "EPG",
    [ACT_INFO]         = "INFO",
    [ACT_CH_UP]        = "CH_UP",
    [ACT_CH_DOWN]      = "CH_DOWN",
    [ACT_DIGIT_0]      = "DIGIT_0",
    [ACT_DIGIT_1]      = "DIGIT_1",
    [ACT_DIGIT_2]      = "DIGIT_2",
    [ACT_DIGIT_3]      = "DIGIT_3",
    [ACT_DIGIT_4]      = "DIGIT_4",
    [ACT_DIGIT_5]      = "DIGIT_5",
    [ACT_DIGIT_6]      = "DIGIT_6",
    [ACT_DIGIT_7]      = "DIGIT_7",
    [ACT_DIGIT_8]      = "DIGIT_8",
    [ACT_DIGIT_9]      = "DIGIT_9",
    [ACT_DIGIT_11]     = "DIGIT_11",
    [ACT_DIGIT_12]     = "DIGIT_12",
    [ACT_DIRECT_INPUT] = "DIRECT_INPUT",
    [ACT_BAND_GR]      = "BAND_GR",
    [ACT_BAND_BS]      = "BAND_BS",
    [ACT_BAND_CS]      = "BAND_CS",
    [ACT_BAND_BS4K]    = "BAND_BS4K",
    [ACT_BAND_NEXT]    = "BAND_NEXT",
    [ACT_EXIT]         = "EXIT",
    [ACT_TOOLS]        = "TOOLS",
    [ACT_DISPLAY]      = "DISPLAY",
    [ACT_MUTE]         = "MUTE",
    [ACT_VOL_UP]       = "VOL_UP",
    [ACT_VOL_DOWN]     = "VOL_DOWN",
    [ACT_DATA]         = "DATA",
    [ACT_OUTPUT_RESET] = "OUTPUT_RESET",
    [ACT_POWER]        = "POWER",
    [ACT_STANDBY]      = "STANDBY",
    [ACT_PLAY_PAUSE]   = "PLAY_PAUSE",
    [ACT_STOP]         = "STOP",
    [ACT_AUDIO_TRACK]  = "AUDIO_TRACK",
    [ACT_SUBTITLE]     = "SUBTITLE",
    [ACT_COLOR_BLUE]   = "COLOR_BLUE",
    [ACT_COLOR_RED]    = "COLOR_RED",
    [ACT_COLOR_GREEN]  = "COLOR_GREEN",
    [ACT_COLOR_YELLOW] = "COLOR_YELLOW",
};

const char *augma_action_name(AugmaAction a) {
    if (a < 0 || a >= ACT__COUNT || !ACTION_NAMES[a]) return "NONE";
    return ACTION_NAMES[a];
}

AugmaAction augma_action_from_name(const char *name) {
    if (!name || !name[0]) return ACT_NONE;
    for (int i = 0; i < ACT__COUNT; i++) {
        if (ACTION_NAMES[i] && strcmp(ACTION_NAMES[i], name) == 0) {
            return (AugmaAction)i;
        }
    }
    return ACT_NONE;
}

size_t augma_strlcpy(char *dst, const char *src, size_t n) {
    if (!src) src = "";
    size_t len = strlen(src);
    if (n == 0) return len;
    size_t copy = len < (n - 1) ? len : (n - 1);
    if (copy > 0) memcpy(dst, src, copy);
    dst[copy] = '\0';
    return len;
}
