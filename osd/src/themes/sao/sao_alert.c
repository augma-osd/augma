#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define SAO_MINI_TOAST_RIGHT  1856
#define SAO_MINI_TOAST_Y_IDLE   68
#define SAO_MINI_TOAST_Y_VISOR 128
#define SAO_MINI_TOAST_H        58
#define SAO_MINI_TOAST_MIN_W   220
#define SAO_MINI_TOAST_MAX_W   760

static bool is_mini_alert(const AugmaView *v) {
    return v && v->alert.visible && !v->alert.is_error && !v->alert.err.next[0];
}

static bool screen_has_top_visor(AugmaScreen s) {
    return s == SCREEN_INFO_BANNER || s == SCREEN_CHANNEL_DRAWER ||
           s == SCREEN_SETTINGS || s == SCREEN_ABOUT ||
           s == SCREEN_TUNER_CONFLICT || s == SCREEN_SCAN_WIZARD || s == SCREEN_NUMERIC_ZAP;
}

typedef struct {
    AugmaRect rect;
    int32_t what_w;
    int32_t why_w;
    int32_t pad_extra;
} MiniToastLayout;

static MiniToastLayout compute_mini_layout(SaoTheme *t, const AugmaView *v) {
    MiniToastLayout lay;
    memset(&lay, 0, sizeof(lay));

    const char *what = v->alert.err.what;
    const char *why  = v->alert.err.why;
    bool has_what = what && what[0] != '\0';
    bool has_why  = why && why[0] != '\0';

    if (t && has_what) {
        lay.what_w = (int32_t)ceil(augma_text_measure_width(&t->tc, t->f_badge, what, false));
    }
    if (t && has_why) {
        lay.why_w = (int32_t)ceil(augma_text_measure_width(&t->tc, t->f_row_bold, why, false));
    }

    /* Left zone: 10(pad) + 4(bar) + 12(gap) + 11(diamond) + 10(gap) = 47px */
    int32_t natural_w = 47 + lay.what_w + (has_what && has_why ? 29 : 0) + lay.why_w + 22;
    int32_t w = natural_w;
    if (w < SAO_MINI_TOAST_MIN_W) {
        lay.pad_extra = (SAO_MINI_TOAST_MIN_W - natural_w) / 2;
        w = SAO_MINI_TOAST_MIN_W;
    } else if (w > SAO_MINI_TOAST_MAX_W) {
        w = SAO_MINI_TOAST_MAX_W;
    }

    int32_t y = screen_has_top_visor(v->screen) ? SAO_MINI_TOAST_Y_VISOR : SAO_MINI_TOAST_Y_IDLE;
    lay.rect = (AugmaRect){ SAO_MINI_TOAST_RIGHT - w, y, w, SAO_MINI_TOAST_H };
    return lay;
}

AugmaRect sao_alert_bounds(SaoTheme *t, const AugmaView *v) {
    if (!v || !v->alert.visible) return (AugmaRect){ 0, 0, 0, 0 };
    if (is_mini_alert(v)) {
        return compute_mini_layout(t, v).rect;
    }
    return SAO_ALERT_RECT;
}

static void paint_mini_alert(SaoTheme *t, cairo_t *cr, const AugmaView *v, const SaoPalette *pal) {
    const MiniToastLayout lay = compute_mini_layout(t, v);
    const AugmaRect r = lay.rect;
    const char *what = v->alert.err.what;
    const char *why  = v->alert.err.why;
    bool has_what = what && what[0] != '\0';
    bool has_why  = why && why[0] != '\0';

    /* Compact frosted SAO pill card */
    sao_draw_card(cr, r, SAO_RAD_CARD, 0.0, pal, NULL, &pal->accent_sky);

    /* Subtle cyan left accent bar + small SAO diamond */
    cairo_save(cr);
    sao_round_rect(cr, r.x + 10.0, r.y + 13.0, 4.0, (double)r.h - 26.0, 2.0);
    sao_set_rgba(cr, pal->accent_fill);
    cairo_fill(cr);

    double dcx = r.x + 31.5 + lay.pad_extra * 0.5;
    double dcy = r.y + r.h * 0.5;
    double ds  = 5.2;
    cairo_new_path(cr);
    cairo_move_to(cr, dcx,      dcy - ds);
    cairo_line_to(cr, dcx + ds, dcy);
    cairo_line_to(cr, dcx,      dcy + ds);
    cairo_line_to(cr, dcx - ds, dcy);
    cairo_close_path(cr);
    sao_set_rgba(cr, pal->accent_sky);
    cairo_fill(cr);
    cairo_restore(cr);

    int32_t cur_x = r.x + 47 + lay.pad_extra;
    int32_t right_limit = r.x + r.w - 20;

    if (has_what) {
        int32_t bw = lay.what_w + 4;
        if (cur_x + bw > right_limit) bw = right_limit - cur_x;
        if (bw > 0) {
            augma_text_draw(&t->tc, cr, t->f_badge, pal->accent_sky,
                            (AugmaRect){ cur_x, r.y + 1, bw, r.h - 2 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, what);
        }
        cur_x += lay.what_w;
    }

    if (has_what && has_why && cur_x + 29 < right_limit) {
        double vx = (double)cur_x + 14.5;
        cairo_save(cr);
        sao_set_rgba(cr, pal->divider);
        cairo_set_line_width(cr, 1.5);
        cairo_move_to(cr, vx, r.y + 16.0);
        cairo_line_to(cr, vx, r.y + r.h - 16.0);
        cairo_stroke(cr);
        cairo_restore(cr);
        cur_x += 29;
    }

    if (has_why && cur_x < right_limit) {
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ cur_x, r.y + 1, right_limit - cur_x, r.h - 2 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, why);
    }
}

void sao_paint_alert(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    if (!v->alert.visible) return;
    const SaoPalette *pal = sao_pal(v);

    if (is_mini_alert(v)) {
        paint_mini_alert(t, cr, v, pal);
        return;
    }

    const AugmaRect r = SAO_ALERT_RECT;
    const AugmaColor *hdr_override = v->alert.is_error ? &pal->alert_hdr : &pal->accent_fill;
    const AugmaColor *bdr_override = v->alert.is_error ? &pal->alert_stroke : &pal->accent_sky;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 54.0, pal, hdr_override, bdr_override);

    /* 1. WHAT failed + right-aligned stable error code pill [ERR_*] */
    char code_pill[48];
    snprintf(code_pill, sizeof(code_pill), "[%s]",
             v->alert.err.code[0] ? v->alert.err.code : "INFO");
    double cw = sao_measure_badge(t, code_pill);
    double px = r.x + r.w - cw - 18.0;
    double py = r.y + 9.0;
    cairo_save(cr);
    sao_round_rect(cr, px, py, cw, 36.0, 18.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.22);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.76);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);
    augma_text_draw(&t->tc, cr, t->f_badge, SAO_WHITE,
                    (AugmaRect){ (int32_t)px, (int32_t)py, (int32_t)cw, 36 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, code_pill);

    char what_buf[128];
    snprintf(what_buf, sizeof(what_buf), "%s %s",
             v->alert.is_error ? "◆" : "◇",
             v->alert.err.what[0] ? v->alert.err.what : _("sao.alert.system_notice"));
    augma_text_draw(&t->tc, cr, t->f_row_bold, SAO_WHITE,
                    (AugmaRect){ r.x + 22, r.y + 5, (int32_t)(r.w - cw - 48.0), 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, what_buf);

    /* 2. WHY it failed (2 lines) */
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_primary,
                    (AugmaRect){ r.x + 22, r.y + 64, r.w - 44, 82 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, 2, false, v->alert.err.why);

    /* 3. WHAT NEXT */
    augma_text_draw(&t->tc, cr, t->f_badge,
                    v->alert.is_error ? pal->status_warn : pal->accent_sky,
                    (AugmaRect){ r.x + 22, r.y + 156, r.w - 44, 42 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->alert.err.next);
}
