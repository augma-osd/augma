#pragma once
#include "core/app.h"
#include "core/types.h"
#include "core/view.h"
#include "theme/theme.h"
#include <cairo.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct AugmaPresenter AugmaPresenter;

AugmaPresenter *augma_presenter_new(void);
void            augma_presenter_free(AugmaPresenter *p);
void            augma_presenter_reset(AugmaPresenter *p);

bool augma_presenter_paint_app(AugmaPresenter *p, AugmaApp *app,
                               cairo_surface_t *surface, int width, int height,
                               cairo_region_t **buf_pending,
                               cairo_region_t *other_pending,
                               cairo_region_t **out_dmg,
                               int64_t *out_next_ms);

void augma_presenter_paint_view(AugmaTheme *theme, const AugmaView *view,
                                cairo_surface_t *surface, int width, int height);
