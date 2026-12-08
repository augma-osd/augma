#pragma once
#include "backend/tv/tv.h"
#include "core/host.h"
#include "core/settings.h"
#include "core/types.h"
#include <cairo.h>

struct json_object;

#define AUGMA_OVERLAY_ABI 1

typedef struct AugmaStreamTap {
    void *ud;
    void (*on_bytes)(void *ud, const uint8_t *p, size_t n, AugmaStreamFormat fmt);
    void (*retain)(void *ud);
    void (*release)(void *ud);
} AugmaStreamTap;

typedef struct AugmaOverlay { const struct AugmaOverlayOps *ops; } AugmaOverlay;

typedef struct AugmaOverlayOps {
    uint32_t abi;
    const char *name;
    AugmaOverlay *(*create)(AugmaHost *h, struct json_object *cfg, AugmaError *err);
    void (*destroy)(AugmaOverlay *o);
    const AugmaStreamTap *(*tap)(AugmaOverlay *o);
    void (*service_changed)(AugmaOverlay *o, const AugmaService *s);
    bool (*action)(AugmaOverlay *o, AugmaAction a);
    size_t (*damage)(AugmaOverlay *o, int64_t now_ms, AugmaRect *out, size_t max);
    void (*paint)(AugmaOverlay *o, cairo_t *cr, int64_t now_ms);
    const AugmaSettingsProvider *(*settings)(AugmaOverlay *o);
} AugmaOverlayOps;
