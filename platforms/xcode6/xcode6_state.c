#include "platforms/xcode6/xcode6.h"
#include "core/config.h"
#include "core/types.h"
#include "util/json_util.h"
#include <string.h>

static char g_state_dir[384];
static Xcode6Prefs g_prefs = { .hdr = "auto", .bpc = "auto" };
static bool g_inited = false;

static void save_prefs(void) {
    if (!g_state_dir[0]) return;
    struct json_object *obj = json_object_new_object();
    json_object_object_add(obj, "hdr", json_object_new_string(g_prefs.hdr));
    json_object_object_add(obj, "bpc", json_object_new_string(g_prefs.bpc));
    augma_state_save_section(g_state_dir, "xcode6", obj);
    json_object_put(obj);
}

void xcode6_state_init(const char *state_dir) {
    if (g_inited) return;
    g_inited = true;
    if (state_dir && state_dir[0]) {
        augma_strlcpy(g_state_dir, state_dir, sizeof(g_state_dir));
        struct json_object *obj = augma_state_load_section(g_state_dir, "xcode6");
        if (obj) {
            augma_strlcpy(g_prefs.hdr, augma_json_get_str(obj, "hdr", "auto"), sizeof(g_prefs.hdr));
            augma_strlcpy(g_prefs.bpc, augma_json_get_str(obj, "bpc", "auto"), sizeof(g_prefs.bpc));
            json_object_put(obj);
        }
    }
}

void xcode6_state_get(Xcode6Prefs *out) {
    if (out) *out = g_prefs;
}

void xcode6_state_set_hdr(const char *hdr) {
    if (!hdr || !hdr[0]) return;
    augma_strlcpy(g_prefs.hdr, hdr, sizeof(g_prefs.hdr));
    save_prefs();
}

void xcode6_state_set_bpc(const char *bpc) {
    if (!bpc || !bpc[0]) return;
    augma_strlcpy(g_prefs.bpc, bpc, sizeof(g_prefs.bpc));
    save_prefs();
}
