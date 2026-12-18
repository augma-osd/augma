#include "core/i18n.h"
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
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.setup_scan"));

    const char *tabs[4] = { _("normal.about.tuner"), _("normal.scan"), "HDMI", _("normal.welcome") };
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

            const char *friendly = v->scan_wizard.tuners[i].model[0]
                ? v->scan_wizard.tuners[i].model : v->scan_wizard.tuners[i].name;
            augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, pal->ink_primary,
                            (AugmaRect){ row.x + 16, row.y + 8, 420, 30 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, friendly);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ row.x + 16, row.y + 38, 460, 22 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, v->scan_wizard.tuners[i].device);

            const char *st = v->scan_wizard.tuners[i].online
                ? (v->scan_wizard.tuners[i].enabled ? _("normal.enabled") : _("normal.disabled")) : _("normal.offline");
            AugmaBadgeStyle bs = v->scan_wizard.tuners[i].online
                ? (v->scan_wizard.tuners[i].enabled ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL)
                : AUGMA_BADGE_ERR;
            double sw = norm_measure_badge(t, st);
            norm_draw_badge(t, cr, row.x + row.w - sw - 16, row.y + 17, 32.0, st, bs, pal);
        }
    } else if (v->scan_wizard.tab == 1) {
        /* Scan Progress & Channels */
        const char *band_disp = v->scan_wizard.band_summary[0]
            ? v->scan_wizard.band_summary
            : (v->scan_wizard.band[0] ? v->scan_wizard.band : "ALL");
        char status_line[192];
        if (v->scan_wizard.scanning) {
            snprintf(status_line, sizeof(status_line), _("normal.scan.progress"),
                     band_disp,
                     v->scan_wizard.current_ch[0] ? v->scan_wizard.current_ch : _("normal.preparing"),
                     v->scan_wizard.locked_count,
                     v->scan_wizard.eta_s > 0 ? v->scan_wizard.eta_s : 0);
        } else if (v->scan_wizard.syncing) {
            snprintf(status_line, sizeof(status_line), _("normal.scan.syncing"),
                     v->scan_wizard.current_ch[0] ? v->scan_wizard.current_ch : _("normal.waiting"),
                     v->scan_wizard.locked_count, v->scan_wizard.added_count);
        } else if (v->scan_wizard.has_error) {
            snprintf(status_line, sizeof(status_line), _("normal.error.detail"),
                     band_disp,
                     v->scan_wizard.error_msg[0] ? v->scan_wizard.error_msg : _("normal.scan.failed"));
        } else if (v->scan_wizard.completed) {
            snprintf(status_line, sizeof(status_line), _("normal.scan.complete"),
                     band_disp, v->scan_wizard.locked_count, v->scan_wizard.added_count);
        } else {
            snprintf(status_line, sizeof(status_line), _("normal.scan.channel_count"),
                     band_disp, v->scan_wizard.total_items);
        }
        augma_text_draw(&t->tc, cr, t->f_row_bold,
                        v->scan_wizard.has_error ? pal->status_err : pal->ink_primary,
                        (AugmaRect){ body.x, body.y, body.w - 110, 36 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, status_line);

        char pct[16];
        if (v->scan_wizard.syncing) augma_strlcpy(pct, _("normal.scan.sync_badge"), sizeof(pct));
        else snprintf(pct, sizeof(pct), "%d%%", v->scan_wizard.progress_pct);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->accent,
                        (AugmaRect){ body.x + body.w - 100, body.y, 100, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, pct);

        norm_draw_progress(cr, body.x, body.y + 44.0, body.w, 8.0,
                           (double)v->scan_wizard.progress_pct / 100.0,
                           (v->scan_wizard.completed && !v->scan_wizard.syncing) ? &pal->status_ok : NULL, pal);

        for (size_t i = 0; i < v->scan_wizard.n_items && i < 8; i++) {
            AugmaRect row = { body.x, body.y + 72 + (int32_t)i * 64, body.w, 58 };
            bool focused = !v->scan_wizard.nav_focused && !v->scan_wizard.scanning && !v->scan_wizard.syncing &&
                           (v->scan_wizard.scroll_offset + i == v->scan_wizard.ch_cursor);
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
    char btns[4][48];
    size_t n_btns = (v->scan_wizard.tab == 1) ? 4 : ((v->scan_wizard.tab == 0) ? 2 : 3);
    if (v->scan_wizard.tab == 0) {
        augma_strlcpy(btns[0], _("normal.next.scan"), sizeof(btns[0]));
        augma_strlcpy(btns[1], _("normal.close"), sizeof(btns[1]));
    } else if (v->scan_wizard.tab == 1) {
        if (v->scan_wizard.scanning) augma_strlcpy(btns[0], _("normal.abort"), sizeof(btns[0]));
        else if (v->scan_wizard.syncing) augma_strlcpy(btns[0], _("normal.mirakc.syncing"), sizeof(btns[0]));
        else if (v->scan_wizard.has_error) augma_strlcpy(btns[0], _("normal.retry"), sizeof(btns[0]));
        else if (v->scan_wizard.completed) augma_strlcpy(btns[0], _("normal.rerun"), sizeof(btns[0]));
        else augma_strlcpy(btns[0], _("normal.scan"), sizeof(btns[0]));

        const char *bd = v->scan_wizard.band_summary[0]
            ? v->scan_wizard.band_summary
            : (v->scan_wizard.band[0] ? v->scan_wizard.band : _("normal.none"));
        augma_strlcpy(btns[1], bd, sizeof(btns[1]));
        augma_strlcpy(btns[2], _("normal.back"), sizeof(btns[2]));
        augma_strlcpy(btns[3], _("normal.next.hdmi"), sizeof(btns[3]));
    } else if (v->scan_wizard.tab == 2) {
        augma_strlcpy(btns[0], _("normal.back.scan"), sizeof(btns[0]));
        augma_strlcpy(btns[1], _("normal.next.done"), sizeof(btns[1]));
        augma_strlcpy(btns[2], _("normal.close"), sizeof(btns[2]));
    } else {
        augma_strlcpy(btns[0], _("normal.back.hdmi"), sizeof(btns[0]));
        augma_strlcpy(btns[1], _("normal.tuner.manage"), sizeof(btns[1]));
        augma_strlcpy(btns[2], _("normal.start_viewing"), sizeof(btns[2]));
    }
    int32_t btn_gap = 14;
    int32_t btn_w = 190;
    if (n_btns == 4) btn_w = 210;
    int32_t total_w = (int32_t)n_btns * btn_w + (int32_t)(n_btns - 1) * btn_gap;
    int32_t start_x = r.x + r.w - 28 - total_w;
    for (size_t i = 0; i < n_btns; i++) {
        AugmaRect b = { start_x + (int32_t)i * (btn_w + btn_gap), r.y + r.h - 62, btn_w, 44 };
        bool focused = (v->scan_wizard.nav_focused || v->scan_wizard.tab == 3) &&
                       (i == v->scan_wizard.focus_row);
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
