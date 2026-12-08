#include "input/keymap.h"
#include "augma-build-config.h"
#include "core/log.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KEYMAP_MAX_CODE 768

struct AugmaKeymap {
    AugmaAction map[KEYMAP_MAX_CODE];
    uint64_t bound_actions;
    bool repeat[ACT__COUNT];
    uint32_t repeat_delay_ms;
    uint32_t repeat_rate_hz;
};

static void recompute_bound_actions(AugmaKeymap *km) {
    uint64_t mask = 0;
    for (int i = 0; i < KEYMAP_MAX_CODE; i++) {
        AugmaAction a = km->map[i];
        if (a > ACT_NONE && a < ACT__COUNT && (int)a < 64) {
            mask |= (UINT64_C(1) << (unsigned)a);
        }
    }
    km->bound_actions = mask;
}

static bool resolve_keymap_path(const char *name_or_path, char *out, size_t n) {
    if (!name_or_path || !name_or_path[0]) name_or_path = "default";
    if (name_or_path[0] == '/') {
        augma_strlcpy(out, name_or_path, n);
        return access(out, R_OK) == 0;
    }
    const char *env_dd = getenv("AUGMA_DATADIR");
    if (env_dd && env_dd[0]) {
        snprintf(out, n, "%s/keymaps/%s.json", env_dd, name_or_path);
        if (access(out, R_OK) == 0) return true;
    }
    snprintf(out, n, "%s/keymaps/%s.json", AUGMA_DATADIR, name_or_path);
    if (access(out, R_OK) == 0) return true;
    snprintf(out, n, "%s/keymaps/%s.json", AUGMA_SOURCE_ROOT, name_or_path);
    if (access(out, R_OK) == 0) return true;
    snprintf(out, n, "keymaps/%s.json", name_or_path);
    return access(out, R_OK) == 0;
}

static void apply_builtin_defaults(AugmaKeymap *km) {
    km->map[103] = ACT_UP;
    km->map[108] = ACT_DOWN;
    km->map[105] = ACT_LEFT;
    km->map[106] = ACT_RIGHT;
    km->map[28]  = ACT_OK;
    km->map[96]  = ACT_OK;
    km->map[14]  = ACT_BACK;
    km->map[158] = ACT_BACK;
    km->map[1]   = ACT_EXIT;
    km->map[174] = ACT_EXIT;
    km->map[50]  = ACT_MENU;
    km->map[139] = ACT_MENU;
    km->map[102] = ACT_MENU;
    km->map[34]  = ACT_EPG;
    km->map[18]  = ACT_EPG;
    km->map[365] = ACT_EPG;
    km->map[23]  = ACT_INFO;
    km->map[358] = ACT_INFO;
    km->map[104] = ACT_CH_UP;
    km->map[402] = ACT_CH_UP;
    km->map[109] = ACT_CH_DOWN;
    km->map[403] = ACT_CH_DOWN;
    km->map[11]  = ACT_DIGIT_0;
    for (int d = 1; d <= 9; d++) km->map[d + 1] = (AugmaAction)(ACT_DIGIT_0 + d);
    km->map[12]  = ACT_DIGIT_11;
    km->map[13]  = ACT_DIGIT_12;
    km->map[620] = ACT_DIGIT_11;
    km->map[621] = ACT_DIGIT_12;
    km->map[32]  = ACT_DIRECT_INPUT;
    km->map[522] = ACT_DIRECT_INPUT;
    km->map[116] = ACT_POWER;
    km->map[142] = ACT_STANDBY;
    km->map[25]  = ACT_POWER;
    km->map[59]  = ACT_COLOR_BLUE;
    km->map[60]  = ACT_COLOR_RED;
    km->map[61]  = ACT_COLOR_GREEN;
    km->map[62]  = ACT_COLOR_YELLOW;
    km->map[401] = ACT_COLOR_BLUE;
    km->map[398] = ACT_COLOR_RED;
    km->map[399] = ACT_COLOR_GREEN;
    km->map[400] = ACT_COLOR_YELLOW;
    km->map[67]  = ACT_DATA;
    km->map[367] = ACT_DATA;

    km->repeat[ACT_UP] = true;
    km->repeat[ACT_DOWN] = true;
    km->repeat[ACT_LEFT] = true;
    km->repeat[ACT_RIGHT] = true;
    km->repeat[ACT_CH_UP] = true;
    km->repeat[ACT_CH_DOWN] = true;
    km->repeat_delay_ms = 400;
    km->repeat_rate_hz = 12;
}

static void load_keymap_recursive(AugmaKeymap *km, const char *name_or_path, int depth) {
    if (depth > 4) return;
    char path[512];
    if (!resolve_keymap_path(name_or_path, path, sizeof(path))) {
        AUGMA_WARN("keymap", "keymap '%s' not found; using defaults", name_or_path ? name_or_path : "");
        return;
    }
    char err[192] = {0};
    struct json_object *root = augma_json_load_file(path, err, sizeof(err));
    if (!root) {
        AUGMA_WARN("keymap", "failed to parse %s: %s", path, err);
        return;
    }
    const char *inherit = augma_json_get_str(root, "inherit", NULL);
    if (inherit && inherit[0]) {
        load_keymap_recursive(km, inherit, depth + 1);
    }

    struct json_object *map = augma_json_get_obj(root, "map");
    if (map) {
        json_object_object_foreach(map, key, val) {
            if (!val || !json_object_is_type(val, json_type_string)) continue;
            int32_t code = augma_evdev_code_from_name(key);
            if (code < 0 || code >= KEYMAP_MAX_CODE) {
                AUGMA_WARN("keymap", "unknown evdev key '%s' in %s", key, path);
                continue;
            }
            const char *act_str = json_object_get_string(val);
            km->map[code] = augma_action_from_name(act_str);
        }
    }

    struct json_object *rep = augma_json_get_arr(root, "repeat");
    if (rep) {
        memset(km->repeat, 0, sizeof(km->repeat));
        size_t n = json_object_array_length(rep);
        for (size_t i = 0; i < n; i++) {
            struct json_object *item = json_object_array_get_idx(rep, i);
            if (!item || !json_object_is_type(item, json_type_string)) continue;
            AugmaAction a = augma_action_from_name(json_object_get_string(item));
            if (a > ACT_NONE && a < ACT__COUNT) km->repeat[a] = true;
        }
    }

    int32_t delay = augma_json_get_int(root, "repeat_delay_ms", (int32_t)km->repeat_delay_ms);
    int32_t rate  = augma_json_get_int(root, "repeat_rate_hz",  (int32_t)km->repeat_rate_hz);
    if (delay > 0) km->repeat_delay_ms = (uint32_t)delay;
    if (rate > 0)  km->repeat_rate_hz  = (uint32_t)rate;

    json_object_put(root);
}

AugmaKeymap *augma_keymap_load(const char *name_or_path) {
    AugmaKeymap *km = calloc(1, sizeof(*km));
    if (!km) return NULL;
    apply_builtin_defaults(km);
    if (name_or_path && name_or_path[0]) {
        load_keymap_recursive(km, name_or_path, 0);
    }
    recompute_bound_actions(km);
    return km;
}

void augma_keymap_free(AugmaKeymap *km) {
    free(km);
}

AugmaAction augma_keymap_lookup(const AugmaKeymap *km, uint32_t evdev_code) {
    if (!km || evdev_code >= KEYMAP_MAX_CODE) return ACT_NONE;
    return km->map[evdev_code];
}

bool augma_keymap_has_action(const AugmaKeymap *km, AugmaAction a) {
    if (!km || a <= ACT_NONE || a >= ACT__COUNT || (int)a >= 64) return false;
    return (km->bound_actions & (UINT64_C(1) << (unsigned)a)) != 0;
}

bool augma_keymap_should_repeat(const AugmaKeymap *km, AugmaAction a) {
    if (!km || a <= ACT_NONE || a >= ACT__COUNT) return false;
    return km->repeat[a];
}

uint32_t augma_keymap_repeat_delay_ms(const AugmaKeymap *km) {
    return km ? km->repeat_delay_ms : 400;
}

uint32_t augma_keymap_repeat_rate_hz(const AugmaKeymap *km) {
    return km ? km->repeat_rate_hz : 12;
}
