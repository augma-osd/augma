#pragma once
#include "core/types.h"

typedef enum {
    AUGMA_SET_ENUM = 0,
    AUGMA_SET_TOGGLE,
    AUGMA_SET_RANGE,
    AUGMA_SET_ACTION,
    AUGMA_SET_INFO,
    AUGMA_SET_TEXT,
} AugmaSettingType;

/* category == theme icon_kind; order = rail order */
typedef enum {
    AUGMA_CAT_DISPLAY = 0,
    AUGMA_CAT_AUDIO,
    AUGMA_CAT_TUNER,
    AUGMA_CAT_SOURCES,
    AUGMA_CAT_SMARTCARD,
    AUGMA_CAT_SYSTEM,
    AUGMA_CAT_NETWORK,
    AUGMA_CAT_PLUGIN,
    AUGMA_CAT_ABOUT,
    AUGMA_CAT_LOCAL_CHANNEL,
    AUGMA_CAT_LOCAL_TUNER,
    AUGMA_CAT__COUNT
} AugmaSettingCategory;

enum {
    AUGMA_SETTING_F_READONLY = 1u << 0,
    AUGMA_SETTING_F_CONFIRM  = 1u << 1, /* ACTION: first OK arms, second OK runs */
    AUGMA_SETTING_F_VOLATILE = 1u << 2, /* core calls refresh() every 1 s while visible */
    AUGMA_SETTING_F_HIDDEN   = 1u << 3, /* temporarily not advertised */
    AUGMA_SETTING_F_CONFIRM_APPLIED = 1u << 4,
    AUGMA_SETTING_F_DANGER = 1u << 5,
    AUGMA_SETTING_F_QUICK_TOOLS = 1u << 6,
};

typedef struct {
    char id[32];
    char label[64];
} AugmaSettingOption;

typedef struct {
    char id[64];
    char label[64];
    char hint[96];
    AugmaSettingCategory category;
    AugmaSettingType type;
    uint32_t flags;
    int32_t order;
    const AugmaSettingOption *options;
    size_t n_options;
    int32_t min, max, step;
    char unit[8];
    int32_t hotkey;
} AugmaSettingDesc;

typedef enum {
    AUGMA_ACTION_IDLE = 0,
    AUGMA_ACTION_ARMED,
    AUGMA_ACTION_PENDING,
    AUGMA_ACTION_DONE,
    AUGMA_ACTION_FAILED,
} AugmaActionState;

typedef struct {
    int32_t i;               /* ENUM index | TOGGLE 0/1 | RANGE value */
    char text[256];          /* INFO, TEXT or ACTION label */
    AugmaActionState action_state;
    int32_t progress_pct;    /* ACTION long-running progress, -1 = none */
    AugmaBadgeStyle style;   /* INFO/ACTION emphasis (WARN for cancel button) */
} AugmaSettingValue;

typedef struct {
    bool visible;
    char text[128];
    int32_t progress_pct;    /* -1 = no gauge */
    AugmaBadgeStyle style;
    char code[40];           /* error code when style == ERR */
} AugmaSettingStatus;

typedef void (*AugmaSettingResultCb)(void *ud, const char *id, bool ok,
                                     const AugmaError *err, const char *message);

typedef struct AugmaSettingsProvider {
    const char *name;
    void *self;
    size_t (*count)(void *self);
    const AugmaSettingDesc *(*describe)(void *self, size_t idx);
    bool (*get)(void *self, const char *id, AugmaSettingValue *out);
    void (*set)(void *self, const char *id, const AugmaSettingValue *v,
                AugmaSettingResultCb cb, void *ud);
    void (*invoke)(void *self, const char *id, AugmaSettingResultCb cb, void *ud);
    void (*refresh)(void *self);
    bool (*status)(void *self, AugmaSettingCategory cat, AugmaSettingStatus *out);
} AugmaSettingsProvider;

/* Settings registry (core/settings_registry.c) */
typedef struct AugmaSettingsRegistry AugmaSettingsRegistry;

typedef struct {
    const AugmaSettingsProvider *provider;
    const AugmaSettingDesc *desc;
    size_t reg_index;
} AugmaSettingEntry;

AugmaSettingsRegistry *augma_settings_registry_new(void);
void   augma_settings_registry_free(AugmaSettingsRegistry *r);
void   augma_settings_registry_clear(AugmaSettingsRegistry *r);
void   augma_settings_registry_add(AugmaSettingsRegistry *r, const AugmaSettingsProvider *p);
void   augma_settings_registry_rebuild(AugmaSettingsRegistry *r);

size_t augma_settings_category_count(const AugmaSettingsRegistry *r);
AugmaSettingCategory augma_settings_category_at(const AugmaSettingsRegistry *r, size_t idx);
void   augma_settings_category_meta(AugmaSettingCategory cat, const char *locale,
                                    char title[32], char subtitle[48]);
size_t augma_settings_item_count(const AugmaSettingsRegistry *r, AugmaSettingCategory cat);
const AugmaSettingEntry *augma_settings_item_at(const AugmaSettingsRegistry *r,
                                                AugmaSettingCategory cat, size_t idx);
const AugmaSettingEntry *augma_settings_find(const AugmaSettingsRegistry *r, const char *id);
bool   augma_settings_status(const AugmaSettingsRegistry *r, AugmaSettingCategory cat,
                             AugmaSettingStatus *out);
void   augma_settings_refresh_category(AugmaSettingsRegistry *r, AugmaSettingCategory cat);
