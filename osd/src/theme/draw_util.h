#pragma once
#include "core/types.h"
#include <cairo.h>
#include <pango/pangocairo.h>

typedef enum {
    AUGMA_ALIGN_LEFT = 0,
    AUGMA_ALIGN_CENTER,
    AUGMA_ALIGN_RIGHT,
} AugmaTextAlign;

typedef enum {
    AUGMA_VALIGN_TOP = 0,
    AUGMA_VALIGN_MIDDLE,
    AUGMA_VALIGN_BOTTOM,
} AugmaTextVAlign;

typedef struct {
    double r, g, b, a;
} AugmaColor;

typedef struct {
    PangoFontMap *font_map;
    PangoContext *pango_ctx;
    PangoAttrList *tnum_attrs;
    GHashTable *layouts;
    GQueue layout_order;
    char font_family[256];
    char tabular_family[256];
} AugmaTextCtx;

void augma_text_ctx_init(AugmaTextCtx *tc, const char *font_family);
void augma_text_ctx_free(AugmaTextCtx *tc);

PangoFontDescription *augma_font_desc_new(const char *family, double px_size, PangoWeight weight);

double augma_text_measure_width(AugmaTextCtx *tc, PangoFontDescription *desc,
                                const char *text, bool tabular);

void augma_text_prewarm_label(AugmaTextCtx *tc, PangoFontDescription *desc,
                              int width, const char *text);

void augma_text_draw(AugmaTextCtx *tc, cairo_t *cr, PangoFontDescription *desc,
                     AugmaColor color, AugmaRect box,
                     AugmaTextAlign halign, AugmaTextVAlign valign,
                     int max_lines, bool tabular, const char *text);

void augma_fmt_hhmm(int64_t wall_ms, char out[8]);
void augma_fmt_hhmmss(int64_t wall_ms, char out[12]);
void augma_fmt_date_dow(int64_t wall_ms, char out[24]);
void augma_fmt_mmss(int64_t ms, char out[12]);

bool augma_rect_equal(AugmaRect a, AugmaRect b);
AugmaRect augma_rect_union(AugmaRect a, AugmaRect b);
