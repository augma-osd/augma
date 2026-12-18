#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void sao_paint_banner(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_BANNER_RECT;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 0.0, pal, NULL, NULL);

    /* Col 1 — Channel Emblem + Porcelain 224x126 Station Logo Plate */
    const AugmaRect emb = SAO_BANNER_EMBLEM;
    if (sao_clip_hits(t, emb)) {
    cairo_save(cr);
    sao_round_rect(cr, emb.x, emb.y, emb.w, emb.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill(cr);
    cairo_restore(cr);

    /* Top strip inside emblem: [▎BS4K] [11] 211 */
    const char *net = v->current.network[0] ? v->current.network : "---";
    const char *num = v->current.number_text[0] ? v->current.number_text : "---";
    AugmaColor bcol = pal->accent_fill;
    bool has_bcol = sao_band_color(net, &bcol);

    int32_t ex = emb.x + 12;
    int32_t ey = emb.y + 12;

    /* Compact band pill */
    double nw = augma_text_measure_width(&t->tc, t->f_badge, net, true) + (has_bcol ? 30.0 : 20.0);
    cairo_save(cr);
    sao_round_rect(cr, ex, ey, nw, 36.0, 8.0);
    sao_set_rgba(cr, pal->accent_fill);
    cairo_fill(cr);
    if (has_bcol) {
        sao_set_rgba(cr, bcol);
        cairo_rectangle(cr, ex + 6.0, ey + 6.0, 6.0, 24.0);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    augma_text_draw(&t->tc, cr, t->f_badge, SAO_WHITE,
                    (AugmaRect){ ex + (has_bcol ? 10 : 0), ey, (int32_t)nw - (has_bcol ? 10 : 0), 36 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, net);
    ex += (int32_t)nw + 8;

    if (v->current.remote_key_text[0]) {
        double rkw = sao_draw_remote_key(t, cr, ex, ey, 36.0, v->current.remote_key_text, true, pal);
        ex += (int32_t)rkw + 8;
    }

    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ ex, ey, (emb.x + emb.w - 12) - ex, 36 },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, num);

    /* Center 224x126 HD Station Logo Plate */
    sao_draw_logo_plate(t, cr, (AugmaRect){ emb.x + 26, emb.y + 68, 224, 126 },
                        SAO_RAD_LOGO_L, v->current.logo, net, num, pal);

    /* Bottom live state inside emblem */
    const char *live_txt = "● LIVE";
    AugmaColor live_col = pal->status_ok;
    if (v->live == LIVE_TUNING) {
        live_txt = "◌ TUNING…";
        live_col = pal->status_warn;
    } else if (v->live == LIVE_FAILED) {
        live_txt = "✕ NO SIGNAL";
        live_col = pal->status_err;
    } else if (v->live == LIVE_IDLE) {
        live_txt = "○ STANDBY";
        live_col = pal->ink_muted;
    }
    augma_text_draw(&t->tc, cr, t->f_badge, live_col,
                    (AugmaRect){ emb.x + 12, emb.y + 214, emb.w - 24, 42 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, live_txt);
    }

    /* Col 2 — Full-width Program & Telemetry (x=368..1852, w=1484) */
    const int32_t c2_x = 368;
    const int32_t c2_x2 = 1852;

    if (sao_clip_hits(t, (AugmaRect){ c2_x, 734, c2_x2 - c2_x, 70 })) {
        /* Right-aligned telemetry badges */
        double bx = (double)c2_x2;
        size_t max_b = v->n_badges < AUGMA_MAX_BADGES ? v->n_badges : AUGMA_MAX_BADGES;
        for (size_t i = max_b; i > 0; i--) {
            const AugmaBadge *b = &v->badges[i - 1];
            double bw = sao_measure_badge(t, b->label);
            bx -= bw;
            if (bx < c2_x + 420) break;
            sao_draw_badge(t, cr, bx, 745.0, 38.0, b->label, b->style, pal);
            bx -= 10.0;
        }

        const char *svc_name = v->current.name[0] ? v->current.name : _("sao.banner.channel_unselected");
        int32_t svc_w = (int32_t)(bx - c2_x - 14.0);
        if (svc_w < 360) svc_w = 360;
        augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                        (AugmaRect){ c2_x, 738, svc_w, 52 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, svc_name);

        sao_draw_divider(cr, c2_x, c2_x2, 800.0, pal);
    }

    /* Fixed NOW slot + Gauge (y=810..920) */
    double frac = 0.0;
    char prog_timer[32] = "--:-- / --:--";
    char time_buf[32] = "--:--–--:--";
    const char *now_title = _("sao.banner.program_info_missing");
    if (v->epg == VIEW_LOADING) {
        now_title = _("sao.banner.program_info_loading");
    } else if (v->epg == VIEW_FAILED) {
        now_title = _("sao.banner.program_info_failed");
    } else if (v->now.valid) {
        now_title = v->now.title[0] ? v->now.title : _("sao.banner.program_info_missing_alt");
        if (v->now.duration_ms > 1) {
            char t1[8], t2[8];
            augma_fmt_hhmm(v->now.start_ms, t1);
            augma_fmt_hhmm(v->now.start_ms + v->now.duration_ms, t2);
            snprintf(time_buf, sizeof(time_buf), "%s–%s", t1, t2);

            int64_t el = v->wall_ms - v->now.start_ms;
            if (el < 0) el = 0;
            if (el > v->now.duration_ms) el = v->now.duration_ms;
            frac = (double)el / (double)v->now.duration_ms;
            char em[12], tm[12];
            augma_fmt_mmss(el, em);
            augma_fmt_mmss(v->now.duration_ms, tm);
            snprintf(prog_timer, sizeof(prog_timer), "%s / %s", em, tm);
        }
    }

    if (sao_clip_hits(t, (AugmaRect){ c2_x, 810, c2_x2 - c2_x, 58 })) {
        double tag_w = sao_draw_badge(t, cr, c2_x, 818.0, 38.0, "NOW", AUGMA_BADGE_ACCENT, pal);
        int32_t title_x = c2_x + (int32_t)tag_w + 12;
        augma_text_draw(&t->tc, cr, t->f_title, pal->ink_primary,
                        (AugmaRect){ title_x, 812, c2_x2 - title_x, 50 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, now_title);
    }

    /* Sleek Capsule Progress Gauge (h=14, r=7) + Broadcast Time Range · MM:SS / MM:SS */
    if (sao_clip_hits(t, SAO_BANNER_GAUGE)) {
        int32_t timer_w = (int32_t)ceil(augma_text_measure_width(&t->tc, t->f_badge, prog_timer, true)) + 4;
        int32_t range_w = (int32_t)ceil(augma_text_measure_width(&t->tc, t->f_badge, time_buf, true)) + 4;
        const int32_t sep_w = 22;
        const int32_t gap_w = 20;
        double gauge_w = (double)(c2_x2 - c2_x - timer_w - sep_w - range_w - gap_w);
        if (gauge_w < 200.0) gauge_w = 200.0;
        sao_capsule_gauge(cr, c2_x, 888.0, gauge_w, 14.0, frac, 10, false, pal);

        int32_t timer_x = c2_x2 - timer_w;
        int32_t sep_x   = timer_x - sep_w;
        int32_t range_x = sep_x - range_w;

        augma_text_draw(&t->tc, cr, t->f_badge, pal->accent_sky,
                        (AugmaRect){ range_x, 878, range_w, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, time_buf);
        augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_muted,
                        (AugmaRect){ sep_x, 878, sep_w, 36 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, "·");
        augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_secondary,
                        (AugmaRect){ timer_x, 878, timer_w, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, prog_timer);
    }

    /* Fixed NEXT slot + Footer (Remote hints left, compact summary right) */
    if (sao_clip_hits(t, (AugmaRect){ c2_x, 928, c2_x2 - c2_x, 100 })) {
        double ntag_w = sao_draw_badge(t, cr, c2_x, 938.0, 36.0, "NEXT", AUGMA_BADGE_NEUTRAL, pal);
        char ntime[32] = "--:--–--:--";
        const char *next_title = _("sao.banner.next_program_missing");
        if (v->next.valid) {
            next_title = v->next.title[0] ? v->next.title : _("sao.banner.next_program_missing_alt");
            if (v->next.duration_ms > 1) {
                char t1[8], t2[8];
                augma_fmt_hhmm(v->next.start_ms, t1);
                augma_fmt_hhmm(v->next.start_ms + v->next.duration_ms, t2);
                snprintf(ntime, sizeof(ntime), "%s–%s", t1, t2);
            }
        }
        int32_t ntx = c2_x + (int32_t)ntag_w + 12;
        augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_muted,
                        (AugmaRect){ ntx, 936, 158, 40 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, ntime);
        augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                        (AugmaRect){ ntx + 168, 932, c2_x2 - (ntx + 168), 48 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, next_title);

        /* Right-aligned compact summary text on bottom footer row */
        char sum_buf[140] = {0};
        if (v->summary[0][0] && v->summary[1][0]) {
            snprintf(sum_buf, sizeof(sum_buf), "%s  •  %s", v->summary[0], v->summary[1]);
        } else if (v->summary[0][0]) {
            augma_strlcpy(sum_buf, v->summary[0], sizeof(sum_buf));
        } else if (v->summary[1][0]) {
            augma_strlcpy(sum_buf, v->summary[1], sizeof(sum_buf));
        }

        int32_t sum_w = 0;
        if (sum_buf[0]) {
            sum_w = (int32_t)ceil(augma_text_measure_width(&t->tc, t->f_small, sum_buf, false)) + 8;
            if (sum_w > 660) sum_w = 660;
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                            (AugmaRect){ c2_x2 - sum_w, 988, sum_w, 36 },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, sum_buf);
        }

        char hint[192];
        const char *l_epg  = v->remote.labels.epg[0]     ? v->remote.labels.epg     : _("sao.banner.epg");
        const char *l_menu = v->remote.labels.menu[0]    ? v->remote.labels.menu    : _("sao.banner.home");
        const char *l_ch   = v->remote.labels.ch_step[0] ? v->remote.labels.ch_step : _("sao.banner.channel_step");
        const char *l_data = v->remote.labels.data[0]    ? v->remote.labels.data    : _("sao.banner.data");
        const char *l_exit = (v->remote.caps & AUGMA_RCAP_EXIT)
            ? (v->remote.labels.exit[0] ? v->remote.labels.exit : _("sao.banner.exit"))
            : (v->remote.labels.back[0] ? v->remote.labels.back : _("sao.banner.back"));
        if ((v->remote.caps & AUGMA_RCAP_DATA) && v->databroadcast_supported) {
            snprintf(hint, sizeof(hint),
                     _("sao.banner.footer_data"),
                     l_epg, l_menu, l_ch, l_data, l_exit);
        } else {
            snprintf(hint, sizeof(hint),
                     _("sao.banner.footer_basic"),
                     l_epg, l_menu, l_ch, l_exit);
        }
        int32_t hint_w = (c2_x2 - c2_x) - (sum_w > 0 ? sum_w + 24 : 0);
        if (hint_w > 0) {
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ c2_x, 988, hint_w, 36 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hint);
        }
    }
}
