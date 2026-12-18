#include "core/i18n.h"
#include "themes/normal/normal_style.h"
#include "util/qr.h"
#include <stdio.h>
#include <string.h>

static void paint_setting_value(NormalTheme *t, cairo_t *cr, AugmaRect rbox,
                                const AugmaViewSettingRow *row, bool focused,
                                const NormalPalette *pal) {
    bool danger = (row->flags & AUGMA_SETTING_F_DANGER) != 0;
    if (row->type == AUGMA_SET_TOGGLE) {
        bool on = (row->value_i != 0);
        norm_draw_toggle(cr, rbox.x + rbox.w - 64.0, rbox.y + (rbox.h - 26.0) * 0.5, on, pal);
        return;
    }
    if (row->type == AUGMA_SET_RANGE) {
        double frac = (row->max > row->min)
            ? (double)(row->value_i - row->min) / (double)(row->max - row->min)
            : 0.0;
        double gw = 140.0;
        double vw = augma_text_measure_width(&t->tc, t->f_small, row->value_text, true) + 8.0;
        double rx = rbox.x + rbox.w - 16.0;
        augma_text_draw(&t->tc, cr, t->f_small,
                        row->editing ? pal->accent : pal->ink_secondary,
                        (AugmaRect){ (int32_t)(rx - vw), rbox.y, (int32_t)vw, rbox.h },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, row->value_text);
        norm_draw_progress(cr, rx - vw - gw - 12.0, rbox.y + (rbox.h - 6.0) * 0.5,
                           gw, 6.0, frac, row->editing ? &pal->accent : NULL, pal);
        return;
    }
    if (row->type == AUGMA_SET_ENUM) {
        char buf[128];
        if (row->editing || focused)
            snprintf(buf, sizeof(buf), "‹ %s ›", row->value_text);
        else
            snprintf(buf, sizeof(buf), "%s", row->value_text);
        augma_text_draw(&t->tc, cr, row->editing ? t->f_row_bold : t->f_small,
                        (row->editing || focused) ? pal->accent : pal->ink_secondary,
                        (AugmaRect){ rbox.x + rbox.w - 280, rbox.y, 264, rbox.h },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, buf);
        return;
    }
    if (row->type == AUGMA_SET_ACTION) {
        const char *txt = row->value_text[0] ? row->value_text : "›";
        AugmaColor fg = danger ? pal->status_err : (focused ? pal->accent : pal->ink_muted);
        augma_text_draw(&t->tc, cr, t->f_small, fg,
                        (AugmaRect){ rbox.x + rbox.w - 220, rbox.y, 204, rbox.h },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, txt);
        return;
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ rbox.x + rbox.w - 260, rbox.y, 244, rbox.h },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, row->value_text);
}

void norm_paint_tools(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_TOOLS_RECT;
    if (!norm_clip_hits(t, r)) return;

    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);
    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ r.x + 18, r.y + 12, r.w - 36, 36 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.quick_tools"));
    norm_draw_divider(cr, r.x + 14, r.x + r.w - 14, r.y + 52.0, pal);

    for (size_t i = 0; i < v->tools.n_rows && i < 5; i++) {
        AugmaRect row = { r.x + 12, r.y + 62 + (int32_t)i * 76, r.w - 24, 70 };
        if (!norm_clip_hits(t, row)) continue;
        bool focused = (i == v->tools.focus_row);
        if (focused) {
            norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, false);
        } else if (i > 0 && (i - 1) != v->tools.focus_row) {
            norm_draw_divider(cr, row.x + 8, row.x + row.w - 8, row.y, pal);
        }
        augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, pal->ink_primary,
                        (AugmaRect){ row.x + 14, row.y, 220, row.h },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->tools.rows[i].label);
        augma_text_draw(&t->tc, cr, t->f_small, focused ? pal->accent : pal->ink_secondary,
                        (AugmaRect){ row.x + 230, row.y, row.w - 244, row.h },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, v->tools.rows[i].value_text);
    }

    norm_draw_divider(cr, r.x + 14, r.x + r.w - 14, r.y + r.h - 42.0, pal);
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ r.x + 16, r.y + r.h - 38, r.w - 32, 32 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.settings.nav"));
}

void norm_paint_settings(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect cat = NORM_SETTINGS_CAT;
    const AugmaRect sub = NORM_SETTINGS_SUB;

    /* Left Slim Category Rail */
    if (norm_clip_hits(t, cat)) {
        norm_draw_panel(cr, cat, NORM_RAD_PANEL, pal, NULL);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ cat.x + 18, cat.y + 12, cat.w - 36, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.settings"));
        norm_draw_divider(cr, cat.x + 14, cat.x + cat.w - 14, cat.y + 54.0, pal);

        for (size_t c = 0; c < v->settings.n_cats && c < AUGMA_CAT__COUNT; c++) {
            AugmaRect crow = { cat.x + 10, cat.y + 64 + (int32_t)c * 66, cat.w - 20, 60 };
            bool active = (c == v->settings.active_cat) && !v->settings.logout_focused;
            bool focused = active && v->settings.rail_focused;
            if (focused) {
                norm_draw_focus_row(cr, crow, NORM_RAD_ROW, pal, false);
            } else if (active) {
                cairo_save(cr);
                norm_round_rect(cr, crow.x, crow.y, crow.w, crow.h, NORM_RAD_ROW);
                norm_set_rgba(cr, pal->slot);
                cairo_fill(cr);
                cairo_restore(cr);
            }
            augma_text_draw(&t->tc, cr, active ? t->f_row_bold : t->f_row,
                            active ? pal->ink_primary : pal->ink_secondary,
                            (AugmaRect){ crow.x + 14, crow.y + 6, crow.w - 28, 28 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.cats[c].title);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ crow.x + 14, crow.y + 34, crow.w - 28, 22 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.cats[c].subtitle);
        }
    }

    /* Right Settings Content Panel */
    if (norm_clip_hits(t, sub)) {
        if (v->settings.about_card_open) {
            norm_paint_about(t, cr, v);
            return;
        }
        norm_draw_panel(cr, sub, NORM_RAD_PANEL, pal, NULL);

        const char *ctitle = (v->settings.active_cat < v->settings.n_cats)
            ? v->settings.cats[v->settings.active_cat].title : _("normal.settings");
        augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                        (AugmaRect){ sub.x + 22, sub.y + 12, sub.w - 140, 42 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ctitle);

        if (v->settings.total > 0) {
            char cnt[24];
            snprintf(cnt, sizeof(cnt), "%zu / %zu",
                     v->settings.first_index + v->settings.focus_row + 1, v->settings.total);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ sub.x + sub.w - 120, sub.y + 16, 98, 34 },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, cnt);
        }
        norm_draw_divider(cr, sub.x + 18, sub.x + sub.w - 18, sub.y + 60.0, pal);

        const int32_t row_y0 = sub.y + 68;
        const int32_t row_h = 92;
        for (size_t i = 0; i < v->settings.n_rows && i < 7; i++) {
            const AugmaViewSettingRow *row = &v->settings.rows[i];
            AugmaRect rbox = { sub.x + 14, row_y0 + (int32_t)i * row_h, sub.w - 28, row_h - 6 };
            if (!norm_clip_hits(t, rbox)) continue;

            bool focused = !v->settings.rail_focused && (i == v->settings.focus_row);
            bool danger = (row->flags & AUGMA_SETTING_F_DANGER) != 0;
            if (focused) {
                norm_draw_focus_row(cr, rbox, NORM_RAD_ROW, pal, danger);
            } else if (i > 0 && (i - 1) != v->settings.focus_row) {
                norm_draw_divider(cr, rbox.x + 10, rbox.x + rbox.w - 10, rbox.y, pal);
            }

            AugmaColor lcol = danger ? pal->status_err : pal->ink_primary;
            augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, lcol,
                            (AugmaRect){ rbox.x + 16, rbox.y + 10, rbox.w - 300, 34 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row->label);

            if (row->hint[0]) {
                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                                (AugmaRect){ rbox.x + 16, rbox.y + 46, rbox.w - 300, 28 },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row->hint);
            }
            paint_setting_value(t, cr, rbox, row, focused, pal);
        }

        /* Status Bar (if active) */
        if (v->settings.status.visible) {
            AugmaRect st = { sub.x + 18, sub.y + sub.h - 106, sub.w - 36, 48 };
            bool is_err = (v->settings.status.style == AUGMA_BADGE_ERR);
            norm_draw_panel(cr, st, NORM_RAD_ROW, pal,
                            is_err ? &pal->status_err : &pal->accent);
            augma_text_draw(&t->tc, cr, t->f_small,
                            is_err ? pal->status_err : pal->ink_primary,
                            (AugmaRect){ st.x + 14, st.y, st.w - 28, st.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.status.text);
        }

        /* Footer Hint */
        norm_draw_divider(cr, sub.x + 18, sub.x + sub.w - 18, sub.y + sub.h - 48.0, pal);
        const char *hint = v->settings.footer_hint[0]
            ? v->settings.footer_hint : _("normal.settings.nav");
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ sub.x + 20, sub.y + sub.h - 42, sub.w - 40, 34 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hint);
    }

    /* On-Screen Keyboard Overlay */
    if (v->settings.text_editing) {
        AugmaRect panel = { 460, 240, 1000, 560 };
        cairo_save(cr);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.55);
        cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_fill(cr);
        cairo_restore(cr);

        norm_draw_panel(cr, panel, NORM_RAD_PANEL, pal, &pal->accent);
        AugmaRect ibox = { panel.x + 24, panel.y + 22, panel.w - 48, 56 };
        cairo_save(cr);
        norm_round_rect(cr, ibox.x, ibox.y, ibox.w, ibox.h, NORM_RAD_ROW);
        norm_set_rgba(cr, pal->slot);
        cairo_fill(cr);
        cairo_restore(cr);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ ibox.x + 16, ibox.y, ibox.w - 32, ibox.h },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->settings.text_value);

        const char *keys = augma_osk_keys(v->settings.text_qwerty);
        size_t n_keys = strlen(keys);
        for (size_t k = 0; k < n_keys; k++) {
            int col = (int)(k % 10);
            int row = (int)(k / 10);
            AugmaRect kr = { panel.x + 24 + col * 96, panel.y + 98 + row * 68, 86, 58 };
            bool ksel = (k == v->settings.text_key);
            cairo_save(cr);
            norm_round_rect(cr, kr.x, kr.y, kr.w, kr.h, NORM_RAD_PILL);
            norm_set_rgba(cr, ksel ? pal->accent_solid : pal->slot);
            cairo_fill(cr);
            cairo_restore(cr);
            char ks[2] = { keys[k], '\0' };
            augma_text_draw(&t->tc, cr, t->f_row_bold,
                            ksel ? pal->ink_on_accent : pal->ink_primary,
                            kr, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, ks);
        }
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ panel.x + 24, panel.y + panel.h - 48, panel.w - 48, 34 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.input.confirm_close"));
    }

    /* QR Overlay */
    if (v->settings.qr_active) {
        AugmaRect panel = { 660, 230, 600, 620 };
        cairo_save(cr);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.55);
        cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_fill(cr);
        cairo_restore(cr);

        norm_draw_panel(cr, panel, NORM_RAD_PANEL, pal, &pal->accent);
        augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                        (AugmaRect){ panel.x + 24, panel.y + 18, panel.w - 48, 44 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, v->settings.qr_title);

        uint8_t mods[AUGMA_QR_MAX_SIZE * AUGMA_QR_MAX_SIZE];
        int qsz = 0;
        if (augma_qr_encode(v->settings.qr_text, mods, &qsz) && qsz > 0) {
            double box_sz = 360.0, quiet = 16.0;
            double cell = (box_sz - 2.0 * quiet) / (double)qsz;
            double qx = panel.x + (panel.w - box_sz) * 0.5;
            double qy = panel.y + 82.0;
            cairo_save(cr);
            norm_round_rect(cr, qx, qy, box_sz, box_sz, 10);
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
            cairo_restore(cr);
        }
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ panel.x + 24, panel.y + 465, panel.w - 48, 44 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, v->settings.qr_text);
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ panel.x + 24, panel.y + 530, panel.w - 48, 40 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.input.close"));
    }
}
