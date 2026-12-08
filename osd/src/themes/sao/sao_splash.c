#include "themes/sao/sao_style.h"
#include <stdio.h>

/* Clean static Augma Boot/Wake Visor Splash (single-frame CPU-friendly paint) */
void sao_paint_splash(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    bool dark = (v && v->color_scheme == AUGMA_SCHEME_DARK);
    cairo_save(cr);

    /* 1. Full-screen misty AR boot veil */
    if (dark) cairo_set_source_rgba(cr, 0.047, 0.075, 0.125, 0.82);
    else      cairo_set_source_rgba(cr, 0.933, 0.953, 0.973, 0.80);
    cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
    cairo_fill(cr);

    AugmaColor tone_light = dark ? (AugmaColor){ 0.200, 0.278, 0.357, 0.95 }
                                 : (AugmaColor){ 0.690, 0.745, 0.788, 0.95 }; /* #B0BEC9 */
    AugmaColor tone_slate = dark ? (AugmaColor){ 0.118, 0.180, 0.259, 0.95 }
                                 : (AugmaColor){ 0.463, 0.569, 0.651, 0.95 }; /* #7691A6 */

    /* 2. Top Concave Two-Tone Slate Visor: (1920,48) Q (960,136) (0,48) -> nadir y=92 */
    {
        double x0 = 1920.0, y0 = 48.0, qx = 960.0, qy = 136.0, x1 = 0.0, y1 = 48.0;
        double c1x = x0 + (2.0 / 3.0) * (qx - x0), c1y = y0 + (2.0 / 3.0) * (qy - y0);
        double c2x = x1 + (2.0 / 3.0) * (qx - x1), c2y = y1 + (2.0 / 3.0) * (qy - y1);

        cairo_save(cr);
        cairo_move_to(cr, 0, 0);
        cairo_line_to(cr, 1920, 0);
        cairo_line_to(cr, x0, y0);
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
        cairo_close_path(cr);
        cairo_clip(cr);

        sao_set_rgba(cr, tone_slate);
        cairo_rectangle(cr, 0, 0, 1920, 140);
        cairo_fill(cr);

        cairo_move_to(cr, 0, 0);
        cairo_line_to(cr, 560, 0);
        cairo_line_to(cr, 668, 120);
        cairo_line_to(cr, 0, 120);
        cairo_close_path(cr);
        sao_set_rgba(cr, tone_light);
        cairo_fill(cr);
        cairo_restore(cr);

        cairo_move_to(cr, x0, y0);
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, dark ? 0.55 : 0.88);
        cairo_set_line_width(cr, 1.8);
        cairo_stroke(cr);
    }

    /* 3. Bottom Concave Two-Tone Slate Visor (Mirrored): (0,1032) Q (960,944) (1920,1032) -> apex y=988 */
    {
        double x0 = 0.0, y0 = 1032.0, qx = 960.0, qy = 944.0, x1 = 1920.0, y1 = 1032.0;
        double c1x = x0 + (2.0 / 3.0) * (qx - x0), c1y = y0 + (2.0 / 3.0) * (qy - y0);
        double c2x = x1 + (2.0 / 3.0) * (qx - x1), c2y = y1 + (2.0 / 3.0) * (qy - y1);

        cairo_save(cr);
        cairo_move_to(cr, x0, y0);
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
        cairo_line_to(cr, 1920, 1080);
        cairo_line_to(cr, 0, 1080);
        cairo_close_path(cr);
        cairo_clip(cr);

        sao_set_rgba(cr, tone_light);
        cairo_rectangle(cr, 0, 940, 1920, 140);
        cairo_fill(cr);

        cairo_move_to(cr, 0, 940);
        cairo_line_to(cr, 1088, 940);
        cairo_line_to(cr, 1148, 1080);
        cairo_line_to(cr, 0, 1080);
        cairo_close_path(cr);
        sao_set_rgba(cr, tone_slate);
        cairo_fill(cr);
        cairo_restore(cr);

        cairo_move_to(cr, x0, y0);
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, dark ? 0.55 : 0.88);
        cairo_set_line_width(cr, 1.8);
        cairo_stroke(cr);
    }

    /* 4. Centered 4-Facet Split-Diamond AUGMA Emblem */
    sao_draw_augma_diamond(cr, 960.0, 524.0, 154.0, 176.0, dark);

    AugmaColor cap_col = dark ? (AugmaColor){ 0.580, 0.639, 0.722, 1.00 }
                              : (AugmaColor){ 0.357, 0.451, 0.545, 1.00 }; /* #5B738B */
    augma_text_draw(&t->tc, cr, t->f_cat, cap_col,
                    (AugmaRect){ 720, 636, 480, 40 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, "A  U  G  M  A");

    cairo_restore(cr);
}
