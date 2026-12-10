#include "themes/sao/sao_style.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAO_OTA_CARD_RECT ((AugmaRect){ 320, 244, 1280, 592 })

/* Best-effort parser for an integer percentage like "45%" inside an OTA status line. */
static int parse_progress_pct(const char *msg) {
    if (!msg || !msg[0]) return -1;
    const char *p = msg;
    while (*p) {
        if (*p == '%' && p > msg && isdigit((unsigned char)p[-1])) {
            const char *s = p - 1;
            while (s > msg && isdigit((unsigned char)s[-1])) s--;
            long val = strtol(s, NULL, 10);
            if (val >= 0 && val <= 100) return (int)val;
        }
        p++;
    }
    return -1;
}

static void paint_ota_backdrop(cairo_t *cr, bool dark) {
    cairo_save(cr);

    /* 1. Theme-matched full-screen base gradient */
    cairo_pattern_t *bg = cairo_pattern_create_linear(0, 0, 0, AUGMA_LOGICAL_H);
    if (dark) {
        cairo_pattern_add_color_stop_rgb(bg, 0.0, 0.039, 0.067, 0.122); /* #0A111F */
        cairo_pattern_add_color_stop_rgb(bg, 1.0, 0.024, 0.039, 0.078); /* #060A14 */
    } else {
        cairo_pattern_add_color_stop_rgb(bg, 0.0, 0.933, 0.957, 0.980); /* #EEF4FA */
        cairo_pattern_add_color_stop_rgb(bg, 1.0, 0.855, 0.898, 0.945); /* #DAE5F1 */
    }
    cairo_set_source(cr, bg);
    cairo_paint(cr);
    cairo_pattern_destroy(bg);

    /* 2. Canonical Augma two-tone concave slate visors (consistent with sao_splash.c) */
    AugmaColor tone_light = dark ? (AugmaColor){ 0.200, 0.278, 0.357, 0.95 }
                                 : (AugmaColor){ 0.690, 0.745, 0.788, 0.95 }; /* #B0BEC9 */
    AugmaColor tone_slate = dark ? (AugmaColor){ 0.118, 0.180, 0.259, 0.95 }
                                 : (AugmaColor){ 0.463, 0.569, 0.651, 0.95 }; /* #7691A6 */
    AugmaColor rim_col    = dark ? (AugmaColor){ 0.729, 0.902, 0.992, 0.45 }
                                 : (AugmaColor){ 1.000, 1.000, 1.000, 0.88 };

    /* Top concave visor */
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
        sao_set_rgba(cr, rim_col);
        cairo_set_line_width(cr, 1.8);
        cairo_stroke(cr);
    }

    /* Bottom concave visor (mirrored) */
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
        sao_set_rgba(cr, rim_col);
        cairo_set_line_width(cr, 1.8);
        cairo_stroke(cr);
    }

    cairo_restore(cr);
}

static void draw_header_pill(SaoTheme *t, cairo_t *cr, double right_x, double cy,
                             const char *label, bool on_colored_hdr,
                             AugmaBadgeStyle badge_style, const SaoPalette *pal) {
    double bw = sao_measure_badge(t, label);
    double bx = right_x - bw;
    double by = cy - 20.0;

    if (!on_colored_hdr) {
        sao_draw_badge(t, cr, bx, by, 40.0, label, badge_style, pal);
        return;
    }

    cairo_save(cr);
    sao_round_rect(cr, bx, by, bw, 40.0, 20.0);
    cairo_set_source_rgba(cr, 0.059, 0.090, 0.165, 0.28);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.80);
    cairo_set_line_width(cr, 1.4);
    cairo_stroke(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_badge, SAO_WHITE,
                    (AugmaRect){ (int32_t)bx, (int32_t)by, (int32_t)bw, 40 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, label);
}

void sao_paint_ota(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_OTA_CARD_RECT;
    const AugmaActionState st = v->ota.state;
    const bool is_failed = (st == AUGMA_ACTION_FAILED);
    const bool is_done   = (st == AUGMA_ACTION_DONE);
    const bool is_busy   = !is_failed && !is_done;
    const bool is_latest = is_done && v->ota.message[0] && strstr(v->ota.message, "最新") != NULL;

    paint_ota_backdrop(cr, pal->is_dark);

    /* Semantic card header and rim */
    AugmaColor hdr_col;
    AugmaColor border_col;
    bool colored_hdr = false;
    if (is_failed) {
        hdr_col = pal->alert_hdr;
        border_col = pal->alert_stroke;
        colored_hdr = true;
    } else if (is_busy) {
        hdr_col = pal->is_dark
            ? (AugmaColor){ 0.055, 0.259, 0.404, 0.94 }
            : pal->accent_fill;
        border_col = pal->accent_sky;
        colored_hdr = true;
    } else {
        hdr_col = pal->header_bg;
        border_col = pal->is_dark ? pal->status_ok : pal->panel_border;
        colored_hdr = false;
    }

    sao_draw_card(cr, r, SAO_RAD_MAIN, 88.0, pal, &hdr_col, &border_col);

    /* Header left system icon medallion */
    AugmaColor hdr_ink = colored_hdr ? SAO_WHITE : pal->ink_primary;
    cairo_save(cr);
    cairo_arc(cr, r.x + 56.0, r.y + 44.0, 22.0, 0, 2.0 * M_PI);
    if (colored_hdr) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.16);
    } else {
        sao_set_rgba(cr, pal->status_ok_fill);
    }
    cairo_fill_preserve(cr);
    if (colored_hdr) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.55);
    } else {
        sao_set_rgba(cr, pal->status_ok);
    }
    cairo_set_line_width(cr, 1.4);
    cairo_stroke(cr);
    cairo_restore(cr);

    sao_draw_icon(cr, AUGMA_CAT_SYSTEM,
                  (AugmaRect){ r.x + 39, r.y + 27, 34, 34 },
                  colored_hdr ? SAO_WHITE : pal->status_ok);

    /* Header title */
    augma_text_draw(&t->tc, cr, t->f_panel_hdr, hdr_ink,
                    (AugmaRect){ r.x + 92, r.y + 14, r.w - 340, 60 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                    "システム更新");

    /* Header right status pill */
    const char *hdr_badge = is_failed ? "ERROR"
                          : (is_done ? (is_latest ? "UP TO DATE" : "DONE") : "UPDATING");
    draw_header_pill(t, cr, r.x + r.w - 36.0, r.y + 44.0,
                     hdr_badge, colored_hdr, AUGMA_BADGE_OK, pal);

    /* Main status recessed slot */
    AugmaRect slot = { r.x + 40, r.y + 118, r.w - 80, 232 };
    cairo_save(cr);
    sao_round_rect(cr, slot.x, slot.y, slot.w, slot.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* Semantic left accent bar inside status slot */
    AugmaColor state_col = is_failed ? pal->status_err
                         : (is_done ? pal->status_ok : pal->accent_fill);
    cairo_save(cr);
    sao_round_rect(cr, slot.x + 18.0, slot.y + 22.0, 6.0, slot.h - 44.0, 3.0);
    sao_set_rgba(cr, state_col);
    cairo_fill(cr);
    cairo_restore(cr);

    /* State badge + optional right-side detail (percentage or error code) */
    const char *state_label = is_failed ? "エラー"
                            : (is_done ? (is_latest ? "最新" : "完了") : "更新中");
    AugmaBadgeStyle state_bstyle = is_failed ? AUGMA_BADGE_ERR
                                 : (is_done ? AUGMA_BADGE_OK : AUGMA_BADGE_ACCENT);
    sao_draw_badge(t, cr, slot.x + 42.0, slot.y + 24.0, 36.0,
                   state_label, state_bstyle, pal);

    int pct = is_busy ? parse_progress_pct(v->ota.message) : -1;
    if (is_failed) {
        augma_text_draw(&t->tc, cr, t->f_badge, pal->status_err,
                        (AugmaRect){ slot.x + slot.w - 280, slot.y + 24, 248, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true,
                        "[ERR_OTA_APPLY]");
    } else if (pct >= 0) {
        char pbuf[16];
        snprintf(pbuf, sizeof(pbuf), "%d%%", pct);
        augma_text_draw(&t->tc, cr, t->f_badge, pal->accent_sky,
                        (AugmaRect){ slot.x + slot.w - 180, slot.y + 24, 148, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, pbuf);
    }

    /* Primary status message from OTA backend */
    const char *msg = v->ota.message[0] ? v->ota.message
                    : (is_failed ? "更新できませんでした"
                       : (is_done ? "お使いのシステムは最新です" : "更新を確認しています..."));
    augma_text_draw(&t->tc, cr, t->f_title, pal->ink_primary,
                    (AugmaRect){ slot.x + 42, slot.y + 72, slot.w - 76, 92 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 2, false, msg);

    /* Progress / completion gauge track */
    double gx = slot.x + 42.0;
    double gy = slot.y + 184.0;
    double gw = slot.w - 76.0;
    double gh = 16.0;
    if (is_failed) {
        cairo_save(cr);
        sao_round_rect(cr, gx, gy, gw, gh, gh * 0.5);
        sao_set_rgba(cr, pal->status_err_fill);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->status_err);
        cairo_set_line_width(cr, 1.1);
        cairo_stroke(cr);
        cairo_restore(cr);
    } else if (is_done) {
        cairo_save(cr);
        sao_round_rect(cr, gx, gy, gw, gh, gh * 0.5);
        sao_set_rgba(cr, pal->status_ok);
        cairo_fill(cr);
        cairo_restore(cr);
    } else {
        double frac = (pct >= 0) ? ((double)pct / 100.0) : 0.35;
        if (frac < 0.08) frac = 0.08;
        cairo_save(cr);
        sao_round_rect(cr, gx, gy, gw, gh, gh * 0.5);
        if (pal->is_dark) {
            cairo_set_source_rgba(cr, 0.490, 0.827, 0.988, 0.12);
        } else {
            cairo_set_source_rgba(cr, 0.059, 0.090, 0.165, 0.09);
        }
        cairo_fill_preserve(cr);
        cairo_save(cr);
        cairo_clip_preserve(cr);
        cairo_new_path(cr);
        double fw = gw * frac;
        if (fw < gh) fw = gh;
        sao_round_rect(cr, gx, gy, fw, gh, gh * 0.5);
        cairo_pattern_t *pat = cairo_pattern_create_linear(gx, gy, gx + gw, gy);
        cairo_pattern_add_color_stop_rgba(pat, 0.0,
            SAO_GAUGE_START.r, SAO_GAUGE_START.g, SAO_GAUGE_START.b, 1.0);
        cairo_pattern_add_color_stop_rgba(pat, 1.0,
            SAO_GAUGE_END.r, SAO_GAUGE_END.g, SAO_GAUGE_END.b, 1.0);
        cairo_set_source(cr, pat);
        cairo_fill(cr);
        cairo_pattern_destroy(pat);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
        cairo_arc(cr, gx + fw - gh * 0.5, gy + gh * 0.5, gh * 0.26, 0, 2.0 * M_PI);
        cairo_fill(cr);
        cairo_restore(cr);
        sao_set_rgba(cr, pal->divider);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        cairo_restore(cr);
    }

    /* Guidance strip */
    AugmaRect notice = { r.x + 40, r.y + 372, r.w - 80, 84 };
    AugmaColor n_fill = is_failed ? pal->status_err_fill
                      : (is_done ? pal->status_ok_fill : pal->status_warn_fill);
    AugmaColor n_stroke = is_failed ? pal->status_err
                        : (is_done ? pal->status_ok : pal->status_warn);
    cairo_save(cr);
    sao_round_rect(cr, notice.x, notice.y, notice.w, notice.h, SAO_RAD_CARD);
    sao_set_rgba(cr, n_fill);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, n_stroke);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);

    cairo_arc(cr, notice.x + 30.0, notice.y + notice.h * 0.5, 6.0, 0, 2.0 * M_PI);
    sao_set_rgba(cr, n_stroke);
    cairo_fill(cr);
    cairo_restore(cr);

    const char *guidance = is_failed
        ? "ネットワーク接続をご確認のうえ、もう一度お試しください。"
        : (is_done
           ? (is_latest ? "このまま引き続きご利用いただけます。"
                        : "更新が完了しました。設定画面に戻ることができます。")
           : "更新中は電源を切らずに、そのままお待ちください。");
    augma_text_draw(&t->tc, cr, t->f_row, pal->ink_primary,
                    (AugmaRect){ notice.x + 52, notice.y + 8, notice.w - 74, notice.h - 16 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 2, false, guidance);

    /* Footer divider & remote key guidance */
    sao_draw_divider(cr, r.x + 40, r.x + r.w - 40, r.y + 492.0, pal);

    const char *l_back = v->remote.labels.back[0] ? v->remote.labels.back : "戻る";
    if (is_busy) {
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ r.x + 40, r.y + 512, r.w - 300, 48 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                        "完了するまでそのままお待ちください");
    } else {
        double kw = sao_measure_badge(t, l_back);
        if (kw < 76.0) kw = 76.0;
        double kx = r.x + 40.0;
        double ky = r.y + 516.0;
        cairo_save(cr);
        sao_round_rect(cr, kx, ky, kw, 40.0, 10.0);
        sao_set_rgba(cr, pal->focus_fill);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->focus_stroke);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_badge, pal->focus_stroke,
                        (AugmaRect){ (int32_t)kx, (int32_t)ky, (int32_t)kw, 40 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, l_back);

        augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                        (AugmaRect){ (int32_t)(kx + kw + 16.0), r.y + 512, 520, 48 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                        "設定に戻る");
    }

    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ r.x + r.w - 300, r.y + 512, 260, 48 },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true,
                    "AUGMA // OTA");
}
