#pragma once
#include "core/view.h"
#include <cairo.h>

typedef struct AugmaTheme { const struct AugmaThemeOps *ops; } AugmaTheme;

typedef struct {
    const char *font_family;
    const char *locale;
    const char *assets_dir;
} AugmaThemeEnv;

typedef struct AugmaThemeOps {
    const char *name;
    const char *display_name;
    AugmaTheme *(*create)(const AugmaThemeEnv *env);
    void (*destroy)(AugmaTheme *t);
    void (*prewarm)(AugmaTheme *t, const AugmaView *tools, const AugmaView *settings_view,
                    const AugmaSettingsRegistry *settings);
    size_t (*bounds)(AugmaTheme *t, const AugmaView *v, AugmaRect *out, size_t max);
    size_t (*damage)(AugmaTheme *t, const AugmaView *prev, const AugmaView *next,
                     AugmaRect *out, size_t max);
    void (*paint)(AugmaTheme *t, cairo_t *cr, const AugmaView *v);
    int32_t (*next_frame_ms)(AugmaTheme *t, const AugmaView *v);
} AugmaThemeOps;

const AugmaThemeOps *augma_theme_find(const char *name);
size_t augma_theme_count(void);
const AugmaThemeOps *augma_theme_at(size_t idx);
