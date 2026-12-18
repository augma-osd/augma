#include "core/i18n.h"
#include "core/settings.h"
#include <stdlib.h>
#include <string.h>

#define MAX_PROVIDERS 16
#define MAX_ITEMS_PER_CAT 32

struct AugmaSettingsRegistry {
    const AugmaSettingsProvider *providers[MAX_PROVIDERS];
    size_t n_providers;

    AugmaSettingCategory cats[AUGMA_CAT__COUNT];
    size_t n_cats;

    AugmaSettingEntry items[AUGMA_CAT__COUNT][MAX_ITEMS_PER_CAT];
    size_t n_items[AUGMA_CAT__COUNT];

    AugmaSettingEntry hidden[MAX_ITEMS_PER_CAT];
    size_t n_hidden;
};

AugmaSettingsRegistry *augma_settings_registry_new(void) {
    return calloc(1, sizeof(AugmaSettingsRegistry));
}

void augma_settings_registry_free(AugmaSettingsRegistry *r) {
    free(r);
}

void augma_settings_registry_clear(AugmaSettingsRegistry *r) {
    if (!r) return;
    memset(r, 0, sizeof(*r));
}

void augma_settings_registry_add(AugmaSettingsRegistry *r, const AugmaSettingsProvider *p) {
    if (!r || !p || r->n_providers >= MAX_PROVIDERS) return;
    r->providers[r->n_providers++] = p;
}

static int cmp_entry(const void *a, const void *b) {
    const AugmaSettingEntry *ea = a;
    const AugmaSettingEntry *eb = b;
    if (ea->desc->order != eb->desc->order) {
        return (ea->desc->order < eb->desc->order) ? -1 : 1;
    }
    if (ea->reg_index != eb->reg_index) {
        return (ea->reg_index < eb->reg_index) ? -1 : 1;
    }
    return strcmp(ea->desc->id, eb->desc->id);
}

void augma_settings_registry_rebuild(AugmaSettingsRegistry *r) {
    if (!r) return;
    memset(r->n_items, 0, sizeof(r->n_items));
    r->n_cats = 0;
    r->n_hidden = 0;

    for (size_t pi = 0; pi < r->n_providers; pi++) {
        const AugmaSettingsProvider *p = r->providers[pi];
        if (!p || !p->count || !p->describe) continue;
        size_t n = p->count(p->self);
        for (size_t i = 0; i < n; i++) {
            const AugmaSettingDesc *d = p->describe(p->self, i);
            if (!d) continue;
            if (d->flags & AUGMA_SETTING_F_HIDDEN) {
                if (r->n_hidden < MAX_ITEMS_PER_CAT) {
                    r->hidden[r->n_hidden++] = (AugmaSettingEntry){
                        .provider = p,
                        .desc = d,
                        .reg_index = pi,
                    };
                }
                continue;
            }
            if ((int)d->category < 0 || d->category >= AUGMA_CAT__COUNT) continue;
            size_t cnt = r->n_items[d->category];
            if (cnt >= MAX_ITEMS_PER_CAT) continue;
            r->items[d->category][cnt] = (AugmaSettingEntry){
                .provider = p,
                .desc = d,
                .reg_index = pi,
            };
            r->n_items[d->category] = cnt + 1;
        }
    }

    static const AugmaSettingCategory category_order[] = {
        AUGMA_CAT_SYSTEM, AUGMA_CAT_TUNER, AUGMA_CAT_DISPLAY, AUGMA_CAT_NETWORK,
        AUGMA_CAT_AUDIO, AUGMA_CAT_SMARTCARD, AUGMA_CAT_PLUGIN, AUGMA_CAT_ABOUT,
    };
    for (size_t i = 0; i < sizeof(category_order) / sizeof(category_order[0]); i++) {
        AugmaSettingCategory c = category_order[i];
        if (r->n_items[c] > 1) {
            qsort(r->items[c], r->n_items[c], sizeof(AugmaSettingEntry), cmp_entry);
        }
        if (r->n_items[c] > 0) {
            r->cats[r->n_cats++] = (AugmaSettingCategory)c;
        }
    }
}

size_t augma_settings_category_count(const AugmaSettingsRegistry *r) {
    return r ? r->n_cats : 0;
}

AugmaSettingCategory augma_settings_category_at(const AugmaSettingsRegistry *r, size_t idx) {
    if (!r || idx >= r->n_cats) return AUGMA_CAT_SYSTEM;
    return r->cats[idx];
}

void augma_settings_category_meta(AugmaSettingCategory cat, const char *locale,
                                  char title[32], char subtitle[48]) {
    bool en = (locale && strncmp(locale, "en", 2) == 0);
    switch (cat) {
    case AUGMA_CAT_DISPLAY:
        augma_strlcpy(title, _("settings.category.display_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.display_subtitle_en") : _("settings.category.display_subtitle"), 48);
        break;
    case AUGMA_CAT_AUDIO:
        augma_strlcpy(title, _("settings.category.audio_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.audio_subtitle_en") : _("settings.category.audio_subtitle"), 48);
        break;
    case AUGMA_CAT_NETWORK:
        augma_strlcpy(title, _("settings.category.network_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.network_subtitle_en") : _("settings.category.network_subtitle"), 48);
        break;
    case AUGMA_CAT_TUNER:
        augma_strlcpy(title, _("settings.category.tuner_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.tuner_subtitle_en") : _("settings.category.tuner_subtitle"), 48);
        break;
    case AUGMA_CAT_SOURCES:
        augma_strlcpy(title, _("settings.category.sources_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.sources_subtitle_en") : _("settings.category.sources_subtitle"), 48);
        break;
    case AUGMA_CAT_SMARTCARD:
        augma_strlcpy(title, _("settings.category.smartcard_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.smartcard_subtitle_en") : _("settings.category.smartcard_subtitle"), 48);
        break;
    case AUGMA_CAT_SYSTEM:
        augma_strlcpy(title, _("settings.category.system_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.system_subtitle_en") : _("settings.category.system_subtitle"), 48);
        break;
    case AUGMA_CAT_PLUGIN:
        augma_strlcpy(title, _("settings.category.plugin_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.plugin_subtitle_en") : _("settings.category.plugin_subtitle"), 48);
        break;
    case AUGMA_CAT_ABOUT:
        augma_strlcpy(title, _("settings.category.about_title"), 32);
        augma_strlcpy(subtitle, en ? _("settings.category.about_subtitle_en") : _("settings.category.about_subtitle"), 48);
        break;
    default:
        augma_strlcpy(title, _("settings.category.other_title"), 32);
        augma_strlcpy(subtitle, "", 48);
        break;
    }
}

size_t augma_settings_item_count(const AugmaSettingsRegistry *r, AugmaSettingCategory cat) {
    if (!r || (int)cat < 0 || cat >= AUGMA_CAT__COUNT) return 0;
    return r->n_items[cat];
}

const AugmaSettingEntry *augma_settings_item_at(const AugmaSettingsRegistry *r,
                                                AugmaSettingCategory cat, size_t idx) {
    if (!r || (int)cat < 0 || cat >= AUGMA_CAT__COUNT) return NULL;
    if (idx >= r->n_items[cat]) return NULL;
    return &r->items[cat][idx];
}

const AugmaSettingEntry *augma_settings_find(const AugmaSettingsRegistry *r, const char *id) {
    if (!r || !id) return NULL;
    for (int c = 0; c < AUGMA_CAT__COUNT; c++) {
        for (size_t i = 0; i < r->n_items[c]; i++) {
            if (strcmp(r->items[c][i].desc->id, id) == 0) {
                return &r->items[c][i];
            }
        }
    }
    for (size_t i = 0; i < r->n_hidden; i++) {
        if (strcmp(r->hidden[i].desc->id, id) == 0) {
            return &r->hidden[i];
        }
    }
    return NULL;
}

bool augma_settings_status(const AugmaSettingsRegistry *r, AugmaSettingCategory cat,
                           AugmaSettingStatus *out) {
    if (!r || !out) return false;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    for (size_t i = 0; i < r->n_providers; i++) {
        const AugmaSettingsProvider *p = r->providers[i];
        if (p && p->status && p->status(p->self, cat, out) && out->visible) {
            return true;
        }
    }
    return false;
}

void augma_settings_refresh_category(AugmaSettingsRegistry *r, AugmaSettingCategory cat) {
    if (!r || (int)cat < 0 || cat >= AUGMA_CAT__COUNT) return;
    bool called[MAX_PROVIDERS] = {0};
    for (size_t i = 0; i < r->n_items[cat]; i++) {
        const AugmaSettingEntry *e = &r->items[cat][i];
        if ((e->desc->flags & AUGMA_SETTING_F_VOLATILE) && e->provider->refresh) {
            if (e->reg_index < MAX_PROVIDERS && !called[e->reg_index]) {
                called[e->reg_index] = true;
                e->provider->refresh(e->provider->self);
            }
        }
    }
    if (cat == AUGMA_CAT_ABOUT) {
        for (size_t i = 0; i < r->n_hidden; i++) {
            const AugmaSettingEntry *e = &r->hidden[i];
            if ((e->desc->flags & AUGMA_SETTING_F_VOLATILE) && e->provider->refresh) {
                if (e->reg_index < MAX_PROVIDERS && !called[e->reg_index]) {
                    called[e->reg_index] = true;
                    e->provider->refresh(e->provider->self);
                }
            }
        }
    }
}
