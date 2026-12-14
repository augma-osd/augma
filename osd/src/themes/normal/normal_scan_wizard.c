#include "themes/normal/normal_style.h"
#include <stdio.h>
#include <string.h>

void norm_paint_scan_wizard(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_SCAN_RECT;
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);

    /* Header + Tabs */
    augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                    (AugmaRect){ r.x + 28, r.y + 16, 360, 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, "セットアップ / スキャン");

    const char *tabs[4] = { "チューナー", "スキャン", "HDMI", "ようこそ" };
    double tx = r.x + r.w - 28.0;
    for (size_t idx = 4; idx > 0; idx--) {
        size_t i = idx - 1;
        double tw = augma_text_measure_width(&t->tc, t->f_badge, tabs[i], false) + 24.0;
        tx -= tw;
        bool active = (i == v->scan_wizard.tab);
        if (active) {
            cairo_save(cr);
            norm_round_rect(cr, tx, r.y + 20.0, tw, 36.0, NORM_RAD_PILL);
            norm_set_rgba(cr, pal->accent_solid);
            cairo_fill(cr);
            cairo_restore(cr);
        }
        augma_text_draw(&t->tc, cr, t->f_badge,
                        active ? pal->ink_on_accent : pal->ink_muted,
                        (AugmaRect){ (int32_t)tx, r.y + 20, (int32_t)tw, 36 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, tabs[i]);
        tx -= 8.0;
    }

    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + 72.0, pal);

    const AugmaRect body = { r.x + 28, r.y + 88, r.w - 56, r.h - 176 };

    if (v->scan_wizard.tab == 0) {
        /* Tuner Manager */
        for (size_t i = 0; i < v->scan_wizard.n_tuners && i < 8; i++) {
            AugmaRect row = { body.x, body.y + (int32_t)i * 72, body.w, 66 };
            bool focused = !v->scan_wizard.nav_focused && (i == v->scan_wizard.tuner_cursor);
            if (focused) norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, false);
            else if (i > 0) norm_draw_divider(cr, row.x + 8, row.x + row.w - 8, row.y, pal);

            augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, pal->ink_primary,
                            (AugmaRect){ row.x + 16, row.y + 8, 420, 30 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.tuners[i].name);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ row.x + 16, row.y + 38, 460, 22 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->scan_wizard.tuners[i].model);

            const char *st = v->scan_wizard.tuners[i].online
                ? (v->scan_wizard.tuners[i].enabled ? "有効" : "無効") : "オフライン";
            AugmaBadgeStyle bs = v->scan_wizard.tuners[i].online
                ? (v->scan_wizard.tuners[i].enabled ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL)
                : AUGMA_BADGE_ERR;
            double sw = norm_measure_badge(t, st);
            norm_draw_badge(t, cr, row.x + row.w - sw - 16, row.y + 17, 32.0, st, bs, pal);
        }
    } else if (v->scan_wizard.tab == 1) {
        /* Scan Progress & Channels */
        char status_line[160];
        snprintf(status_line, sizeof(status_line), "%s · %s (検出 %d / 追加 %d)",
                 v->scan_wizard.band[0] ? v->scan_wizard.band : "ALL",
                 v->scan_wizard.current_ch[0] ? v->scan_wizard.current_ch : "待機中",
                 v->scan_wizard.locked_count, v->scan_wizard.added_count);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ body.x, body.y, body.w - 100, 36 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, status_line);

        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", v->scan_wizard.progress_pct);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->accent,
                        (AugmaRect){ body.x + body.w - 90, body.y, 90, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, pct);

        norm_draw_progress(cr, body.x, body.y + 44.0, body.w, 8.0,
                           (double)v->scan_wizard.progress_pct / 100.0,
                           v->scan_wizard.completed ? &pal->status_ok : NULL, pal);

        for (size_t i = 0; i < v->scan_wizard.n_items && i < 8; i++) {
            AugmaRect row = { body.x, body.y + 72 + (int32_t)i * 64, body.w, 58 };
            bool focused = !v->scan_wizard.nav_focused && (i == v->scan_wizard.ch_cursor);
            if (focused) norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, false);
            else if (i > 0) norm_draw_divider(cr, row.x + 8, row.x + row.w - 8, row.y, pal);

            augma_text_draw(&t->tc, cr, t->f_row_bold, pal->accent,
                            (AugmaRect){ row.x + 14, row.y, 110, row.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->scan_wizard.items[i].ch_label);
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_primary,
                            (AugmaRect){ row.x + 130, row.y, body.w - 300, row.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.items[i].name);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ row.x + body.w - 160, row.y, 144, row.h },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.items[i].status);
        }
    } else if (v->scan_wizard.tab == 2) {
        /* HDMI */
        for (size_t i = 0; i < v->scan_wizard.n_hdmi_items && i < 8; i++) {
            AugmaRect row = { body.x, body.y + (int32_t)i * 72, body.w, 66 };
            bool focused = !v->scan_wizard.nav_focused && (i == v->scan_wizard.hdmi_cursor);
            if (focused) norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, false);
            else if (i > 0) norm_draw_divider(cr, row.x + 8, row.x + row.w - 8, row.y, pal);

            augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                            (AugmaRect){ row.x + 16, row.y, 380, row.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.hdmi_items[i].label);
            augma_text_draw(&t->tc, cr, t->f_row, focused ? pal->accent : pal->ink_secondary,
                            (AugmaRect){ row.x + 410, row.y, row.w - 426, row.h },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, v->scan_wizard.hdmi_items[i].value);
        }
    } else {
        /* Welcome */
        const char *lines[3] = {
            v->scan_wizard.welcome_tuner,
            v->scan_wizard.welcome_ch,
            v->scan_wizard.welcome_hdmi,
        };
        for (size_t i = 0; i < 3; i++) {
            if (!lines[i][0]) continue;
            AugmaRect row = { body.x, body.y + 40 + (int32_t)i * 96, body.w, 80 };
            norm_draw_divider(cr, row.x, row.x + row.w, row.y + row.h, pal);
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_primary,
                            row, AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 2, false, lines[i]);
        }
    }

    /* Bottom Action Buttons */
    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + r.h - 76.0, pal);
    const char *btns[3] = { "スキャン開始 / 停止", "次へ", "閉じる" };
    for (size_t i = 0; i < 3; i++) {
        AugmaRect b = { r.x + r.w - 560 + (int32_t)i * 180, r.y + r.h - 62, 166, 44 };
        bool focused = v->scan_wizard.nav_focused && (i == v->scan_wizard.focus_row);
        cairo_save(cr);
        norm_round_rect(cr, b.x, b.y, b.w, b.h, NORM_RAD_ROW);
        norm_set_rgba(cr, focused ? pal->accent_solid : pal->slot);
        cairo_fill(cr);
        cairo_restore(cr);
        augma_text_draw(&t->tc, cr, t->f_small, focused ? pal->ink_on_accent : pal->ink_primary,
                        b, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, btns[i]);
    }

    /* Action Sheet Overlay */
    if (v->scan_wizard.action_open) {
        AugmaRect modal = { 640, 260, 640, 520 };
        cairo_save(cr);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.55);
        cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_fill(cr);
        cairo_restore(cr);

        norm_draw_panel(cr, modal, NORM_RAD_PANEL, pal, &pal->accent);
        augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                        (AugmaRect){ modal.x + 24, modal.y + 18, modal.w - 48, 42 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.action_title);
        norm_draw_divider(cr, modal.x + 20, modal.x + modal.w - 20, modal.y + 68.0, pal);

        for (size_t i = 0; i < v->scan_wizard.n_actions && i < 6; i++) {
            AugmaRect arow = { modal.x + 18, modal.y + 82 + (int32_t)i * 64, modal.w - 36, 56 };
            bool sel = (i == v->scan_wizard.action_cursor);
            if (sel) norm_draw_focus_row(cr, arow, NORM_RAD_ROW, pal, v->scan_wizard.actions[i].danger);
            augma_text_draw(&t->tc, cr, sel ? t->f_row_bold : t->f_row,
                            v->scan_wizard.actions[i].danger ? pal->status_err : pal->ink_primary,
                            (AugmaRect){ arow.x + 16, arow.y, arow.w - 140, arow.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->scan_wizard.actions[i].label);
            if (v->scan_wizard.actions[i].badge[0]) {
                double bw = norm_measure_badge(t, v->scan_wizard.actions[i].badge);
                norm_draw_badge(t, cr, arow.x + arow.w - bw - 14, arow.y + 12, 32.0,
                                v->scan_wizard.actions[i].badge, AUGMA_BADGE_NEUTRAL, pal);
            }
        }
    }
}
