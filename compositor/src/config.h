#ifndef AUGMA_COMP_CONFIG_H
#define AUGMA_COMP_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct augma_xkb_config {
    char rules[64];
    char model[64];
    char layout[64];
    char variant[64];
    char options[128];
};

struct augma_comp_config {
    char socket[128];
    char renderer[32];
    char drm_devices[256];
    char libseat_backend[64];
    char output_mode[64];
    uint32_t render_format;        /* DRM_FORMAT_ARGB8888 | DRM_FORMAT_XRGB8888 */
    bool allow_opaque_fallback;
    struct augma_xkb_config xkb;
    int32_t repeat_rate;
    int32_t repeat_delay;
    bool dev_bindings;
    bool verbose;
};

void augma_comp_resolve_default_config_path(char *out, size_t out_sz);
void augma_comp_config_init_defaults(struct augma_comp_config *cfg);
void augma_comp_config_load_file(struct augma_comp_config *cfg, const char *config_path);

/* Parses "WxH@R" or "WxH" or "preferred".
 * Returns true if a specific mode (WxH, optional refresh_mhz) was requested;
 * returns false if "preferred" or invalid (sets *preferred = true on "preferred"). */
bool augma_comp_parse_mode(const char *mode_str, int *width, int *height,
                           int *refresh_mhz, bool *preferred);

#endif /* AUGMA_COMP_CONFIG_H */
