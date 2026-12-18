#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include "util/qr.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static void paint_settings_card(SaoTheme *t, cairo_t *cr, const SaoPalette *pal) {
    const AugmaRect sub = SAO_SETTINGS_SUB_RECT;
    cairo_matrix_t matrix;
    cairo_get_matrix(cr, &matrix);
    if (matrix.xx != 1.0 || matrix.yy != 1.0 || matrix.xy != 0.0 || matrix.yx != 0.0) {
        sao_draw_card(cr, sub, SAO_RAD_MAIN, 80.0, pal, NULL, NULL);
        return;
    }
    size_t index = pal->is_dark ? 1 : 0;
    if (!t->settings_card_cache[index]) {
        t->settings_card_cache[index] = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                                   sub.w + 8, sub.h + 8);
        cairo_t *cache = cairo_create(t->settings_card_cache[index]);
        cairo_translate(cache, 4 - sub.x, 4 - sub.y);
        sao_draw_card(cache, sub, SAO_RAD_MAIN, 80.0, pal, NULL, NULL);
        cairo_destroy(cache);
        cairo_surface_flush(t->settings_card_cache[index]);
    }
    cairo_save(cr);
    cairo_rectangle(cr, sub.x - 4, sub.y - 4, sub.w + 8, sub.h + 8);
    cairo_clip(cr);
    cairo_set_source_surface(cr, t->settings_card_cache[index], sub.x - 4, sub.y - 4);
    cairo_paint(cr);
    cairo_restore(cr);
}

static void draw_setting_control(SaoTheme *t, cairo_t *cr, AugmaRect box,
                                 const AugmaViewSettingRow *row, bool focused,
                                 const SaoPalette *pal) {
    int32_t rx = box.x + box.w - 16;
    int32_t cy = box.y + box.h / 2;

    switch (row->type) {
    case AUGMA_SET_ENUM: {
        char buf[120];
        snprintf(buf, sizeof(buf), row->editing ? "◀  %s  ▶" : "%s", row->value_text);
        AugmaColor col = focused ? pal->focus_stroke : pal->ink_primary;
        augma_text_draw(&t->tc, cr, t->f_row_bold, col,
                        (AugmaRect){ box.x + box.w / 2 - 20, box.y + 8, box.w / 2 + 4, box.h - 16 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, buf);
        break;
    }
    case AUGMA_SET_TOGGLE: {
        bool on = (row->value_i != 0);
        double pw = 228.0, ph = 48.0;
        double px = rx - pw;
        double py = cy - ph * 0.5;
        cairo_save(cr);
        sao_round_rect(cr, px, py, pw, ph, ph * 0.5);
        sao_set_rgba(cr, pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, focused ? pal->focus_stroke : pal->divider);
        cairo_set_line_width(cr, 1.6);
        cairo_stroke(cr);

        double hx = on ? (px + pw * 0.5) : px + 3.0;
        sao_round_rect(cr, hx, py + 3.0, pw * 0.5 - 3.0, ph - 6.0, (ph - 6.0) * 0.5);
        sao_set_rgba(cr, on ? pal->accent_fill
                            : (pal->is_dark ? (AugmaColor){ 0.392, 0.455, 0.545, 0.40 }
                                            : (AugmaColor){ 1.0, 1.0, 1.0, 0.92 }));
        cairo_fill(cr);
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_badge, !on ? pal->ink_primary : pal->ink_muted,
                        (AugmaRect){ (int32_t)px, (int32_t)py, (int32_t)(pw * 0.5), (int32_t)ph },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, !on ? "● OFF" : "OFF");
        augma_text_draw(&t->tc, cr, t->f_badge, on ? SAO_WHITE : pal->ink_muted,
                        (AugmaRect){ (int32_t)(px + pw * 0.5), (int32_t)py, (int32_t)(pw * 0.5), (int32_t)ph },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, on ? "● ON" : "ON");
        break;
    }
    case AUGMA_SET_RANGE: {
        double frac = 0.0;
        if (row->max > row->min) {
            frac = (double)(row->value_i - row->min) / (double)(row->max - row->min);
        }
        char val_buf[64];
        snprintf(val_buf, sizeof(val_buf), row->editing ? "◀ %s ▶" : "%s", row->value_text);
        int32_t vw = row->editing ? 148 : 96;
        double gw = row->editing ? 220.0 : 260.0;
        sao_capsule_gauge(cr, rx - gw - (double)vw - 8.0, cy - 7.0, gw, 14.0, frac, 10, row->editing, pal);
        augma_text_draw(&t->tc, cr, t->f_row_bold, focused ? pal->focus_stroke : pal->ink_primary,
                        (AugmaRect){ rx - vw, box.y + 8, vw, box.h - 16 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, val_buf);
        break;
    }
    case AUGMA_SET_ACTION: {
        const char *lbl = row->value_text[0] ? row->value_text : _("sao.settings.execute");
        double bw = augma_text_measure_width(&t->tc, t->f_badge, lbl, false) + 52.0;
        if (bw < 248.0) bw = 248.0;
        double bh = 50.0;
        double bx = rx - bw;
        double by = cy - bh * 0.5;

        AugmaColor fill, border, fg;
        if (row->flags & AUGMA_SETTING_F_READONLY) {
            fill = pal->slot_recess;
            border = pal->divider;
            fg = pal->ink_muted;
        } else if (row->flags & AUGMA_SETTING_F_DANGER) {
            fill = focused ? pal->status_err : pal->status_err_fill;
            border = pal->status_err;
            fg = focused ? SAO_WHITE : pal->status_err;
        } else if (row->style == AUGMA_BADGE_WARN || row->action_state == AUGMA_ACTION_ARMED ||
            row->action_state == AUGMA_ACTION_PENDING) {
            fill   = focused ? pal->focus_bar : pal->status_warn_fill;
            border = pal->status_warn;
            fg     = focused ? SAO_WHITE : pal->status_warn;
        } else {
            fill   = focused ? pal->focus_bar : pal->accent_tint;
            border = focused ? pal->focus_stroke : pal->accent_sky;
            fg     = focused ? SAO_WHITE : pal->accent_sky;
        }

        cairo_save(cr);
        sao_round_rect(cr, bx, by, bw, bh, bh * 0.5);
        sao_set_rgba(cr, fill);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, border);
        cairo_set_line_width(cr, 1.8);
        cairo_stroke(cr);
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_badge, fg,
                        (AugmaRect){ (int32_t)bx, (int32_t)by, (int32_t)bw, (int32_t)bh },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, lbl);
        break;
    }
    case AUGMA_SET_INFO:
    default: {
        AugmaColor fg = pal->ink_secondary;
        if (row->style == AUGMA_BADGE_OK) fg = pal->status_ok;
        else if (row->style == AUGMA_BADGE_WARN) fg = pal->status_warn;
        else if (row->style == AUGMA_BADGE_ERR) fg = pal->status_err;
        else if (row->style == AUGMA_BADGE_ACCENT) fg = pal->accent_sky;
        augma_text_draw(&t->tc, cr, t->f_row, fg,
                        (AugmaRect){ box.x + box.w / 2 - 40, box.y + 8, box.w / 2 + 24, box.h - 16 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, row->value_text);
        break;
    }
    }
}

void sao_paint_settings(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);

    /* 1. Left Category Rail — Canonical Ordinal Scale Circular Medallions + Frosted Cards */
    if (sao_clip_hits(t, (AugmaRect){ 40, 124, 530, 820 })) {
    double active_mid_y = SAO_SETTINGS_RAIL_Y + SAO_SETTINGS_PILL_H * 0.5;

    for (size_t c = 0; c < v->settings.n_cats && c < AUGMA_CAT__COUNT; c++) {
        bool active = (c == v->settings.active_cat);
        int32_t py = SAO_SETTINGS_RAIL_Y + (int32_t)c * SAO_SETTINGS_PILL_PITCH;
        double my = py + SAO_SETTINGS_PILL_H * 0.5;
        if (active) active_mid_y = my;

        if (!sao_clip_hits(t, (AugmaRect){ 40, py - 8, 530, SAO_SETTINGS_PILL_H + 16 }))
            continue;

        AugmaColor cat_col = sao_category_color(v->settings.cats[c].icon);
        double cx = (double)SAO_SETTINGS_RAIL_CX;
        double rad = active ? 40.0 : 34.0;

        /* Active medallion luminous double-ring halo */
        cairo_save(cr);
        cairo_new_path(cr);
        if (active) {
            cairo_arc(cr, cx, my, 46.0, 0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, SAO_CORAL_HALO.r, SAO_CORAL_HALO.g, SAO_CORAL_HALO.b, 0.24);
            cairo_fill(cr);

            cairo_new_path(cr);
            cairo_arc(cr, cx, my, rad + 2.0, 0, 2.0 * M_PI);
            sao_set_rgba(cr, pal->focus_bar);
            cairo_set_line_width(cr, 3.0);
            cairo_stroke(cr);
        }

        /* Circular Medallion body */
        cairo_new_path(cr);
        cairo_arc(cr, cx, my, rad, 0, 2.0 * M_PI);
        if (active) {
            sao_set_rgba(cr, cat_col);
            cairo_fill(cr);
        } else {
            sao_set_rgba(cr, pal->header_bg);
            cairo_fill_preserve(cr);
            sao_set_rgba(cr, cat_col);
            cairo_set_line_width(cr, 2.4);
            cairo_stroke(cr);
        }
        cairo_restore(cr);

        sao_draw_icon(cr, v->settings.cats[c].icon,
                      (AugmaRect){ (int32_t)(cx - 19), (int32_t)(my - 19), 38, 38 },
                      active ? SAO_WHITE : cat_col);

        /* Frosted Label Card */
        AugmaRect card = { SAO_SETTINGS_CARD_X, py, SAO_SETTINGS_CARD_W, SAO_SETTINGS_PILL_H };
        bool card_focused = active && v->settings.rail_focused && !v->settings.logout_focused;
        if (card_focused) {
            cairo_save(cr);
            sao_round_rect(cr, card.x, card.y, card.w, card.h, SAO_RAD_CARD);
            sao_set_rgba(cr, pal->focus_bar);
            cairo_fill(cr);
            cairo_restore(cr);
        } else {
            sao_draw_card(cr, card, SAO_RAD_CARD, 0.0, pal, NULL,
                          active ? &pal->focus_stroke : NULL);
        }

        AugmaColor tcol = card_focused ? SAO_WHITE : pal->ink_primary;
        AugmaColor scol = card_focused
                          ? (AugmaColor){ 1.0, 1.0, 1.0, 0.90 } : pal->ink_secondary;
        augma_text_draw(&t->tc, cr, t->f_cat, tcol,
                        (AugmaRect){ card.x + 18, card.y + 10, card.w - 32, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.cats[c].title);
        augma_text_draw(&t->tc, cr, t->f_small, scol,
                        (AugmaRect){ card.x + 18, card.y + 50, card.w - 32, 30 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.cats[c].subtitle);
    }

    /* SAO Ep.1 "LOG OUT" item at the bottom of the sidebar: focusable, unclickable */
    if (v->settings.n_cats < AUGMA_CAT__COUNT) {
        bool lo_focused = v->settings.rail_focused && v->settings.logout_focused;
        int32_t py = SAO_SETTINGS_RAIL_Y + (int32_t)v->settings.n_cats * SAO_SETTINGS_PILL_PITCH;
        double my = py + SAO_SETTINGS_PILL_H * 0.5;
        double cx = (double)SAO_SETTINGS_RAIL_CX;
        double rad = lo_focused ? 38.0 : 34.0;
        AugmaColor dim_col = pal->ink_muted;
        dim_col.a *= lo_focused ? 0.80 : 0.55;

        cairo_save(cr);
        cairo_new_path(cr);
        cairo_arc(cr, cx, my, rad, 0, 2.0 * M_PI);
        sao_set_rgba(cr, pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, lo_focused ? pal->focus_stroke : pal->divider);
        cairo_set_line_width(cr, lo_focused ? 2.6 : 1.8);
        cairo_stroke(cr);

        /* Power / logout glyph inside disabled medallion */
        sao_set_rgba(cr, dim_col);
        cairo_set_line_width(cr, 2.1);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_new_path(cr);
        cairo_arc(cr, cx, my + 1.0, 11.5, -0.32 * M_PI, 1.32 * M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, cx, my - 13.0);
        cairo_line_to(cr, cx, my - 2.0);
        cairo_stroke(cr);

        AugmaRect card = { SAO_SETTINGS_CARD_X, py, SAO_SETTINGS_CARD_W, SAO_SETTINGS_PILL_H };
        sao_round_rect(cr, card.x, card.y, card.w, card.h, SAO_RAD_CARD);
        sao_set_rgba(cr, pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, lo_focused ? pal->focus_stroke : pal->divider);
        cairo_set_line_width(cr, lo_focused ? 2.4 : 1.2);
        cairo_stroke(cr);
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_cat, dim_col,
                        (AugmaRect){ card.x + 18, card.y + 10, card.w - 32, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("sao.settings.logout_badge"));
        augma_text_draw(&t->tc, cr, t->f_small, dim_col,
                        (AugmaRect){ card.x + 18, card.y + 50, card.w - 32, 30 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("sao.settings.logout"));
    }

    /* Sleek ───◦─── connector link */
    if (v->settings.n_cats > 0) {
        double lx1 = SAO_SETTINGS_LINK_X1;
        double lx2 = SAO_SETTINGS_LINK_X2;
        double lmx = (lx1 + lx2) * 0.5;
        cairo_save(cr);
        sao_set_rgba(cr, pal->focus_bar);
        cairo_set_line_width(cr, 2.8);
        cairo_move_to(cr, lx1, active_mid_y);
        cairo_line_to(cr, lmx - 7.5, active_mid_y);
        cairo_move_to(cr, lmx + 7.5, active_mid_y);
        cairo_line_to(cr, lx2, active_mid_y);
        cairo_stroke(cr);

        cairo_new_path(cr);
        cairo_arc(cr, lmx, active_mid_y, 7.0, 0, 2.0 * M_PI);
        sao_set_rgba(cr, pal->header_bg);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->focus_bar);
        cairo_set_line_width(cr, 2.8);
        cairo_stroke(cr);
        cairo_restore(cr);
    }
    }

    /* 2. Right Sub-Panel ({564, 128, 1312, 790}) */
    const AugmaRect sub = SAO_SETTINGS_SUB_RECT;
    if (sao_clip_hits(t, sub)) {
    if (v->settings.about_card_open) {
        cairo_save(cr);
        cairo_translate(cr, sub.x, sub.y + 30);
        cairo_scale(cr, 0.82, 0.82);
        cairo_translate(cr, -SAO_ABOUT_RECT.x, -SAO_ABOUT_RECT.y);
        sao_paint_about(t, cr, v);
        cairo_restore(cr);
    } else {
    paint_settings_card(t, cr, pal);

    if (sao_clip_hits(t, (AugmaRect){ sub.x, sub.y, sub.w, 84 })) {
    const char *ctitle = v->settings.local_editor == 1 ? "CHANNEL SETUP" :
                         v->settings.local_editor == 2 ? "TUNER SETUP" :
                         v->settings.sources_open ? "MIRAKURUN SOURCES" :
                         (v->settings.n_cats > 0 && v->settings.active_cat < v->settings.n_cats)
                         ? v->settings.cats[v->settings.active_cat].title : "SETTINGS";
    AugmaColor active_cat_col = (v->settings.n_cats > 0 && v->settings.active_cat < v->settings.n_cats)
                                ? sao_category_color(v->settings.cats[v->settings.active_cat].icon)
                                : pal->accent_sky;

    /* Category color accent dot + title */
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_arc(cr, sub.x + 34.0, sub.y + 40.0, 8.0, 0, 2.0 * M_PI);
    sao_set_rgba(cr, active_cat_col);
    cairo_fill(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->ink_primary,
                    (AugmaRect){ sub.x + 56, sub.y + 13, 860, 54 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ctitle);

    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), "%zu ITEMS", v->settings.total);
    double cnt_w = sao_measure_badge(t, cnt_buf);
    sao_draw_badge(t, cr, sub.x + sub.w - cnt_w - 24.0, sub.y + 21.0, 38.0, cnt_buf, AUGMA_BADGE_NEUTRAL, pal);
    }

    /* 5 fixed row slots (y=224..744, pitch 106px) */
    for (size_t i = 0; i < v->settings.n_rows && i < 5; i++) {
        const AugmaViewSettingRow *row = &v->settings.rows[i];
        bool focused = (!v->settings.rail_focused && i == v->settings.focus_row);
        int32_t ry = SAO_SETTINGS_ROW_Y + (int32_t)i * SAO_SETTINGS_ROW_PITCH;
        AugmaRect rbox = { sub.x + 24, ry, sub.w - 56, SAO_SETTINGS_ROW_H };
        if (!sao_clip_hits(t, rbox)) continue;

        cairo_save(cr);
        sao_round_rect(cr, rbox.x, rbox.y, rbox.w, rbox.h, SAO_RAD_CARD);
        if (focused) {
            bool danger = (row->flags & AUGMA_SETTING_F_DANGER) && !(row->flags & AUGMA_SETTING_F_READONLY);
            sao_set_rgba(cr, danger ? pal->status_err_fill : pal->focus_fill);
            cairo_fill_preserve(cr);
            sao_set_rgba(cr, danger ? pal->status_err : pal->focus_stroke);
            cairo_set_line_width(cr, 2.5);
            cairo_stroke(cr);
        } else {
            sao_set_rgba(cr, pal->slot_recess);
            cairo_fill_preserve(cr);
            sao_set_rgba(cr, pal->divider);
            cairo_set_line_width(cr, 1.1);
            cairo_stroke(cr);
        }
        cairo_restore(cr);

        int32_t label_w = rbox.w / 2 - 20;
        AugmaColor label_color = (row->type == AUGMA_SET_ACTION && (row->flags & AUGMA_SETTING_F_READONLY))
            ? pal->ink_muted : pal->ink_primary;
        if (row->hint[0]) {
            augma_text_draw(&t->tc, cr, t->f_row_bold, label_color,
                            (AugmaRect){ rbox.x + 22, rbox.y + 10, label_w, 38 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row->label);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ rbox.x + 22, rbox.y + 52, label_w - 8, 32 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row->hint);
        } else {
            augma_text_draw(&t->tc, cr, t->f_row_bold, label_color,
                            (AugmaRect){ rbox.x + 22, rbox.y + 14, label_w, rbox.h - 28 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row->label);
        }

        draw_setting_control(t, cr, rbox, row, focused, pal);
    }

    if (v->settings.total > 5) {
        int32_t sx = sub.x + sub.w - 20;
        int32_t sy = SAO_SETTINGS_ROW_Y;
        int32_t sh = 5 * SAO_SETTINGS_ROW_PITCH - 10;
        cairo_save(cr);
        sao_round_rect(cr, sx, sy, 6.0, sh, 3.0);
        sao_set_rgba(cr, pal->divider);
        cairo_fill(cr);
        double ratio = 5.0 / (double)v->settings.total;
        double th = sh * ratio;
        if (th < 42.0) th = 42.0;
        double ty = sy + ((double)v->settings.first_index / (double)(v->settings.total - 5)) * (sh - th);
        sao_round_rect(cr, sx, ty, 6.0, th, 3.0);
        sao_set_rgba(cr, pal->accent_fill);
        cairo_fill(cr);
        cairo_restore(cr);
    }

    /* Reserved Status Strip (y=766..834, h=68 — zero row shift!) */
    const AugmaRect st = SAO_SETTINGS_STATUS_RECT;
    if (sao_clip_hits(t, st)) {
    cairo_save(cr);
    sao_round_rect(cr, st.x, st.y, st.w, st.h, 12.0);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    AugmaColor st_border = pal->divider;
    AugmaColor st_fg = pal->ink_primary;
    if (v->settings.status.visible) {
        if (v->settings.status.style == AUGMA_BADGE_OK) { st_border = pal->status_ok; st_fg = pal->status_ok; }
        else if (v->settings.status.style == AUGMA_BADGE_WARN) { st_border = pal->status_warn; st_fg = pal->status_warn; }
        else if (v->settings.status.style == AUGMA_BADGE_ERR) { st_border = pal->status_err; st_fg = pal->status_err; }
        else if (v->settings.status.style == AUGMA_BADGE_ACCENT) { st_border = pal->accent_sky; st_fg = pal->ink_primary; }
    }
    sao_set_rgba(cr, st_border);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    cairo_restore(cr);

    if (v->settings.status.visible) {
        if (v->settings.status.progress_pct >= 0) {
            augma_text_draw(&t->tc, cr, t->f_row_bold, st_fg,
                            (AugmaRect){ st.x + 20, st.y + 8, 660, st.h - 16 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->settings.status.text);
            double frac = (double)v->settings.status.progress_pct / 100.0;
            sao_capsule_gauge(cr, st.x + 700.0, st.y + 27.0, 420.0, 14.0, frac, 10, false, pal);
            char pct[16];
            snprintf(pct, sizeof(pct), "%d%%", v->settings.status.progress_pct);
            augma_text_draw(&t->tc, cr, t->f_row_bold, pal->accent_sky,
                            (AugmaRect){ st.x + st.w - 110, st.y + 8, 92, st.h - 16 },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, pct);
        } else {
            int32_t text_w = st.w - 40;
            if (v->settings.status.code[0]) {
                double bw = sao_measure_badge(t, v->settings.status.code);
                sao_draw_badge(t, cr, st.x + st.w - bw - 16.0, st.y + 15.0, 38.0,
                               v->settings.status.code, AUGMA_BADGE_ERR, pal);
                text_w -= (int32_t)bw + 22;
            }
            augma_text_draw(&t->tc, cr, t->f_row, st_fg,
                            (AugmaRect){ st.x + 20, st.y + 8, text_w, st.h - 16 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.status.text);
        }
    }
    }

    /* Footer inside sub-panel */
    if (sao_clip_hits(t, (AugmaRect){ sub.x, sub.y + sub.h - 66, sub.w, 60 })) {
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                        (AugmaRect){ sub.x + 26, sub.y + sub.h - 62, sub.w - 52, 48 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.footer_hint);
    }
    }
    }

    if (v->settings.text_editing) {
        const char *keys = augma_osk_keys(v->settings.text_qwerty);
        size_t n = strlen(keys);
        AugmaRect panel = { 420, 240, 1080, 575 };
        AugmaRect input_box = { 455, 265, 1010, 58 };
        cairo_save(cr);
        cairo_set_source_rgba(cr, 0.02, 0.04, 0.08, 0.55);
        cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_fill(cr);
        sao_draw_card(cr, panel, SAO_RAD_CARD, 0.0, pal, NULL, &pal->focus_stroke);
        sao_round_rect(cr, input_box.x, input_box.y, input_box.w, input_box.h, 8);
        sao_set_rgba(cr, pal->slot_recess); cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->accent_sky); cairo_set_line_width(cr, 2.0); cairo_stroke(cr);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){input_box.x + 16, input_box.y, input_box.w - 32, input_box.h},
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.text_value);
        for (size_t i = 0; i < n + 7; i++) {
            AugmaRect key = {460 + (int)(i % 10) * 100, 345 + (int)(i / 10) * 67, 94, 60};
            char label[12] = {0};
            if (i < n) label[0] = keys[i];
            else snprintf(label, sizeof(label), "%s",
                          i == n ? "DEL" :
                          i == n + 1 ? (v->settings.text_qwerty ? "ABC" : "QWE") :
                          i == n + 2 ? "http://" :
                          i == n + 3 ? "https://" :
                          i == n + 4 ? ":40772" :
                          i == n + 5 ? "OK" : "CANCEL");
            sao_round_rect(cr, key.x, key.y, key.w, key.h, 6);
            if (i == v->settings.text_key) {
                sao_set_rgba(cr, pal->focus_fill);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->focus_stroke);
                cairo_set_line_width(cr, 2.5);
                cairo_stroke(cr);
            } else {
                sao_set_rgba(cr, pal->slot_recess);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->divider);
                cairo_set_line_width(cr, 1.0);
                cairo_stroke(cr);
            }
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_primary, key,
                            AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, label);
        }
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                        (AugmaRect){ 460, 755, 1000, 44 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                        _("sao.settings.qr_hint"));
        cairo_restore(cr);
    }
    if (v->settings.qr_active) {
        AugmaRect panel = { 660, 230, 600, 620 };
        cairo_save(cr);
        cairo_set_source_rgba(cr, 0.02, 0.04, 0.08, 0.60);
        cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_fill(cr);
        sao_draw_card(cr, panel, SAO_RAD_CARD, 0.0, pal, NULL, &pal->focus_stroke);
        augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->ink_primary,
                        (AugmaRect){ panel.x + 24, panel.y + 18, panel.w - 48, 44 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.qr_title);

        uint8_t mods[AUGMA_QR_MAX_SIZE * AUGMA_QR_MAX_SIZE];
        int qsz = 0;
        if (augma_qr_encode(v->settings.qr_text, mods, &qsz) && qsz > 0) {
            double box_sz = 360.0;
            double quiet = 16.0;
            double cell = (box_sz - 2.0 * quiet) / (double)qsz;
            double qx = panel.x + (panel.w - box_sz) * 0.5;
            double qy = panel.y + 82.0;
            sao_round_rect(cr, qx, qy, box_sz, box_sz, 10);
            cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 0.05, 0.07, 0.12);
            for (int r = 0; r < qsz; r++) {
                for (int c = 0; c < qsz; c++) {
                    if (mods[r * qsz + c]) {
                        cairo_rectangle(cr, qx + quiet + c * cell, qy + quiet + r * cell,
                                        cell + 0.35, cell + 0.35);
                    }
                }
            }
            cairo_fill(cr);
        }
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ panel.x + 24, panel.y + 465, panel.w - 48, 44 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, v->settings.qr_text);
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                        (AugmaRect){ panel.x + 24, panel.y + 530, panel.w - 48, 40 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, _("sao.settings.qr_close"));
        cairo_restore(cr);
    }
    /* 3. Bottom Visor Arc + Mini Medallion Dock */
    if (!sao_clip_hits(t, SAO_SETTINGS_DOCK_RECT)) return;
    cairo_save(cr);
    double bx0 = 510.0, by0 = 964.0, bqx = 960.0, bqy = 934.0, bx1 = 1410.0, by1 = 964.0;
    double c1x = bx0 + (2.0 / 3.0) * (bqx - bx0), c1y = by0 + (2.0 / 3.0) * (bqy - by0);
    double c2x = bx1 + (2.0 / 3.0) * (bqx - bx1), c2y = by1 + (2.0 / 3.0) * (bqy - by1);

    cairo_move_to(cr, bx0, by0);
    cairo_curve_to(cr, c1x, c1y, c2x, c2y, bx1, by1);
    sao_set_rgba(cr, pal->visor_shadow);
    cairo_set_line_width(cr, 4.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);

    cairo_move_to(cr, bx0, by0);
    cairo_curve_to(cr, c1x, c1y, c2x, c2y, bx1, by1);
    sao_set_rgba(cr, pal->visor_stroke);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    /* Active category dot riding the visor arc */
    size_t nc = v->settings.n_cats;
    double spacing = 76.0;
    double start_x = nc > 0 ? (960.0 - ((double)(nc - 1) * spacing) * 0.5) : 960.0;
    if (nc > 0) {
        size_t ac = v->settings.active_cat < nc ? v->settings.active_cat : 0;
        double ax = start_x + (double)ac * spacing;
        double u = (ax - bx0) / (bx1 - bx0);
        if (u < 0.0) u = 0.0;
        if (u > 1.0) u = 1.0;
        double om = 1.0 - u;
        double ay = om * om * by0 + 2.0 * om * u * bqy + u * u * by1;
        AugmaColor active_col = sao_category_color(v->settings.cats[ac].icon);

        cairo_new_path(cr);
        cairo_arc(cr, ax, ay, 6.0, 0, 2.0 * M_PI);
        sao_set_rgba(cr, active_col);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->visor_stroke);
        cairo_set_line_width(cr, 2.0);
        cairo_stroke(cr);
    }

    /* Circular category indicator orbs underneath */
    if (nc > 0) {
        double oy = 1004.0;
        for (size_t c = 0; c < nc; c++) {
            double ox = start_x + (double)c * spacing;
            bool active = (c == v->settings.active_cat);
            AugmaColor col = sao_category_color(v->settings.cats[c].icon);

            cairo_new_path(cr);
            cairo_arc(cr, ox, oy, active ? 24.0 : 20.0, 0, 2.0 * M_PI);
            if (active) {
                sao_set_rgba(cr, col);
                cairo_fill(cr);
            } else {
                sao_set_rgba(cr, pal->visor_orb_fill);
                cairo_fill_preserve(cr);
                sao_set_rgba(cr, pal->visor_stroke);
                cairo_set_line_width(cr, 1.6);
                cairo_stroke(cr);
            }
            sao_draw_icon(cr, v->settings.cats[c].icon,
                          (AugmaRect){ (int32_t)(ox - 12), (int32_t)(oy - 12), 24, 24 },
                          active ? SAO_WHITE : col);
        }
    }
    cairo_restore(cr);
}
