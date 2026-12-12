#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <cairo.h>
#include <aribcaption/renderer.h>

typedef struct AugmaCaptionRender AugmaCaptionRender;

AugmaCaptionRender *augma_caption_render_new(int width, int height);
void augma_caption_render_free(AugmaCaptionRender *r);
bool augma_caption_render_resize(AugmaCaptionRender *r, int width, int height);
bool augma_caption_render_append_b24(AugmaCaptionRender *r, const aribcc_caption_t *caption);
bool augma_caption_render_append_b62(AugmaCaptionRender *r, const aribcc_b62_document_result_t *document);
void augma_caption_render_flush(AugmaCaptionRender *r);
/* pts is the player's presentation clock in milliseconds. Calls must be serialized. */
bool augma_caption_render_paint(AugmaCaptionRender *r, cairo_t *cr, int64_t pts);
bool augma_caption_render_bounds(AugmaCaptionRender *r, int64_t pts, int *x, int *y, int *w, int *h,
                                 uint64_t *revision);
int64_t augma_caption_render_next_ms(AugmaCaptionRender *r, int64_t pts);
