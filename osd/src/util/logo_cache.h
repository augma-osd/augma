#pragma once
#include "backend/tv/tv.h"
#include "core/host.h"
#include <cairo.h>

typedef struct AugmaLogoCache AugmaLogoCache;

AugmaLogoCache *augma_logo_cache_new(AugmaHost *host, const char *state_dir);
void            augma_logo_cache_free(AugmaLogoCache *c);
void            augma_logo_cache_clear(AugmaLogoCache *c);

/* Returns cached cairo_surface_t* (borrowed, valid on loop thread) or NULL.
   If absent and tv provides a logo_url, triggers async worker fetch and emits
   AUGMA_EV_STATUS_CHANGED when ready. */
cairo_surface_t *augma_logo_cache_get(AugmaLogoCache *c, AugmaTvBackend *tv, const AugmaService *s);

/* Synchronous fetch helper for headless --render-preview --mirakurun */
cairo_surface_t *augma_logo_cache_fetch_sync(AugmaLogoCache *c, AugmaTvBackend *tv, const AugmaService *s);
