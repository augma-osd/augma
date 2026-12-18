#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <stdio.h>
#include <string.h>

static void draw_wizard_row_card(cairo_t *cr, AugmaRect card, bool sel,
                                 const SaoPalette *pal, double radius) {
    cairo_save(cr);
    sao_round_rect(cr, card.x, card.y, card.w, card.h, radius);
    sao_set_rgba(cr, sel ? pal->focus_fill : pal->header_bg);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, sel ? pal->focus_stroke : pal->divider);
    cairo_set_line_width(cr, sel ? 2.2 : 1.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void sao_paint_scan_wizard(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_SCAN_WIZARD_RECT; /* { 240, 156, 1440, 768 } */
    const size_t step = v->scan_wizard.tab;  /* 0: tuner, 1: scan, 2: hdmi, 3: welcome */

    const bool wiz_busy = (step == 1 && (v->scan_wizard.scanning || v->scan_wizard.syncing));
    const bool wiz_err  = (step == 1 && v->scan_wizard.has_error);
    const bool wiz_done = (step == 3 || (step == 1 && v->scan_wizard.completed && !v->scan_wizard.syncing));
    AugmaColor hdr_col = wiz_err ? pal->status_err
        : (wiz_busy ? pal->accent_fill
        : (wiz_done ? pal->status_ok : pal->header_bg));
    AugmaColor border_col = wiz_err ? pal->status_err
        : (wiz_busy ? pal->focus_stroke
        : (wiz_done ? pal->status_ok : pal->panel_border));

    const bool light_hdr = !wiz_busy && !wiz_err && !wiz_done;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 82.0, pal, &hdr_col, &border_col);

    /* Header */
    AugmaColor hdr_ink = light_hdr ? pal->ink_primary : SAO_WHITE;
    const char *hdr_titles[4] = {
        _("sao.scan_wizard.header_tuner"),
        _("sao.scan_wizard.header_scan"),
        _("sao.scan_wizard.header_hdmi"),
        _("sao.scan_wizard.header_complete"),
    };
    const char *hdr_title = hdr_titles[step < 4 ? step : 0];
    augma_text_draw(&t->tc, cr, t->f_panel_hdr, hdr_ink,
                    (AugmaRect){ r.x + 32, r.y + 12, r.w - 280, 58 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hdr_title);

    char badge[32];
    if (step == 0) {
        snprintf(badge, sizeof(badge), "%zu TUNERS", v->scan_wizard.n_tuners);
    } else if (step == 1 && v->scan_wizard.scanning) {
        snprintf(badge, sizeof(badge), "%d%%", (int)v->scan_wizard.progress_pct);
    } else if (step == 1 && v->scan_wizard.syncing) {
        snprintf(badge, sizeof(badge), "%s", _("sao.scan.sync_badge"));
    } else if (step == 1 && v->scan_wizard.has_error) {
        snprintf(badge, sizeof(badge), "%s", _("sao.scan.error_badge"));
    } else if (step == 1 && v->scan_wizard.completed) {
        snprintf(badge, sizeof(badge), "DONE +%d", (int)v->scan_wizard.added_count);
    } else if (step == 1) {
        snprintf(badge, sizeof(badge), "%s", v->scan_wizard.band[0] ? v->scan_wizard.band : "NONE");
    } else if (step == 2) {
        snprintf(badge, sizeof(badge), "%s", _("sao.scan.hdmi_badge"));
    } else {
        snprintf(badge, sizeof(badge), "%s", _("sao.scan.ready_badge"));
    }
    double bw = sao_measure_badge(t, badge);
    double bx = r.x + r.w - 32.0 - bw;
    double by = r.y + 21.0;
    cairo_save(cr);
    sao_round_rect(cr, bx, by, bw, 40.0, 20.0);
    cairo_set_source_rgba(cr, 0.059, 0.090, 0.165, light_hdr ? 0.12 : 0.30);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, light_hdr ? 0.15 : 1.0, light_hdr ? 0.25 : 1.0,
                          light_hdr ? 0.40 : 1.0, 0.72);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    cairo_restore(cr);
    augma_text_draw(&t->tc, cr, t->f_badge, hdr_ink,
                    (AugmaRect){ (int32_t)bx, (int32_t)by, (int32_t)bw, 40 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, badge);

    /* Top Control & Step Progress Strip */
    AugmaRect top = { r.x + 36, r.y + 100, r.w - 72, 114 };
    cairo_save(cr);
    sao_round_rect(cr, top.x, top.y, top.w, top.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* 4-Step Breadcrumb */
    const char *const step_names[4] = {
        _("sao.scan_wizard.breadcrumb_tuner"), _("sao.scan_wizard.breadcrumb_scan"), _("sao.scan_wizard.breadcrumb_hdmi"), _("sao.scan_wizard.breadcrumb_complete")
    };
    int32_t sx = top.x + 24;
    for (size_t s = 0; s < 4; s++) {
        char slabel[40];
        snprintf(slabel, sizeof(slabel), "%s%s",
                 (s < step) ? "✓ " : "", step_names[s]);
        AugmaBadgeStyle bs = (s == step)
            ? AUGMA_BADGE_ACCENT
            : ((s < step) ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL);
        double sw = sao_measure_badge(t, slabel);
        sao_draw_badge(t, cr, sx, top.y + 12.0, 32.0, slabel, bs, pal);
        sx += (int32_t)sw + 14;
    }

    char count_txt[48];
    if (step == 0) {
        snprintf(count_txt, sizeof(count_txt), _("sao.scan_wizard.tuner_count"), v->scan_wizard.n_tuners);
    } else if (step == 1 && v->scan_wizard.total_items > 0) {
        size_t first = v->scan_wizard.scroll_offset + 1;
        size_t last = v->scan_wizard.scroll_offset + v->scan_wizard.n_items;
        snprintf(count_txt, sizeof(count_txt), "%zu-%zu / %zu ch",
                 first, last, v->scan_wizard.total_items);
    } else if (step == 1) {
        snprintf(count_txt, sizeof(count_txt), "0 ch");
    } else if (step == 2) {
        snprintf(count_txt, sizeof(count_txt), _("sao.scan_wizard.hdmi_count"), v->scan_wizard.n_hdmi_items);
    } else {
        snprintf(count_txt, sizeof(count_txt), "STEP 4 / 4");
    }
    augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_secondary,
                    (AugmaRect){ top.x + top.w - 240, top.y + 12, 216, 32 },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, count_txt);

    char line2[192];
    const char *band_disp = v->scan_wizard.band_summary[0]
        ? v->scan_wizard.band_summary
        : (v->scan_wizard.band[0] ? v->scan_wizard.band : _("sao.scan_wizard.band_unselected"));
    if (step == 0) {
        snprintf(line2, sizeof(line2),
                 _("sao.scan_wizard.tuner_summary"),
                 v->scan_wizard.tuner_summary[0] ? v->scan_wizard.tuner_summary : _("sao.scan_wizard.local_tuner"));
    } else if (step == 1 && v->scan_wizard.scanning) {
        snprintf(line2, sizeof(line2), _("sao.scan_wizard.scan_progress"),
                 band_disp,
                 v->scan_wizard.current_ch[0] ? v->scan_wizard.current_ch : _("sao.scan_wizard.scan_preparing"),
                 (int)v->scan_wizard.locked_count,
                 (int)(v->scan_wizard.eta_s > 0 ? v->scan_wizard.eta_s : 0));
    } else if (step == 1 && v->scan_wizard.syncing) {
        snprintf(line2, sizeof(line2), _("sao.scan_wizard.sync_progress"),
                 v->scan_wizard.current_ch[0] ? v->scan_wizard.current_ch : _("sao.scan_wizard.sync_waiting"),
                 (int)v->scan_wizard.locked_count,
                 (int)v->scan_wizard.added_count);
    } else if (step == 1 && v->scan_wizard.has_error) {
        snprintf(line2, sizeof(line2), _("sao.scan_wizard.scan_error"),
                 band_disp,
                 v->scan_wizard.error_msg[0] ? v->scan_wizard.error_msg : _("sao.scan_wizard.scan_failed"));
    } else if (step == 1 && v->scan_wizard.completed) {
        snprintf(line2, sizeof(line2), _("sao.scan_wizard.scan_complete"),
                 (int)v->scan_wizard.locked_count,
                 (int)v->scan_wizard.added_count,
                 v->scan_wizard.total_items);
    } else if (step == 1 && !v->scan_wizard.can_scan) {
        snprintf(line2, sizeof(line2),
                 _("sao.scan_wizard.no_enabled_tuners"));
    } else if (step == 1) {
        snprintf(line2, sizeof(line2), _("sao.scan_wizard.scan_target"),
                 band_disp,
                 v->scan_wizard.total_items);
    } else if (step == 2) {
        snprintf(line2, sizeof(line2),
                 _("sao.scan_wizard.scan_hint"));
    } else {
        snprintf(line2, sizeof(line2),
                 _("sao.scan_wizard.setup_complete"));
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ top.x + 24, top.y + 49, top.w - 48, 26 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, line2);

    /* Progress bar */
    double bar_x = top.x + 24;
    double bar_y = top.y + 84;
    double bar_w = top.w - 48;
    double bar_h = 14.0;
    double frac = 0.25;
    if (step == 0) frac = 0.25;
    else if (step == 1) frac = 0.25 + 0.25 * (v->scan_wizard.progress_pct / 100.0);
    else if (step == 2) frac = 0.75;
    else frac = 1.0;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    cairo_save(cr);
    sao_round_rect(cr, bar_x, bar_y, bar_w, bar_h, 7.0);
    sao_set_rgba(cr, pal->divider);
    cairo_fill(cr);
    if (frac > 0.005) {
        sao_round_rect(cr, bar_x, bar_y, bar_w * frac, bar_h, 7.0);
        sao_set_rgba(cr, (step == 3 || (step == 1 && v->scan_wizard.completed))
                     ? pal->status_ok : pal->accent_fill);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    /* Main Content Container */
    AugmaRect list_box = { r.x + 36, r.y + 230, r.w - 72, 376 };
    cairo_save(cr);
    sao_round_rect(cr, list_box.x, list_box.y, list_box.w, list_box.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);

    if (step == 0) {
        /* Step 1: Single-line Friendly-First Tuner List */
        if (v->scan_wizard.n_tuners == 0) {
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_muted,
                            list_box, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false,
                            _("sao.scan_wizard.no_tuners_found"));
        } else {
            for (size_t i = 0; i < v->scan_wizard.n_tuners && i < 5; i++) {
                AugmaRect card = { list_box.x + 14,
                                   list_box.y + 16 + (int32_t)i * 66,
                                   list_box.w - 28, 56 };
                bool sel = (!v->scan_wizard.nav_focused && v->scan_wizard.tuner_cursor == i);
                draw_wizard_row_card(cr, card, sel, pal, 11.0);

                const char *st_txt = !v->scan_wizard.tuners[i].online
                    ? _("sao.scan_wizard.tuner_offline") : (v->scan_wizard.tuners[i].enabled ? _("sao.scan_wizard.tuner_enabled") : _("sao.scan_wizard.tuner_disabled"));
                AugmaBadgeStyle st_style = !v->scan_wizard.tuners[i].online
                    ? AUGMA_BADGE_WARN
                    : (v->scan_wizard.tuners[i].enabled ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL);
                double sbw = sao_measure_badge(t, st_txt);
                sao_draw_badge(t, cr, card.x + card.w - 14.0 - sbw, card.y + 11.0, 34.0,
                               st_txt, st_style, pal);

                double pbw = 0.0;
                if (v->scan_wizard.tuners[i].pinned || v->scan_wizard.tuners[i].adapter_idx == 0) {
                    const char *ptxt = (v->scan_wizard.tuners[i].adapter_idx == 0) ? _("sao.scan_wizard.tuner_builtin") : _("sao.scan_wizard.tuner_pinned");
                    pbw = sao_measure_badge(t, ptxt);
                    sao_draw_badge(t, cr, card.x + card.w - 22.0 - sbw - pbw, card.y + 11.0, 34.0,
                                   ptxt, AUGMA_BADGE_NEUTRAL, pal);
                    pbw += 8.0;
                }

                double tbw = sao_measure_badge(t, v->scan_wizard.tuners[i].types);
                sao_draw_badge(t, cr, card.x + card.w - 22.0 - sbw - pbw - tbw, card.y + 11.0, 34.0,
                               v->scan_wizard.tuners[i].types, AUGMA_BADGE_ACCENT, pal);

                int32_t text_w = card.w - (int32_t)(sbw + pbw + tbw) - 48;
                int32_t model_w = 500;
                if (model_w > text_w - 180) model_w = text_w / 2;

                const char *friendly = v->scan_wizard.tuners[i].model[0]
                    ? v->scan_wizard.tuners[i].model : v->scan_wizard.tuners[i].name;
                augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                                (AugmaRect){ card.x + 16, card.y, model_w, card.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                                friendly);

                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                                (AugmaRect){ card.x + 28 + model_w, card.y,
                                             text_w - model_w - 12, card.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                                v->scan_wizard.tuners[i].device);
            }
        }
    } else if (step == 1) {
        /* Step 2: 2-Column Channel Scan List */
        if (v->scan_wizard.n_items == 0) {
            const char *empty_msg;
            if (v->scan_wizard.scanning) empty_msg = _("sao.scan_wizard.searching_channels");
            else if (v->scan_wizard.syncing) empty_msg = _("sao.scan_wizard.syncing_services");
            else if (v->scan_wizard.has_error && v->scan_wizard.error_msg[0]) empty_msg = v->scan_wizard.error_msg;
            else if (!v->scan_wizard.can_scan) empty_msg = _("sao.scan_wizard.no_enabled_tuners_step");
            else empty_msg = _("sao.scan_wizard.no_channels");
            augma_text_draw(&t->tc, cr, t->f_row,
                            v->scan_wizard.has_error ? pal->status_err : pal->ink_muted,
                            list_box, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, empty_msg);
        } else {
            int32_t col_w = (list_box.w - 40) / 2;
            for (size_t i = 0; i < v->scan_wizard.n_items && i < 12; i++) {
                int32_t col = (int32_t)(i % 2);
                int32_t r_idx = (int32_t)(i / 2);
                AugmaRect row = { list_box.x + 14 + col * (col_w + 12),
                                  list_box.y + 12 + r_idx * 59,
                                  col_w, 52 };
                bool ch_sel = (!v->scan_wizard.nav_focused &&
                               !v->scan_wizard.scanning &&
                               !v->scan_wizard.syncing &&
                               (v->scan_wizard.scroll_offset + i == v->scan_wizard.ch_cursor));
                draw_wizard_row_card(cr, row, ch_sel, pal, 10.0);

                double cbw = sao_measure_badge(t, v->scan_wizard.items[i].ch_label);
                if (cbw < 68.0) cbw = 68.0;
                sao_draw_badge(t, cr, row.x + 10.0, row.y + 9.0, 34.0,
                               v->scan_wizard.items[i].ch_label,
                               v->scan_wizard.items[i].hidden
                                   ? AUGMA_BADGE_NEUTRAL
                                   : (v->scan_wizard.items[i].is_new ? AUGMA_BADGE_OK : AUGMA_BADGE_ACCENT),
                               pal);

                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                                (AugmaRect){ row.x + 18 + (int32_t)cbw, row.y, 92, row.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true,
                                v->scan_wizard.items[i].freq_label);

                const char *st_txt = v->scan_wizard.items[i].status[0]
                    ? v->scan_wizard.items[i].status : "OK";
                double sbw = sao_measure_badge(t, st_txt);
                sao_draw_badge(t, cr, row.x + row.w - 10.0 - sbw, row.y + 9.0, 34.0,
                               st_txt,
                               v->scan_wizard.items[i].hidden
                                   ? AUGMA_BADGE_WARN
                                   : (v->scan_wizard.items[i].is_new ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL),
                               pal);

                int32_t name_x = row.x + 114 + (int32_t)cbw;
                int32_t name_w = row.w - (114 + (int32_t)cbw) - (int32_t)sbw - 18;
                if (name_w < 60) name_w = 60;
                augma_text_draw(&t->tc, cr, t->f_row_bold,
                                v->scan_wizard.items[i].hidden ? pal->ink_muted : pal->ink_primary,
                                (AugmaRect){ name_x, row.y, name_w, row.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                                v->scan_wizard.items[i].name);
            }
        }
    } else if (step == 2) {
        /* Step 3: HDMI & Output Settings */
        if (v->scan_wizard.n_hdmi_items == 0) {
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_muted,
                            list_box, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false,
                            _("sao.scan_wizard.no_hdmi_items"));
        } else {
            for (size_t i = 0; i < v->scan_wizard.n_hdmi_items && i < 6; i++) {
                AugmaRect card = { list_box.x + 14,
                                   list_box.y + 14 + (int32_t)i * 58,
                                   list_box.w - 28, 50 };
                bool sel = (!v->scan_wizard.nav_focused && v->scan_wizard.hdmi_cursor == i);
                draw_wizard_row_card(cr, card, sel, pal, 10.0);

                const char *val = v->scan_wizard.hdmi_items[i].value[0]
                    ? v->scan_wizard.hdmi_items[i].value : "--";
                double vbw = sao_measure_badge(t, val);
                if (vbw < 110.0) vbw = 110.0;
                sao_draw_badge(t, cr, card.x + card.w - 14.0 - vbw, card.y + 8.0, 34.0,
                               val,
                               v->scan_wizard.hdmi_items[i].editable ? AUGMA_BADGE_ACCENT : AUGMA_BADGE_NEUTRAL,
                               pal);

                int32_t lw = 420;
                int32_t hw = card.w - lw - (int32_t)vbw - 52;
                if (hw < 120) hw = 120;
                augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                                (AugmaRect){ card.x + 16, card.y, lw, card.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                                v->scan_wizard.hdmi_items[i].label);
                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                                (AugmaRect){ card.x + 28 + lw, card.y, hw, card.h },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                                v->scan_wizard.hdmi_items[i].hint);
            }
        }
    } else {
        /* Step 4: Welcome / Setup Complete */
        augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->ink_primary,
                        (AugmaRect){ list_box.x + 28, list_box.y + 18, list_box.w - 56, 46 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false,
                        _("sao.scan_wizard.welcome_complete"));

        const char *const sum_titles[3] = {
            _("sao.scan_wizard.summary_tuners"), _("sao.scan_wizard.summary_channels"), _("sao.scan_wizard.summary_hdmi")
        };
        const char *sum_vals[3] = {
            v->scan_wizard.welcome_tuner[0] ? v->scan_wizard.welcome_tuner : _("sao.scan_wizard.button_next_scan"),
            v->scan_wizard.welcome_ch[0]    ? v->scan_wizard.welcome_ch    : _("sao.scan_wizard.button_close"),
            v->scan_wizard.welcome_hdmi[0]  ? v->scan_wizard.welcome_hdmi  : _("sao.scan_wizard.button_cancel_scan"),
        };
        static const char *const sum_badges[3] = { "TUNER", "CHANNEL", "HDMI" };

        for (size_t i = 0; i < 3; i++) {
            AugmaRect row = { list_box.x + 48, list_box.y + 82 + (int32_t)i * 86,
                              list_box.w - 96, 72 };
            draw_wizard_row_card(cr, row, false, pal, 12.0);
            sao_draw_badge(t, cr, row.x + 18.0, row.y + 19.0, 34.0,
                           sum_badges[i], AUGMA_BADGE_OK, pal);
            augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                            (AugmaRect){ row.x + 148, row.y + 6, 260, row.h - 12 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, sum_titles[i]);
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                            (AugmaRect){ row.x + 410, row.y + 6, row.w - 430, row.h - 12 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, sum_vals[i]);
        }
    }

    /* Bottom Action Pills */
    char btn_labels[5][64];
    char btn_badges[5][24];
    AugmaBadgeStyle btn_bstyles[5];
    size_t n_btns = (step == 1) ? 4 : ((step == 0) ? 2 : 3);

    if (step == 0) {
        augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_syncing"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.next_badge"), sizeof(btn_badges[0]));
        btn_bstyles[0] = AUGMA_BADGE_OK;

        augma_strlcpy(btn_labels[1], _("sao.scan_wizard.button_retry"), sizeof(btn_labels[1]));
        augma_strlcpy(btn_badges[1], _("sao.scan.back_badge"), sizeof(btn_badges[1]));
        btn_bstyles[1] = AUGMA_BADGE_NEUTRAL;
    } else if (step == 1) {
        if (v->scan_wizard.scanning) {
            augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_rescan"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.stop_badge"), sizeof(btn_badges[0]));
            btn_bstyles[0] = AUGMA_BADGE_WARN;
        } else if (v->scan_wizard.syncing) {
            augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_scan"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.sync_badge"), sizeof(btn_badges[0]));
            btn_bstyles[0] = AUGMA_BADGE_ACCENT;
        } else if (v->scan_wizard.has_error) {
            augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_next_hdmi"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.retry_badge"), sizeof(btn_badges[0]));
            btn_bstyles[0] = AUGMA_BADGE_WARN;
        } else if (v->scan_wizard.completed) {
            augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_back_scan"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.rescan_badge"), sizeof(btn_badges[0]));
            btn_bstyles[0] = AUGMA_BADGE_ACCENT;
        } else {
            augma_strlcpy(btn_labels[0], _("sao.scan_wizard.button_next_complete"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], _("sao.scan.start_badge"), sizeof(btn_badges[0]));
            btn_bstyles[0] = v->scan_wizard.can_scan ? AUGMA_BADGE_OK : AUGMA_BADGE_NEUTRAL;
        }

        augma_strlcpy(btn_labels[1], band_disp, sizeof(btn_labels[1]));
        if (v->scan_wizard.completed && v->scan_wizard.has_next_band && v->scan_wizard.next_band[0]) {
            snprintf(btn_badges[1], sizeof(btn_badges[1]), _("sao.scan_wizard.button_back_hdmi"), v->scan_wizard.next_band);
        } else {
            augma_strlcpy(btn_badges[1], "BAND", sizeof(btn_badges[1]));
        }
        btn_bstyles[1] = AUGMA_BADGE_ACCENT;

        augma_strlcpy(btn_labels[2], _("sao.scan_wizard.button_manage_tuners"), sizeof(btn_labels[2]));
        augma_strlcpy(btn_badges[2], "PREV", sizeof(btn_badges[2]));
        btn_bstyles[2] = AUGMA_BADGE_NEUTRAL;

        augma_strlcpy(btn_labels[3], _("sao.scan_wizard.button_start_tv"), sizeof(btn_labels[3]));
        augma_strlcpy(btn_badges[3], "NEXT", sizeof(btn_badges[3]));
        btn_bstyles[3] = AUGMA_BADGE_OK;
    } else if (step == 2) {
        augma_strlcpy(btn_labels[0], _("sao.scan_wizard.hint_action"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], "PREV", sizeof(btn_badges[0]));
        btn_bstyles[0] = AUGMA_BADGE_NEUTRAL;

        augma_strlcpy(btn_labels[1], _("sao.scan_wizard.hint_complete"), sizeof(btn_labels[1]));
        augma_strlcpy(btn_badges[1], "NEXT", sizeof(btn_badges[1]));
        btn_bstyles[1] = AUGMA_BADGE_OK;

        augma_strlcpy(btn_labels[2], _("sao.scan_wizard.hint_navigation"), sizeof(btn_labels[2]));
        augma_strlcpy(btn_badges[2], "BACK", sizeof(btn_badges[2]));
        btn_bstyles[2] = AUGMA_BADGE_NEUTRAL;
    } else {
        augma_strlcpy(btn_labels[0], _("sao.scan_wizard.hint_tuners"), sizeof(btn_labels[0]));
        augma_strlcpy(btn_badges[0], "PREV", sizeof(btn_badges[0]));
        btn_bstyles[0] = AUGMA_BADGE_NEUTRAL;

        augma_strlcpy(btn_labels[1], _("sao.scan_wizard.hint_channels"), sizeof(btn_labels[1]));
        augma_strlcpy(btn_badges[1], "TUNER", sizeof(btn_badges[1]));
        btn_bstyles[1] = AUGMA_BADGE_ACCENT;

        augma_strlcpy(btn_labels[2], _("sao.scan_wizard.hint_items"), sizeof(btn_labels[2]));
        augma_strlcpy(btn_badges[2], "START TV", sizeof(btn_badges[2]));
        btn_bstyles[2] = AUGMA_BADGE_OK;
    }

    int32_t gap = 12;
    int32_t btn_w = (r.w - 72 - (int32_t)(n_btns - 1) * gap) / (int32_t)n_btns;
    for (size_t i = 0; i < n_btns; i++) {
        AugmaRect btn = { r.x + 36 + (int32_t)i * (btn_w + gap), r.y + 626, btn_w, 64 };
        bool focused = ((v->scan_wizard.nav_focused || step == 3) &&
                        v->scan_wizard.focus_row == i);
        draw_wizard_row_card(cr, btn, focused, pal, 14.0);

        double rbw = sao_measure_badge(t, btn_badges[i]);
        augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row,
                        pal->ink_primary,
                        (AugmaRect){ btn.x + 14, btn.y, btn.w - (int32_t)rbw - 28, btn.h },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, btn_labels[i]);

        sao_draw_badge(t, cr, btn.x + btn.w - 10.0 - rbw,
                       btn.y + (btn.h - 34.0) / 2.0, 34.0,
                       btn_badges[i], btn_bstyles[i], pal);
    }

    /* Footer hint */
    const char *hint;
    if (v->scan_wizard.action_open) {
        hint = _("sao.scan_wizard.action_select");
    } else if (v->scan_wizard.nav_focused || step == 3) {
        hint = (step == 3)
            ? _("sao.scan_wizard.modal_hint")
            : _("sao.scan_wizard.scan_complete_hint");
    } else if (step == 0) {
        hint = _("sao.scan_wizard.scan_channel_count");
    } else if (step == 1) {
        hint = _("sao.scan_wizard.scan_sync_status");
    } else {
        hint = _("sao.scan_wizard.scan_error_detail");
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ r.x + 36, r.y + r.h - 52, r.w - 72, 34 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, hint);

    /* Expanded Action Sheet Overlay */
    if (v->scan_wizard.action_open && v->scan_wizard.n_actions > 0) {
        cairo_save(cr);
        sao_round_rect(cr, r.x, r.y, r.w, r.h, SAO_RAD_MAIN);
        cairo_set_source_rgba(cr, 0.04, 0.07, 0.14, 0.42);
        cairo_fill(cr);
        cairo_restore(cr);

        size_t na = v->scan_wizard.n_actions;
        if (na > 8) na = 8;
        int32_t mw = 660;
        int32_t mh = 78 + (int32_t)na * 58 + 46;
        AugmaRect modal = {
            r.x + (r.w - mw) / 2,
            r.y + (r.h - mh) / 2,
            mw, mh
        };
        sao_draw_card(cr, modal, 16.0, 62.0, pal, &pal->header_bg, &pal->focus_stroke);

        const char *mtitle = v->scan_wizard.action_title[0]
            ? v->scan_wizard.action_title : _("sao.scan_wizard.scan_button_state");
        double abw = sao_measure_badge(t, "ACTION");
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ modal.x + 22, modal.y + 8, modal.w - (int32_t)abw - 48, 46 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, mtitle);
        sao_draw_badge(t, cr, modal.x + modal.w - 18.0 - abw, modal.y + 14.0, 34.0,
                       "ACTION", AUGMA_BADGE_ACCENT, pal);

        for (size_t i = 0; i < na; i++) {
            AugmaRect arow = { modal.x + 20, modal.y + 72 + (int32_t)i * 58, modal.w - 40, 50 };
            bool afoc = (v->scan_wizard.action_cursor == i);
            draw_wizard_row_card(cr, arow, afoc, pal, 10.0);

            char lbl[72];
            if (v->scan_wizard.actions[i].active && !v->scan_wizard.actions[i].disabled) {
                snprintf(lbl, sizeof(lbl), "✓ %s", v->scan_wizard.actions[i].label);
            } else {
                augma_strlcpy(lbl, v->scan_wizard.actions[i].label, sizeof(lbl));
            }

            AugmaBadgeStyle bs = AUGMA_BADGE_ACCENT;
            if (v->scan_wizard.actions[i].disabled ||
                strcmp(v->scan_wizard.actions[i].badge, "CLOSE") == 0) {
                bs = AUGMA_BADGE_NEUTRAL;
            } else if (v->scan_wizard.actions[i].active) {
                bs = AUGMA_BADGE_OK;
            } else if (v->scan_wizard.actions[i].danger) {
                bs = AUGMA_BADGE_WARN;
            }

            double rbw = sao_measure_badge(t, v->scan_wizard.actions[i].badge);
            AugmaColor ink = v->scan_wizard.actions[i].disabled ? pal->ink_muted : pal->ink_primary;
            augma_text_draw(&t->tc, cr, afoc ? t->f_row_bold : t->f_row, ink,
                            (AugmaRect){ arow.x + 16, arow.y, arow.w - (int32_t)rbw - 36, arow.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, lbl);
            sao_draw_badge(t, cr, arow.x + arow.w - 12.0 - rbw, arow.y + 8.0, 34.0,
                           v->scan_wizard.actions[i].badge, bs, pal);
        }

        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ modal.x + 20, modal.y + modal.h - 38, modal.w - 40, 28 },
                        AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false,
                        _("sao.scan_wizard.scan_footer_hint"));
    }
}
