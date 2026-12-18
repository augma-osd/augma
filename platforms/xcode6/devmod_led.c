#include "core/i18n.h"
#include "backend/device/device.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[2];
    AugmaSettingOption options[8];
    int values[8];
    size_t n_options;
    int selected[2];
    bool standby;
    char path[256], state_path[384];
} LedModule;

static bool led_apply(LedModule *led) {
    FILE *f = fopen(led->path, "w");
    if (!f) return false;
    bool ok = fprintf(f, "%d\n", led->values[led->selected[led->standby]]) > 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}

static size_t led_count(void *self) { (void)self; return 2; }
static const AugmaSettingDesc *led_describe(void *self, size_t i) {
    LedModule *led = self;
    return i < 2 ? &led->descs[i] : NULL;
}
static bool led_get(void *self, const char *id, AugmaSettingValue *out) {
    LedModule *led = self;
    for (int i = 0; i < 2; i++) if (!strcmp(id, led->descs[i].id)) {
        memset(out, 0, sizeof(*out));
        out->i = led->selected[i];
        return true;
    }
    return false;
}
static void led_set(void *self, const char *id, const AugmaSettingValue *v,
                    AugmaSettingResultCb cb, void *ud) {
    LedModule *led = self;
    for (int i = 0; i < 2; i++) if (!strcmp(id, led->descs[i].id)) {
        if (v->i < 0 || (size_t)v->i >= led->n_options) break;
        int previous = led->selected[i];
        led->selected[i] = v->i;
        if (i == led->standby && !led_apply(led)) {
            led->selected[i] = previous;
            if (cb) cb(ud, id, false, NULL, _("device.led.power_indicator_change_failed"));
            return;
        }
        struct json_object *obj = json_object_new_object();
        json_object_object_add(obj, "normal", json_object_new_string(led->options[led->selected[0]].id));
        json_object_object_add(obj, "standby", json_object_new_string(led->options[led->selected[1]].id));
        bool ok = augma_json_save_file(led->state_path, obj);
        json_object_put(obj);
        if (cb) cb(ud, id, ok, NULL, ok ? _("device.led.settings_updated") : _("device.led.save_failed"));
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("device.led.change_failed"));
}
static void led_standby(AugmaDeviceModule *module, bool on) {
    LedModule *led = (LedModule *)module;
    led->standby = on;
    led_apply(led);
}
static void led_destroy(AugmaDeviceModule *module) { free(module); }
static const AugmaSettingsProvider *led_settings(AugmaDeviceModule *module) {
    return &((LedModule *)module)->provider;
}
static AugmaDeviceModule *led_create(AugmaHost *host, struct json_object *cfg, AugmaError *err);
static const AugmaDeviceModuleOps led_ops = {
    .name = "xcode6-led", .create = led_create, .destroy = led_destroy,
    .settings = led_settings, .standby = led_standby,
};
const AugmaDeviceModuleOps augma_devmod_xcode6_led = {
    .name = "xcode6-led", .create = led_create, .destroy = led_destroy,
    .settings = led_settings, .standby = led_standby,
};
static AugmaDeviceModule *led_create(AugmaHost *host, struct json_object *cfg, AugmaError *err) {
    (void)err;
    LedModule *led = calloc(1, sizeof(*led));
    if (!led) return NULL;
    led->base.ops = &led_ops;
    led->host = host;
    led->standby = host->startup_standby;
    augma_strlcpy(led->path, augma_json_get_str(cfg, "path", ""), sizeof(led->path));
    snprintf(led->state_path, sizeof(led->state_path), "%s/frontpanel-led.json", host->state_dir);
    struct json_object *saved = augma_json_load_file(led->state_path, NULL, 0);
    struct json_object *options = augma_json_get_arr(cfg, "options");
    const char *desired[2] = {
        augma_json_get_str(saved, "normal", augma_json_get_str(cfg, "normal", "")),
        augma_json_get_str(saved, "standby", augma_json_get_str(cfg, "standby", ""))
    };
    for (size_t i = 0; i < json_object_array_length(options) && i < 8; i++) {
        struct json_object *item = json_object_array_get_idx(options, i);
        augma_strlcpy(led->options[i].id, augma_json_get_str(item, "id", ""), sizeof(led->options[i].id));
        augma_strlcpy(led->options[i].label, augma_json_get_str(item, "label", ""), sizeof(led->options[i].label));
        led->values[i] = augma_json_get_int(item, "value", 0);
        for (int j = 0; j < 2; j++) if (!strcmp(desired[j], led->options[i].id)) led->selected[j] = i;
        led->n_options++;
    }
    if (saved) json_object_put(saved);
    for (int i = 0; i < 2; i++) {
        snprintf(led->descs[i].id, sizeof(led->descs[i].id), "xcode6.led.%s", i ? "standby" : "normal");
        augma_strlcpy(led->descs[i].label, augma_json_get_str(cfg, i ? "standby_label" : "normal_label", ""), sizeof(led->descs[i].label));
        led->descs[i].category = AUGMA_CAT_SYSTEM;
        led->descs[i].type = AUGMA_SET_ENUM;
        led->descs[i].order = 24 + i;
        led->descs[i].options = led->options;
        led->descs[i].n_options = led->n_options;
    }
    led->provider = (AugmaSettingsProvider){ .name = "xcode6-led", .self = led,
        .count = led_count, .describe = led_describe, .get = led_get, .set = led_set };
    led_apply(led);
    return &led->base;
}
