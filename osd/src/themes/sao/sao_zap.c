#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <stdio.h>
#include <string.h>

void sao_paint_zap(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_ZAP_RECT;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 46.0, pal, NULL, NULL);

    char hdr[48];
    const char *band = v->zap.band[0] ? v->zap.band : "CH";
    snprintf(hdr, sizeof(hdr), "%s // %s",
             v->zap.direct_mode ? _("sao.zap.three_digit_input") : _("sao.zap.direct_tune"), band);
    augma_text_draw(&t->tc, cr, t->f_badge, pal->accent_sky,
                    (AugmaRect){ r.x + 24, r.y + 4, r.w - 48, 38 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hdr);

    /* 3 tabular digit cells on the left */
    const int32_t cell_w = 68;
    const int32_t cell_h = 84;
    const int32_t cell_gap = 12;
    const int32_t start_x = r.x + 24;
    const int32_t start_y = r.y + 66;

    for (size_t i = 0; i < 3; i++) {
        int32_t cx = start_x + (int32_t)i * (cell_w + cell_gap);
        bool filled = (i < v->zap.n_digits);
        bool active = (i == v->zap.n_digits);

        cairo_save(cr);
        sao_round_rect(cr, cx, start_y, cell_w, cell_h, 11.0);
        sao_set_rgba(cr, pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, active ? pal->focus_stroke : (filled ? pal->accent_sky : pal->divider));
        cairo_set_line_width(cr, active ? 2.4 : 1.3);
        cairo_stroke(cr);

        if (active) {
            sao_set_rgba(cr, pal->focus_bar);
            sao_round_rect(cr, cx + 8, start_y + cell_h - 7, cell_w - 16, 4.5, 2.2);
            cairo_fill(cr);
        }
        cairo_restore(cr);

        char ch_str[2] = { filled ? v->zap.digits[i] : '_', '\0' };
        augma_text_draw(&t->tc, cr, t->f_hero,
                        filled ? pal->ink_primary : (active ? pal->focus_stroke : pal->ink_muted),
                        (AugmaRect){ cx, start_y - 3, cell_w, cell_h },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, ch_str);
    }

    /* 112x62 Station Logo Plate next to matched channel */
    int32_t lx = start_x + 3 * (cell_w + cell_gap) + 12;
    if (v->zap.matched) {
        sao_draw_logo_plate(t, cr, (AugmaRect){ lx, start_y + 11, 112, 62 },
                            SAO_RAD_LOGO_S, v->zap.logo, band, v->zap.digits, pal);
        lx += 126;
    }

    int32_t rw = (r.x + r.w - 22) - lx;
    augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_muted,
                    (AugmaRect){ lx, start_y + 4, rw, 34 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                    v->zap.matched ? _("sao.zap.matched") : _("sao.zap.candidate"));
    augma_text_draw(&t->tc, cr, t->f_row_bold,
                    v->zap.matched ? pal->ink_primary : pal->status_warn,
                    (AugmaRect){ lx, start_y + 42, rw, 38 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->zap.match_text);

    /* Bottom 6px capsule amber countdown bar */
    double frac = 0.65;
    if (v->zap.deadline_ms > 0 && v->zap.timeout_ms > 0) {
        int64_t rem = v->zap.deadline_ms - v->screen_enter_ms;
        if (rem > 0 && rem <= v->zap.timeout_ms) frac = (double)rem / (double)v->zap.timeout_ms;
    }
    if (frac < 0.05) frac = 0.05;
    if (frac > 1.0) frac = 1.0;

    cairo_save(cr);
    sao_round_rect(cr, r.x + 24, r.y + r.h - 18, r.w - 48, 6.0, 3.0);
    sao_set_rgba(cr, pal->status_warn_fill);
    cairo_fill(cr);
    sao_round_rect(cr, r.x + 24, r.y + r.h - 18, (r.w - 48) * frac, 6.0, 3.0);
    sao_set_rgba(cr, pal->focus_bar);
    cairo_fill(cr);
    cairo_restore(cr);
}
