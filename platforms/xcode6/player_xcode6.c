#include "backend/player/player.h"
#include "platforms/xcode6/xcode6.h"
#include "util/json_util.h"
#include <string.h>

static void xcode6_expand(void *ud, const char *var, char *out, size_t n) {
    (void)ud;
    Xcode6Prefs prefs;
    xcode6_state_get(&prefs);
    if (strcmp(var, "hdr") == 0) {
        augma_strlcpy(out, prefs.hdr, n);
    } else if (strcmp(var, "bpc") == 0) {
        augma_strlcpy(out, prefs.bpc, n);
    }
}

static size_t xcode6_badges(void *ud, AugmaStreamFormat fmt, AugmaBadge *out, size_t max) {
    (void)ud;
    if (!out || max == 0) return 0;
    const char *lbl = NULL;
    if (fmt == AUGMA_FMT_TLV) lbl = "TLV/HEVC";
    else if (fmt == AUGMA_FMT_TS) lbl = "MPEG-TS";
    if (!lbl) return 0;
    augma_strlcpy(out[0].label, lbl, 24);
    out[0].style = AUGMA_BADGE_NEUTRAL;
    return 1;
}

static AugmaPlayerBackend *xcode6_player_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    xcode6_state_init(h ? h->state_dir : NULL);

    struct json_object *merged = augma_json_merge(NULL, cfg);
    if (!augma_json_get_str(merged, "input", NULL)) {
        json_object_object_add(merged, "input", json_object_new_string("stdin"));
    }
    if (!augma_json_get_arr(merged, "formats")) {
        struct json_object *fmts = json_object_new_array();
        json_object_array_add(fmts, json_object_new_string("tlv"));
        json_object_object_add(merged, "formats", fmts);
    }
    if (augma_json_get_int(merged, "stop_timeout_ms", 0) <= 0) {
        json_object_object_add(merged, "stop_timeout_ms", json_object_new_int(4000));
    }

    AugmaExecHooks hooks = {
        .ud = NULL,
        .expand = xcode6_expand,
        .settings = NULL,
        .badges = xcode6_badges,
    };
    AugmaPlayerBackend *p = augma_exec_player_create(h, merged, &hooks, err);
    json_object_put(merged);
    return p;
}

const AugmaPlayerBackendOps augma_player_xcode6 = {
    .name = "xcode6",
    .create = xcode6_player_create,
};
