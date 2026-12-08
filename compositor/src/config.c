#include "config.h"
#include "augma-build-config.h"

#include <drm_fourcc.h>
#include <errno.h>
#include <json-c/json.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wlr/util/log.h>

static void copy_str(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_sz) {
        len = dst_sz - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

void augma_comp_resolve_default_config_path(char *out, size_t out_sz) {
    if (!out || out_sz == 0) {
        return;
    }
    const char *env_cfg = getenv("AUGMA_CONFIG");
    if (env_cfg && env_cfg[0]) {
        copy_str(out, out_sz, env_cfg);
        return;
    }
    const char *env_dir = getenv("AUGMA_CONFIG_DIR");
    if (env_dir && env_dir[0]) {
        snprintf(out, out_sz, "%s/config.json", env_dir);
        return;
    }
    if (access(AUGMA_DEFAULT_CONFIG, R_OK) == 0 || geteuid() == 0) {
        copy_str(out, out_sz, AUGMA_DEFAULT_CONFIG);
        return;
    }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        snprintf(out, out_sz, "%s/augma/config.json", xdg);
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(out, out_sz, "%s/.config/augma/config.json", home);
        return;
    }
    copy_str(out, out_sz, AUGMA_DEFAULT_CONFIG);
}

void augma_comp_config_init_defaults(struct augma_comp_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    copy_str(cfg->socket, sizeof(cfg->socket), "wayland-augma");
    copy_str(cfg->renderer, sizeof(cfg->renderer), "pixman");
    cfg->drm_devices[0] = '\0';
    cfg->libseat_backend[0] = '\0';
    copy_str(cfg->output_mode, sizeof(cfg->output_mode), "preferred");
    cfg->render_format = DRM_FORMAT_ARGB8888;
    cfg->allow_opaque_fallback = false;
    copy_str(cfg->xkb.layout, sizeof(cfg->xkb.layout), "us");
    cfg->repeat_rate = 25;
    cfg->repeat_delay = 400;
    cfg->dev_bindings = false;
    cfg->verbose = false;
}

static void apply_xkb_object(struct augma_xkb_config *xkb, struct json_object *obj) {
    if (!json_object_is_type(obj, json_type_object)) {
        wlr_log(WLR_ERROR, "config: compositor.xkb is not an object; ignoring");
        return;
    }

    json_object_object_foreach(obj, key, val) {
        if (!val || json_object_is_type(val, json_type_null)) {
            continue;
        }
        if (!json_object_is_type(val, json_type_string)) {
            wlr_log(WLR_ERROR, "config: compositor.xkb.%s must be a string; ignoring", key);
            continue;
        }
        const char *s = json_object_get_string(val);
        if (strcmp(key, "rules") == 0) {
            copy_str(xkb->rules, sizeof(xkb->rules), s);
        } else if (strcmp(key, "model") == 0) {
            copy_str(xkb->model, sizeof(xkb->model), s);
        } else if (strcmp(key, "layout") == 0) {
            copy_str(xkb->layout, sizeof(xkb->layout), s);
        } else if (strcmp(key, "variant") == 0) {
            copy_str(xkb->variant, sizeof(xkb->variant), s);
        } else if (strcmp(key, "options") == 0) {
            copy_str(xkb->options, sizeof(xkb->options), s);
        } else {
            wlr_log(WLR_INFO, "config: unknown key compositor.xkb.%s; ignoring", key);
        }
    }
}

static void apply_compositor_object(struct augma_comp_config *cfg, struct json_object *obj) {
    if (!obj || !json_object_is_type(obj, json_type_object)) {
        return;
    }

    json_object_object_foreach(obj, key, val) {
        if (!val || json_object_is_type(val, json_type_null)) {
            if (strcmp(key, "drm_devices") == 0) {
                cfg->drm_devices[0] = '\0';
            } else if (strcmp(key, "libseat_backend") == 0) {
                cfg->libseat_backend[0] = '\0';
            }
            continue;
        }

        if (strcmp(key, "socket") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                copy_str(cfg->socket, sizeof(cfg->socket), json_object_get_string(val));
            } else {
                wlr_log(WLR_ERROR, "config: compositor.socket must be string");
            }
        } else if (strcmp(key, "renderer") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                copy_str(cfg->renderer, sizeof(cfg->renderer), json_object_get_string(val));
            } else {
                wlr_log(WLR_ERROR, "config: compositor.renderer must be string");
            }
        } else if (strcmp(key, "drm_devices") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                copy_str(cfg->drm_devices, sizeof(cfg->drm_devices), json_object_get_string(val));
            } else {
                wlr_log(WLR_ERROR, "config: compositor.drm_devices must be string");
            }
        } else if (strcmp(key, "libseat_backend") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                copy_str(cfg->libseat_backend, sizeof(cfg->libseat_backend), json_object_get_string(val));
            } else {
                wlr_log(WLR_ERROR, "config: compositor.libseat_backend must be string");
            }
        } else if (strcmp(key, "output_mode") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                copy_str(cfg->output_mode, sizeof(cfg->output_mode), json_object_get_string(val));
            } else {
                wlr_log(WLR_ERROR, "config: compositor.output_mode must be string");
            }
        } else if (strcmp(key, "render_format") == 0) {
            if (json_object_is_type(val, json_type_string)) {
                const char *fmt = json_object_get_string(val);
                if (strcmp(fmt, "ARGB8888") == 0) {
                    cfg->render_format = DRM_FORMAT_ARGB8888;
                } else if (strcmp(fmt, "XRGB8888") == 0) {
                    cfg->render_format = DRM_FORMAT_XRGB8888;
                } else {
                    wlr_log(WLR_ERROR, "config: unsupported render_format '%s' (expected ARGB8888|XRGB8888)", fmt);
                }
            } else {
                wlr_log(WLR_ERROR, "config: compositor.render_format must be string");
            }
        } else if (strcmp(key, "allow_opaque_fallback") == 0) {
            if (json_object_is_type(val, json_type_boolean)) {
                cfg->allow_opaque_fallback = json_object_get_boolean(val);
            } else {
                wlr_log(WLR_ERROR, "config: compositor.allow_opaque_fallback must be boolean");
            }
        } else if (strcmp(key, "xkb") == 0) {
            apply_xkb_object(&cfg->xkb, val);
        } else if (strcmp(key, "repeat_rate") == 0) {
            if (json_object_is_type(val, json_type_int)) {
                int32_t r = json_object_get_int(val);
                if (r >= 0) {
                    cfg->repeat_rate = r;
                }
            } else {
                wlr_log(WLR_ERROR, "config: compositor.repeat_rate must be int");
            }
        } else if (strcmp(key, "repeat_delay") == 0) {
            if (json_object_is_type(val, json_type_int)) {
                int32_t d = json_object_get_int(val);
                if (d >= 0) {
                    cfg->repeat_delay = d;
                }
            } else {
                wlr_log(WLR_ERROR, "config: compositor.repeat_delay must be int");
            }
        } else if (strcmp(key, "dev_bindings") == 0) {
            if (json_object_is_type(val, json_type_boolean)) {
                cfg->dev_bindings = json_object_get_boolean(val);
            } else {
                wlr_log(WLR_ERROR, "config: compositor.dev_bindings must be boolean");
            }
        } else {
            wlr_log(WLR_INFO, "config: unknown key compositor.%s; ignoring", key);
        }
    }
}

static struct json_object *parse_json_file(const char *path) {
    struct json_object *root = json_object_from_file(path);
    if (!root) {
        wlr_log(WLR_INFO, "config: could not load '%s': %s", path, json_util_get_last_err());
        return NULL;
    }
    if (!json_object_is_type(root, json_type_object)) {
        wlr_log(WLR_ERROR, "config: '%s' root is not a JSON object", path);
        json_object_put(root);
        return NULL;
    }
    return root;
}

static bool resolve_profile_path(const char *profile, char *out, size_t out_sz) {
    if (!profile || !profile[0]) {
        return false;
    }
    if (profile[0] == '/') {
        copy_str(out, out_sz, profile);
        return access(out, R_OK) == 0;
    }

    const char *env_dd = getenv("AUGMA_DATADIR");
    if (env_dd && env_dd[0]) {
        int en = snprintf(out, out_sz, "%s/profiles/%s.json", env_dd, profile);
        if (en > 0 && (size_t)en < out_sz && access(out, R_OK) == 0) {
            return true;
        }
    }

    int n = snprintf(out, out_sz, "%s/profiles/%s.json", AUGMA_DATADIR, profile);
    if (n > 0 && (size_t)n < out_sz && access(out, R_OK) == 0) {
        return true;
    }

    n = snprintf(out, out_sz, "%s/profiles/%s.json", AUGMA_SOURCE_ROOT, profile);
    if (n > 0 && (size_t)n < out_sz && access(out, R_OK) == 0) {
        return true;
    }

    return false;
}

void augma_comp_config_load_file(struct augma_comp_config *cfg, const char *config_path) {
    if (!config_path || !config_path[0]) {
        return;
    }
    if (access(config_path, R_OK) != 0) {
        wlr_log(WLR_INFO, "config: '%s' not readable (%s); using defaults",
                config_path, strerror(errno));
        return;
    }

    struct json_object *root = parse_json_file(config_path);
    if (!root) {
        return;
    }

    /* 1. Resolve referenced profile and apply its "compositor" section */
    struct json_object *profile_val = NULL;
    if (json_object_object_get_ex(root, "profile", &profile_val) &&
        json_object_is_type(profile_val, json_type_string)) {
        const char *profile_name = json_object_get_string(profile_val);
        char profile_path[512];
        if (resolve_profile_path(profile_name, profile_path, sizeof(profile_path))) {
            struct json_object *prof_root = parse_json_file(profile_path);
            if (prof_root) {
                struct json_object *comp_obj = NULL;
                if (json_object_object_get_ex(prof_root, "compositor", &comp_obj)) {
                    apply_compositor_object(cfg, comp_obj);
                }
                json_object_put(prof_root);
            }
        } else {
            wlr_log(WLR_ERROR, "config: profile '%s' not found in %s/profiles or %s/profiles",
                    profile_name, AUGMA_DATADIR, AUGMA_SOURCE_ROOT);
        }
    }

    /* 2. Direct "compositor" section (e.g. if a profile file itself was passed via --config) */
    struct json_object *direct_comp = NULL;
    if (json_object_object_get_ex(root, "compositor", &direct_comp)) {
        apply_compositor_object(cfg, direct_comp);
    }

    /* 3. "profile_overrides.compositor" deep-merged over profile settings */
    struct json_object *overrides = NULL;
    if (json_object_object_get_ex(root, "profile_overrides", &overrides) &&
        json_object_is_type(overrides, json_type_object)) {
        struct json_object *ov_comp = NULL;
        if (json_object_object_get_ex(overrides, "compositor", &ov_comp)) {
            apply_compositor_object(cfg, ov_comp);
        }
    }

    json_object_put(root);
}

bool augma_comp_parse_mode(const char *mode_str, int *width, int *height,
                           int *refresh_mhz, bool *preferred) {
    if (preferred) {
        *preferred = false;
    }
    if (!mode_str || !mode_str[0] || strcmp(mode_str, "preferred") == 0) {
        if (preferred) {
            *preferred = true;
        }
        return false;
    }

    char *end1 = NULL;
    long w = strtol(mode_str, &end1, 10);
    if (end1 == mode_str || (*end1 != 'x' && *end1 != 'X') || w <= 0 || w > 16384) {
        return false;
    }

    char *end2 = NULL;
    long h = strtol(end1 + 1, &end2, 10);
    if (end2 == end1 + 1 || h <= 0 || h > 16384) {
        return false;
    }

    int mhz = 0;
    if (*end2 == '@') {
        char *end3 = NULL;
        double hz = strtod(end2 + 1, &end3);
        if (end3 == end2 + 1 || *end3 != '\0' || hz <= 0.0 || hz > 1000.0) {
            return false;
        }
        mhz = (int)llround(hz * 1000.0);
    } else if (*end2 != '\0') {
        return false;
    }

    if (width) {
        *width = (int)w;
    }
    if (height) {
        *height = (int)h;
    }
    if (refresh_mhz) {
        *refresh_mhz = mhz;
    }
    return true;
}
