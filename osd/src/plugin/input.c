#include "plugin/session.h"

bool augma_action_to_plugin_key(AugmaAction a, AugmaPluginKey *out) {
    AugmaPluginKey k;
    switch (a) {
    case ACT_UP:           k = AUGMA_PLUGIN_KEY_UP;     break;
    case ACT_DOWN:         k = AUGMA_PLUGIN_KEY_DOWN;   break;
    case ACT_LEFT:         k = AUGMA_PLUGIN_KEY_LEFT;   break;
    case ACT_RIGHT:        k = AUGMA_PLUGIN_KEY_RIGHT;  break;
    case ACT_OK:           k = AUGMA_PLUGIN_KEY_ENTER;  break;
    case ACT_BACK:         k = AUGMA_PLUGIN_KEY_BACK;   break;
    case ACT_DATA:         k = AUGMA_PLUGIN_KEY_DATA;   break;
    case ACT_COLOR_BLUE:   k = AUGMA_PLUGIN_KEY_BLUE;   break;
    case ACT_COLOR_RED:    k = AUGMA_PLUGIN_KEY_RED;    break;
    case ACT_COLOR_GREEN:  k = AUGMA_PLUGIN_KEY_GREEN;  break;
    case ACT_COLOR_YELLOW: k = AUGMA_PLUGIN_KEY_YELLOW; break;
    case ACT_DIGIT_0:      k = AUGMA_PLUGIN_KEY_0;      break;
    case ACT_DIGIT_1:      k = AUGMA_PLUGIN_KEY_1;      break;
    case ACT_DIGIT_2:      k = AUGMA_PLUGIN_KEY_2;      break;
    case ACT_DIGIT_3:      k = AUGMA_PLUGIN_KEY_3;      break;
    case ACT_DIGIT_4:      k = AUGMA_PLUGIN_KEY_4;      break;
    case ACT_DIGIT_5:      k = AUGMA_PLUGIN_KEY_5;      break;
    case ACT_DIGIT_6:      k = AUGMA_PLUGIN_KEY_6;      break;
    case ACT_DIGIT_7:      k = AUGMA_PLUGIN_KEY_7;      break;
    case ACT_DIGIT_8:      k = AUGMA_PLUGIN_KEY_8;      break;
    case ACT_DIGIT_9:      k = AUGMA_PLUGIN_KEY_9;      break;
    case ACT_DIGIT_11:     k = AUGMA_PLUGIN_KEY_11;     break;
    case ACT_DIGIT_12:     k = AUGMA_PLUGIN_KEY_12;     break;
    default:               return false;
    }
    if (out) *out = k;
    return true;
}
