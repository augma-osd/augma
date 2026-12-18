#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <stdio.h>
#include <string.h>

static void draw_program_block(SaoTheme *t, cairo_t *cr, AugmaRect box,
                               const char *tag, AugmaBadgeStyle tag_style,
                               const AugmaViewProgram *p, int64_t wall_ms,
                               bool with_gauge, int title_lines, int syn_lines,
                               const SaoPalette *pal) {
    cairo_save(cr);
    sao_round_rect(cr, box.x, box.y, box.w, box.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    cairo_restore(cr);

    int32_t ix = box.x + 18;
    int32_t iw = box.w - 36;
    int32_t iy = box.y + 12;

    double tw = sao_draw_badge(t, cr, ix, iy, 34.0, tag, tag_style, pal);
    char tbuf[32] = "--:--–--:--";
    if (p && p->valid && p->duration_ms > 1) {
        char a[8], b[8];
        augma_fmt_hhmm(p->start_ms, a);
        augma_fmt_hhmm(p->start_ms + p->duration_ms, b);
        snprintf(tbuf, sizeof(tbuf), "%s–%s", a, b);
    }
    augma_text_draw(&t->tc, cr, t->f_badge,
                    tag_style == AUGMA_BADGE_ACCENT ? pal->accent_sky : pal->ink_secondary,
                    (AugmaRect){ ix + (int32_t)tw + 12, iy, iw - (int32_t)tw - 12, 34 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, tbuf);
    iy += 42;

    const char *title = (p && p->valid && p->title[0]) ? p->title : _("sao.drawer.program_info_missing");
    int32_t line_h = (title_lines > 1 && with_gauge) ? 42 : 36;
    int32_t th = title_lines * line_h;
    augma_text_draw(&t->tc, cr, (title_lines > 1 && with_gauge) ? t->f_title : t->f_row_bold,
                    (p && p->valid) ? pal->ink_primary : pal->ink_muted,
                    (AugmaRect){ ix, iy, iw, th },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, title_lines, false, title);
    iy += th + 8;

    if (with_gauge) {
        double frac = 0.0;
        if (p && p->valid && p->duration_ms > 1) {
            int64_t el = wall_ms - p->start_ms;
            if (el < 0) el = 0;
            if (el > p->duration_ms) el = p->duration_ms;
            frac = (double)el / (double)p->duration_ms;
        }
        sao_capsule_gauge(cr, ix, iy, iw, 13.0, frac, 10, false, pal);
        iy += 24;
    }

    if (syn_lines > 0) {
        const char *syn = (p && p->valid && p->synopsis[0]) ? p->synopsis : _("sao.drawer.detail_missing");
        int32_t rem_h = (box.y + box.h - 12) - iy;
        if (rem_h > 28) {
            augma_text_draw(&t->tc, cr, t->f_syn, pal->ink_secondary,
                            (AugmaRect){ ix, iy, iw, rem_h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, syn_lines, false, syn);
        }
    }
}

void sao_paint_drawer(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_DRAWER_RECT;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 78.0, pal, NULL, NULL);

    /* Header: CHANNEL & EPG + 4-color ARIB band tabs */
    if (sao_clip_hits(t, (AugmaRect){ r.x, r.y, r.w, 82 })) {
    augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->accent_sky,
                    (AugmaRect){ r.x + 28, r.y + 12, 420, 54 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("sao.drawer.channel_epg"));

    double tx = (double)(r.x + r.w - 24);
    for (size_t i = v->drawer.n_tabs; i > 0; i--) {
        size_t idx = i - 1;
        const char *tab = v->drawer.tabs[idx];
        AugmaColor bcol;
        bool has_col = sao_band_color(tab, &bcol);
        double tw = augma_text_measure_width(&t->tc, t->f_badge, tab, false) + (has_col ? 46.0 : 34.0);
        tx -= tw;
        bool active = (idx == v->drawer.active_tab);

        cairo_save(cr);
        sao_round_rect(cr, tx, r.y + 17.0, tw, 44.0, 22.0);
        if (active) {
            sao_set_rgba(cr, pal->accent_fill);
            cairo_fill(cr);
        } else {
            sao_set_rgba(cr, pal->slot_recess);
            cairo_fill_preserve(cr);
            sao_set_rgba(cr, pal->divider);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
        }
        if (has_col) {
            sao_set_rgba(cr, bcol);
            sao_round_rect(cr, tx + 11.0, r.y + 28.0, 9.0, 22.0, 4.0);
            cairo_fill(cr);
        }
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_badge,
                        active ? SAO_WHITE : pal->ink_primary,
                        (AugmaRect){ (int32_t)(tx + (has_col ? 24 : 8)), r.y + 17,
                                     (int32_t)(tw - (has_col ? 30 : 16)), 44 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, tab);
        tx -= 10.0;
    }
    }

    /* Left Pane — 6 visible rows with 96x54 Station Logo Plates */
    if (v->drawer.list != VIEW_READY || v->drawer.n_rows == 0) {
        const char *msg = (v->drawer.list == VIEW_LOADING) ? _("sao.drawer.channel_list_loading")
                        : (v->drawer.list == VIEW_FAILED)  ? _("sao.drawer.channel_list_failed")
                        : _("sao.drawer.no_channels_on_band");
        augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                        (AugmaRect){ SAO_DRAWER_LIST_X, SAO_DRAWER_LIST_Y + 80, SAO_DRAWER_LIST_W, 64 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 2, false, msg);
    } else {
        for (size_t i = 0; i < v->drawer.n_rows && i < 6; i++) {
            const AugmaViewChannel *ch = &v->drawer.rows[i];
            bool focused = (i == v->drawer.focus_row);
            int32_t ry = SAO_DRAWER_LIST_Y + (int32_t)i * SAO_DRAWER_ROW_PITCH;
            AugmaRect row = { SAO_DRAWER_LIST_X, ry, SAO_DRAWER_LIST_W, SAO_DRAWER_ROW_H };
            if (!sao_clip_hits(t, row)) continue;

            cairo_save(cr);
            sao_round_rect(cr, row.x, row.y, row.w, row.h, SAO_RAD_CARD);
            if (focused) {
                sao_set_rgba(cr, pal->focus_fill);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->focus_stroke);
                cairo_set_line_width(cr, 2.5);
                cairo_stroke(cr);
            } else if (ch->is_playing) {
                sao_set_rgba(cr, pal->accent_tint);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->accent_sky);
                cairo_set_line_width(cr, 1.8);
                cairo_stroke(cr);
            } else {
                sao_set_rgba(cr, pal->slot_recess);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->divider);
                cairo_set_line_width(cr, 1.1);
                cairo_stroke(cr);
            }
            cairo_restore(cr);

            /* 96x54 Station Logo Plate */
            sao_draw_logo_plate(t, cr, (AugmaRect){ row.x + 16, ry + 20, 96, 54 },
                                SAO_RAD_LOGO_S, ch->logo, ch->network, ch->number_text, pal);

            AugmaColor primary = ch->playable ? pal->ink_primary : pal->ink_muted;
            AugmaColor secondary = ch->playable ? pal->ink_secondary : pal->ink_muted;

            /* Text block */
            int32_t cx = row.x + 128;
            if (ch->remote_key_text[0]) {
                double rkw = sao_draw_remote_key(t, cr, cx, ry + 14.0, 34.0, ch->remote_key_text, focused, pal);
                cx += (int32_t)rkw + 8;
            }

            augma_text_draw(&t->tc, cr, t->f_row_bold,
                            focused ? pal->focus_stroke : (ch->is_playing ? pal->accent_sky : primary),
                            (AugmaRect){ cx, ry + 11, 66, 40 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, ch->number_text);
            cx += 72;

            int32_t right_edge = row.x + row.w - 16;
            if (focused) {
                augma_text_draw(&t->tc, cr, t->f_badge, pal->focus_stroke,
                                (AugmaRect){ right_edge - 24, ry + 11, 24, 40 },
                                AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, "▶");
                right_edge -= 26;
            } else if (ch->is_playing) {
                augma_text_draw(&t->tc, cr, t->f_badge, pal->status_ok,
                                (AugmaRect){ right_edge - 24, ry + 11, 24, 40 },
                                AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, "●");
                right_edge -= 26;
            }

            if (!ch->playable) {
                double bw = sao_measure_badge(t, _("sao.drawer.unsupported_badge"));
                sao_draw_badge(t, cr, right_edge - bw, ry + 14.0, 34.0, _("sao.drawer.unsupported_label"), AUGMA_BADGE_NEUTRAL, pal);
                right_edge -= (int32_t)bw + 8;
            }

            augma_text_draw(&t->tc, cr, t->f_row_bold, primary,
                            (AugmaRect){ cx, ry + 11, right_edge - cx, 40 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ch->name);

            /* Line 2: Now program title */
            const char *ptitle = (ch->now.valid && ch->now.title[0]) ? ch->now.title : _("sao.drawer.program_info_missing_alt");
            augma_text_draw(&t->tc, cr, t->f_small, secondary,
                            (AugmaRect){ row.x + 128, ry + 56, row.w - 144, 34 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ptitle);

            /* Bottom 5px mini capsule progress bar */
            double frac = 0.0;
            if (ch->now.valid && ch->now.duration_ms > 1) {
                int64_t el = v->wall_ms - ch->now.start_ms;
                if (el < 0) el = 0;
                if (el > ch->now.duration_ms) el = ch->now.duration_ms;
                frac = (double)el / (double)ch->now.duration_ms;
            }
            cairo_save(cr);
            sao_round_rect(cr, row.x + 16, ry + row.h - 11, row.w - 32, 5.0, 2.5);
            sao_set_rgba(cr, pal->divider);
            cairo_fill(cr);
            if (frac > 0.005) {
                sao_round_rect(cr, row.x + 16, ry + row.h - 11, (row.w - 32) * frac, 5.0, 2.5);
                sao_set_rgba(cr, focused ? pal->focus_bar : pal->accent_fill);
                cairo_fill(cr);
            }
            cairo_restore(cr);
        }

        /* 6px scroll bar */
        int32_t sy = SAO_DRAWER_LIST_Y;
        int32_t sh = 6 * SAO_DRAWER_ROW_PITCH - SAO_DRAWER_ROW_GAP;
        cairo_save(cr);
        sao_round_rect(cr, SAO_DRAWER_SCROLL_X, sy, 6.0, sh, 3.0);
        sao_set_rgba(cr, pal->divider);
        cairo_fill(cr);
        if (v->drawer.total > 0) {
            double vis_ratio = (v->drawer.total > 6) ? (6.0 / (double)v->drawer.total) : 1.0;
            double thumb_h = sh * vis_ratio;
            if (thumb_h < 42.0) thumb_h = 42.0;
            double max_scroll = (v->drawer.total > 6) ? (double)(v->drawer.total - 6) : 1.0;
            double thumb_y = sy + ((double)v->drawer.first_index / max_scroll) * (sh - thumb_h);
            sao_round_rect(cr, SAO_DRAWER_SCROLL_X, thumb_y, 6.0, thumb_h, 3.0);
            sao_set_rgba(cr, pal->accent_fill);
            cairo_fill(cr);
        }
        cairo_restore(cr);
    }

    /* Right Pane — Quick EPG Inspector with 128x72 Station Logo Plate */
    if (sao_clip_hits(t, (AugmaRect){ SAO_DRAWER_INSP_X, 212, SAO_DRAWER_INSP_W, 744 })) {
    const AugmaViewChannel *sel = (v->drawer.n_rows > 0 && v->drawer.focus_row < v->drawer.n_rows)
                                  ? &v->drawer.rows[v->drawer.focus_row] : NULL;

    AugmaRect ihdr = { SAO_DRAWER_INSP_X, 216, SAO_DRAWER_INSP_W, 108 };
    cairo_save(cr);
    sao_round_rect(cr, ihdr.x, ihdr.y, ihdr.w, ihdr.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->header_bg);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.3);
    cairo_stroke(cr);
    cairo_restore(cr);

    if (sel) {
        sao_draw_logo_plate(t, cr, (AugmaRect){ ihdr.x + 16, ihdr.y + 18, 128, 72 },
                            SAO_RAD_LOGO_L, v->drawer.insp_logo ? v->drawer.insp_logo : sel->logo,
                            sel->network, sel->number_text, pal);

        char hdr_line[96];
        if (sel->remote_key_text[0]) {
            snprintf(hdr_line, sizeof(hdr_line), "[%s] %s  %s",
                     sel->remote_key_text, sel->number_text, sel->name);
        } else {
            snprintf(hdr_line, sizeof(hdr_line), "%s  %s", sel->number_text, sel->name);
        }
        augma_text_draw(&t->tc, cr, t->f_cat, pal->ink_primary,
                        (AugmaRect){ ihdr.x + 158, ihdr.y + 12, ihdr.w - 174, 40 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, hdr_line);

        double px = ihdr.x + 158.0;
        for (int p = 0; p < 3; p++) {
            if (!v->drawer.insp_pills[p][0]) continue;
            double pw = sao_draw_badge(t, cr, px, ihdr.y + 58.0, 34.0, v->drawer.insp_pills[p],
                                       p == 0 ? AUGMA_BADGE_ACCENT : AUGMA_BADGE_NEUTRAL, pal);
            px += pw + 8.0;
        }
        if (v->os_telemetry && v->insp_service_id) {
            char obj_tag[24];
            snprintf(obj_tag, sizeof(obj_tag), "OBJ // 0x%04X", (unsigned)v->insp_service_id);
            double ow = sao_measure_badge(t, obj_tag);
            if (px + ow <= ihdr.x + ihdr.w - 12.0) {
                sao_draw_badge(t, cr, ihdr.x + ihdr.w - 12.0 - ow, ihdr.y + 58.0, 34.0,
                               obj_tag, AUGMA_BADGE_NEUTRAL, pal);
            }
        }
    }

    draw_program_block(t, cr, (AugmaRect){ SAO_DRAWER_INSP_X, 336, SAO_DRAWER_INSP_W, 304 },
                       "NOW", AUGMA_BADGE_ACCENT, &v->drawer.insp_now, v->wall_ms, true, 2, 3, pal);
    draw_program_block(t, cr, (AugmaRect){ SAO_DRAWER_INSP_X, 652, SAO_DRAWER_INSP_W, 174 },
                       "NEXT", AUGMA_BADGE_NEUTRAL, &v->drawer.insp_next, v->wall_ms, false, 2, 1, pal);
    draw_program_block(t, cr, (AugmaRect){ SAO_DRAWER_INSP_X, 838, SAO_DRAWER_INSP_W, 112 },
                       "LATER", AUGMA_BADGE_NEUTRAL, &v->drawer.insp_later, v->wall_ms, false, 1, 0, pal);
    }

    /* Footer */
    if (sao_clip_hits(t, (AugmaRect){ r.x, 964, r.w, 72 })) {
    sao_draw_divider(cr, r.x + 24, r.x + r.w - 24, 968.0, pal);
    const char *l_ok   = v->remote.labels.ok[0]      ? v->remote.labels.ok      : _("sao.drawer.ok");
    const char *l_back = v->remote.labels.back[0]    ? v->remote.labels.back    : _("sao.drawer.back");
    const char *l_exit = v->remote.labels.exit[0]    ? v->remote.labels.exit    : _("sao.drawer.exit");
    const char *l_ch   = v->remote.labels.ch_step[0] ? v->remote.labels.ch_step : _("sao.drawer.channel_step");
    const char *l_col  = v->remote.labels.colors[0]  ? v->remote.labels.colors  : _("sao.drawer.color_keys");
    char band_part[48];
    if (v->remote.caps & AUGMA_RCAP_COLOR_KEYS)
        snprintf(band_part, sizeof(band_part), _("sao.drawer.band_with_colors"), l_col);
    else
        snprintf(band_part, sizeof(band_part), _("sao.drawer.band"));
    char close_part[48];
    if (v->remote.caps & AUGMA_RCAP_EXIT)
        snprintf(close_part, sizeof(close_part), _("sao.drawer.close_with_exit"), l_back, l_exit);
    else
        snprintf(close_part, sizeof(close_part), _("sao.drawer.close"), l_back);
    char footer[256];
    if (v->remote.caps & AUGMA_RCAP_CH_STEP) {
        snprintf(footer, sizeof(footer), _("sao.drawer.footer_with_pages"),
                 band_part, l_ch, l_ok, close_part);
    } else {
        snprintf(footer, sizeof(footer), _("sao.drawer.footer_basic"),
                 band_part, l_ok, close_part);
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ r.x + 28, 976, r.w - 56, 50 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, footer);
    }
}
