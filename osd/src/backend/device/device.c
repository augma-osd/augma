#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/log.h"
#include "core/registry.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEV_MODS 12

struct AugmaDevice {
    AugmaDeviceModule *mods[MAX_DEV_MODS];
    size_t n_mods;

    AugmaSettingsProvider fb_provider;
    AugmaSettingDesc fb_descs[MAX_DEV_MODS];
    char fb_texts[MAX_DEV_MODS][96];
    size_t n_fb;
};

static size_t fb_count(void *self) {
    AugmaDevice *d = self;
    return d->n_fb;
}

static const AugmaSettingDesc *fb_describe(void *self, size_t idx) {
    AugmaDevice *d = self;
    if (idx >= d->n_fb) return NULL;
    return &d->fb_descs[idx];
}

static bool fb_get(void *self, const char *id, AugmaSettingValue *out) {
    AugmaDevice *d = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    for (size_t i = 0; i < d->n_fb; i++) {
        if (strcmp(d->fb_descs[i].id, id) == 0) {
            augma_strlcpy(out->text, d->fb_texts[i], sizeof(out->text));
            out->style = AUGMA_BADGE_WARN;
            return true;
        }
    }
    return false;
}

static void add_fallback(AugmaDevice *d, const char *mod_name, const char *reason) {
    if (d->n_fb >= MAX_DEV_MODS) return;
    size_t i = d->n_fb++;
    snprintf(d->fb_descs[i].id, sizeof(d->fb_descs[i].id), "device.unavailable.%zu", i);
    snprintf(d->fb_descs[i].label, sizeof(d->fb_descs[i].label), "%s", mod_name);
    augma_strlcpy(d->fb_descs[i].hint, _("device.module.unavailable"), sizeof(d->fb_descs[i].hint));
    d->fb_descs[i].category = AUGMA_CAT_SYSTEM;
    d->fb_descs[i].type = AUGMA_SET_INFO;
    d->fb_descs[i].order = 90 + (int32_t)i;
    snprintf(d->fb_texts[i], sizeof(d->fb_texts[i]), _("device.module.unavailable_detail"),
             (reason && reason[0]) ? reason : _("device.module.not_found"));
}

AugmaDevice *augma_device_create(AugmaHost *h, struct json_object *modules_array, AugmaError *err) {
    (void)err;
    AugmaDevice *d = calloc(1, sizeof(*d));
    if (!d) return NULL;

    if (modules_array && json_object_is_type(modules_array, json_type_array)) {
        size_t n = json_object_array_length(modules_array);
        for (size_t i = 0; i < n && d->n_mods < MAX_DEV_MODS; i++) {
            struct json_object *item = json_object_array_get_idx(modules_array, i);
            const char *name = augma_json_get_str(item, "module", NULL);
            if (!name || !name[0]) continue;
            const AugmaDeviceModuleOps *ops = augma_find_device_module(name);
            if (!ops) {
                AUGMA_WARN("device", "module '%s' not compiled/registered", name);
                add_fallback(d, name, "not registered");
                continue;
            }
            AugmaError merr = {0};
            AugmaDeviceModule *m = ops->create(h, item, &merr);
            if (!m) {
                AUGMA_WARN("device", "module '%s' init failed: %s", name,
                           merr.detail[0] ? merr.detail : merr.code);
                add_fallback(d, name, merr.detail[0] ? merr.detail : merr.code);
                continue;
            }
            d->mods[d->n_mods++] = m;
        }
    }

    if (d->n_fb > 0) {
        d->fb_provider = (AugmaSettingsProvider){
            .name = "device-fallback",
            .self = d,
            .count = fb_count,
            .describe = fb_describe,
            .get = fb_get,
        };
    }
    return d;
}

void augma_device_destroy(AugmaDevice *d) {
    if (!d) return;
    for (size_t i = 0; i < d->n_mods; i++) {
        if (d->mods[i] && d->mods[i]->ops->destroy) {
            d->mods[i]->ops->destroy(d->mods[i]);
        }
    }
    free(d);
}

size_t augma_device_module_count(AugmaDevice *d) {
    return d ? d->n_mods : 0;
}

AugmaDeviceModule *augma_device_module_at(AugmaDevice *d, size_t i) {
    if (!d || i >= d->n_mods) return NULL;
    return d->mods[i];
}

size_t augma_device_badges(AugmaDevice *d, AugmaBadge *out, size_t max) {
    if (!d || !out || max == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < d->n_mods && n < max; i++) {
        if (d->mods[i]->ops->badges) {
            n += d->mods[i]->ops->badges(d->mods[i], out + n, max - n);
        }
    }
    return n;
}

size_t augma_device_summary(AugmaDevice *d, char out[][64], size_t max) {
    if (!d || !out || max == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < d->n_mods && n < max; i++) {
        if (d->mods[i]->ops->summary) {
            n += d->mods[i]->ops->summary(d->mods[i], out + n, max - n);
        }
    }
    return n;
}

void augma_device_poll(AugmaDevice *d) {
    if (!d) return;
    for (size_t i = 0; i < d->n_mods; i++) {
        if (d->mods[i]->ops->poll) d->mods[i]->ops->poll(d->mods[i]);
    }
}

void augma_device_standby(AugmaDevice *d, bool on) {
    for (size_t i = 0; i < d->n_mods; i++) {
        if (d->mods[i]->ops->standby) d->mods[i]->ops->standby(d->mods[i], on);
    }
}

const AugmaSettingsProvider *augma_device_fallback_settings(AugmaDevice *d) {
    if (!d || d->n_fb == 0) return NULL;
    return &d->fb_provider;
}
