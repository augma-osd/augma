#include "theme/theme.h"
#include "themes/sao/sao.h"
#include "themes/normal/normal.h"
#include <string.h>

static const AugmaThemeOps *const THEMES[] = {
    &augma_theme_sao,
    &augma_theme_normal,
};

size_t augma_theme_count(void) {
    return sizeof(THEMES) / sizeof(THEMES[0]);
}

const AugmaThemeOps *augma_theme_at(size_t idx) {
    if (idx >= augma_theme_count()) return NULL;
    return THEMES[idx];
}

const AugmaThemeOps *augma_theme_find(const char *name) {
    if (!name || !name[0]) return THEMES[0];
    for (size_t i = 0; i < augma_theme_count(); i++) {
        if (strcmp(THEMES[i]->name, name) == 0) return THEMES[i];
    }
    return NULL;
}
