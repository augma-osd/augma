#include "core/i18n.h"
#include "themes/normal/normal_style.h"
#include <stdio.h>
#include <string.h>

static void paint_clock_pill(NormalTheme *t, cairo_t *cr, const AugmaView *v, const NormalPalette *pal) {
    const AugmaRect r = NORM_CLOCK_RECT;
    if (!norm_clip_hits(t, r)) return;

    norm_draw_panel(cr, r, r.h * 0.5, pal, NULL);

    AugmaColor dot = pal->status_ok;
    if (v->live == LIVE_STALLED || v->live == LIVE_FAILED) dot = pal->status_err;
    else if (v->live == LIVE_TUNING) dot = pal->status_warn;

    cairo_save(cr);
    norm_set_rgba(cr, dot);
    cairo_arc(cr, r.x + 22.0, r.y + r.h * 0.5, 4.5, 0, 2 * 3.14159265);
    cairo_fill(cr);
    cairo_restore(cr);

    char hhmm[8] = "--:--";
    if (v->wall_ms > 0) augma_fmt_hhmm(v->wall_ms, hhmm);
    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ r.x + 34, r.y, r.w - 46, r.h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, hhmm);
}

void norm_paint_banner(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    paint_clock_pill(t, cr, v, pal);

    const AugmaRect r = NORM_BANNER_RECT;
    if (!norm_clip_hits(t, r)) return;

    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);

    /* Left block: Band + Number + Logo + Name */
    int32_t lx = r.x + 22;
    const char *net = v->current.network[0] ? v->current.network : "---";
    const char *num = v->current.number_text[0] ? v->current.number_text : "---";

    AugmaColor bcol = pal->accent_solid;
    norm_band_color(net, &bcol);
    double bw = augma_text_measure_width(&t->tc, t->f_badge, net, true) + 18.0;
    cairo_save(cr);
    norm_round_rect(cr, lx, r.y + 18, bw, 32.0, NORM_RAD_PILL);
    norm_set_rgba(cr, bcol);
    cairo_fill(cr);
    cairo_restore(cr);
    augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_on_accent,
                    (AugmaRect){ lx, r.y + 18, (int32_t)bw, 32 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, net);

    int32_t num_x = lx + (int32_t)bw + 12;
    double nw = augma_text_measure_width(&t->tc, t->f_header, num, true);
    augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                    (AugmaRect){ num_x, r.y + 10, (int32_t)nw + 8, 48 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, num);

    int32_t meta_x = num_x + (int32_t)nw + 14;
    if (v->current.logo) {
        norm_draw_logo(cr, v->current.logo, (AugmaRect){ meta_x, r.y + 16, 64, 36 }, pal);
        meta_x += 74;
    }

    int32_t left_end = r.x + 410;
    if (meta_x < left_end - 20) {
        const char *cname = v->current.name[0] ? v->current.name : _("normal.no_channel_selected");
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ meta_x, r.y + 14, left_end - meta_x - 10, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, cname);
    }

    /* Bottom row of left block: compact capability badges */
    double bx = (double)lx;
    for (size_t i = 0; i < v->n_badges && i < 4; i++) {
        if (!v->badges[i].label[0]) continue;
        double w = norm_measure_badge(t, v->badges[i].label);
        if (bx + w > left_end - 12) break;
        bx += norm_draw_badge(t, cr, bx, r.y + 64.0, 30.0,
                              v->badges[i].label, v->badges[i].style, pal) + 6.0;
    }

    /* Vertical divider */
    cairo_save(cr);
    norm_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, left_end, r.y + 16.0);
    cairo_line_to(cr, left_end, r.y + r.h - 16.0);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* Right block: Now title + time + thin progress + Next single-line */
    int32_t rx = left_end + 22;
    int32_t rw = r.x + r.w - rx - 24;

    char time_buf[32] = "--:--–--:--";
    double frac = 0.0;
    if (v->now.valid && v->now.duration_ms > 1) {
        char a[8], b[8];
        augma_fmt_hhmm(v->now.start_ms, a);
        augma_fmt_hhmm(v->now.start_ms + v->now.duration_ms, b);
        snprintf(time_buf, sizeof(time_buf), "%s–%s", a, b);
        if (v->wall_ms >= v->now.start_ms) {
            frac = (double)(v->wall_ms - v->now.start_ms) / (double)v->now.duration_ms;
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
        }
    }

    double tw = augma_text_measure_width(&t->tc, t->f_small, time_buf, true) + 8.0;
    const char *now_title = (v->now.valid && v->now.title[0])
        ? v->now.title
        : (v->epg == VIEW_LOADING ? _("normal.epg.loading") : _("normal.no_program_info"));

    augma_text_draw(&t->tc, cr, t->f_title,
                    v->now.valid ? pal->ink_primary : pal->ink_muted,
                    (AugmaRect){ rx, r.y + 12, rw - (int32_t)tw - 12, 40 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, now_title);

    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ rx + rw - (int32_t)tw, r.y + 14, (int32_t)tw, 36 },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, time_buf);

    /* Thin 5px progress bar */
    norm_draw_progress(cr, rx, r.y + 58.0, rw, 5.0, frac, NULL, pal);

    /* Bottom row: Next program + summary */
    char next_buf[200] = "";
    if (v->next.valid && v->next.title[0]) {
        char ns[8] = "--:--";
        augma_fmt_hhmm(v->next.start_ms, ns);
        snprintf(next_buf, sizeof(next_buf), _("normal.next_program"), ns, v->next.title);
    } else {
        snprintf(next_buf, sizeof(next_buf), _("normal.banner.next_no_program"));
    }

    int32_t sum_w = v->summary[0][0] ? 260 : 0;
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ rx, r.y + 70, rw - sum_w - 12, 32 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, next_buf);

    if (v->summary[0][0]) {
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ rx + rw - sum_w, r.y + 70, sum_w, 32 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, v->summary[0]);
    }
}
