#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <stdio.h>
#include <string.h>

/* Canonical SCREEN_TUNER_CONFLICT modal (BLUEPRINT §6.4b + #102 pixel spec) */
void sao_paint_conflict(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_CONFLICT_RECT; /* { 480, 280, 960, 480 } */

    bool high_prio = (v->conflict.holder_max_priority >= 2 || !v->conflict.force_allowed);
    AugmaColor hdr_col = high_prio ? pal->alert_hdr
                       : (pal->is_dark ? (AugmaColor){ 0.451, 0.255, 0.039, 0.94 }
                                       : (AugmaColor){ 0.961, 0.620, 0.043, 0.92 });
    AugmaColor border_col = high_prio ? pal->alert_stroke : pal->focus_stroke;

    sao_draw_card(cr, r, SAO_RAD_MAIN, 82.0, pal, &hdr_col, &border_col);

    /* Header (h=82px) */
    const char *hdr_title = high_prio
        ? _("sao.conflict.external_recording_locked")
        : _("sao.conflict.tuner_contention");
    augma_text_draw(&t->tc, cr, t->f_panel_hdr, SAO_WHITE,
                    (AugmaRect){ r.x + 32, r.y + 12, r.w - 240, 58 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hdr_title);

    char pbadge[32];
    snprintf(pbadge, sizeof(pbadge), "PRIO %d", (int)v->conflict.holder_max_priority);
    double pbw = sao_measure_badge(t, pbadge);
    double pbx = r.x + r.w - 32.0 - pbw;
    double pby = r.y + 21.0;
    cairo_save(cr);
    sao_round_rect(cr, pbx, pby, pbw, 40.0, 20.0);
    cairo_set_source_rgba(cr, 0.059, 0.090, 0.165, 0.30);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.82);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    cairo_restore(cr);
    augma_text_draw(&t->tc, cr, t->f_badge, SAO_WHITE,
                    (AugmaRect){ (int32_t)pbx, (int32_t)pby, (int32_t)pbw, 40 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, pbadge);

    /* Holder Info Slot */
    AugmaRect slot = { r.x + 36, r.y + 104, r.w - 72, 146 };
    cairo_save(cr);
    sao_round_rect(cr, slot.x, slot.y, slot.w, slot.h, SAO_RAD_CARD);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* 96x54 Station Logo Plate of holder's active service */
    sao_draw_logo_plate(t, cr, (AugmaRect){ slot.x + 24, slot.y + 46, 96, 54 },
                        SAO_RAD_LOGO_S, v->conflict.holder_logo,
                        v->conflict.holder_channel_type, "", pal);

    /* Holder Info Lines */
    char line1[160];
    snprintf(line1, sizeof(line1), _("sao.conflict.in_use_summary"),
             v->conflict.holder_agents[0] ? v->conflict.holder_agents : _("sao.conflict.external_client"),
             (int)v->conflict.holder_max_priority,
             v->conflict.holder_tuner[0] ? v->conflict.holder_tuner : "Tuner");
    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ slot.x + 142, slot.y + 22, slot.w - 166, 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, line1);

    char line2[192];
    const char *cur_txt = v->conflict.holder_service_text[0] ? v->conflict.holder_service_text : _("sao.conflict.current_channel");
    if (v->conflict.target.name[0]) {
        snprintf(line2, sizeof(line2), _("sao.conflict.current_route"),
                 cur_txt, v->conflict.target.network, v->conflict.target.number_text,
                 v->conflict.target.name);
    } else {
        snprintf(line2, sizeof(line2), _("sao.conflict.current_channel_short"), cur_txt);
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ slot.x + 142, slot.y + 78, slot.w - 166, 42 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, line2);

    /* Option Rows (x=508, y=480, w=904, up to 4 capsule rows x 54px pitch) */
    char opt_labels[4][128];
    char opt_badges[4][32];
    AugmaBadgeStyle opt_bstyle[4];
    bool opt_disabled[4] = { false, false, false, false };
    size_t n_opts = 0;

    /* Row 0: Force takeover */
    snprintf(opt_labels[n_opts], sizeof(opt_labels[n_opts]),
             _("sao.conflict.force_takeover"),
             (int)v->conflict.force_priority);
    if (!v->conflict.force_allowed) {
        augma_strlcpy(opt_badges[n_opts], _("sao.conflict.recording_protected"), sizeof(opt_badges[n_opts]));
        opt_bstyle[n_opts] = AUGMA_BADGE_ERR;
        opt_disabled[n_opts] = true;
    } else {
        augma_strlcpy(opt_badges[n_opts], _("sao.conflict.force_acquire"), sizeof(opt_badges[n_opts]));
        opt_bstyle[n_opts] = AUGMA_BADGE_WARN;
    }
    n_opts++;

    /* Row 1: Jump to current holder channel (zero disruption) */
    snprintf(opt_labels[n_opts], sizeof(opt_labels[n_opts]),
             _("sao.conflict.shared_channel"), cur_txt);
    augma_strlcpy(opt_badges[n_opts], _("sao.conflict.shared_viewing"), sizeof(opt_badges[n_opts]));
    opt_bstyle[n_opts] = AUGMA_BADGE_OK;
    n_opts++;

    /* Final Row: Cancel */
    augma_strlcpy(opt_labels[n_opts], _("sao.conflict.cancel_return"), sizeof(opt_labels[n_opts]));
    opt_badges[n_opts][0] = '\0';
    opt_bstyle[n_opts] = AUGMA_BADGE_NEUTRAL;
    n_opts++;

    for (size_t i = 0; i < n_opts; i++) {
        bool focused = (i == v->conflict.focus_row);
        int32_t oy = r.y + 276 + (int32_t)i * 80;
        AugmaRect row = { r.x + 36, oy, r.w - 72, 68 };

        cairo_save(cr);
        sao_round_rect(cr, row.x, row.y, row.w, row.h, 34.0);
        if (focused) {
            sao_set_rgba(cr, pal->focus_fill);
            cairo_fill_preserve(cr);
            sao_set_rgba(cr, pal->focus_stroke);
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

        if (focused) {
            augma_text_draw(&t->tc, cr, t->f_badge, pal->focus_stroke,
                            (AugmaRect){ row.x + 20, row.y, 28, row.h },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, "▶");
        }

        int32_t right_edge = row.x + row.w - 22;
        if (opt_badges[i][0]) {
            double bw = sao_measure_badge(t, opt_badges[i]);
            sao_draw_badge(t, cr, right_edge - bw, row.y + 15.0, 38.0,
                           opt_badges[i], opt_bstyle[i], pal);
            right_edge -= (int32_t)bw + 14;
        }

        AugmaColor fg = opt_disabled[i] ? pal->ink_muted
                      : (focused ? pal->ink_primary : pal->ink_secondary);
        augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, fg,
                        (AugmaRect){ row.x + 54, row.y, right_edge - (row.x + 54), row.h },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, opt_labels[i]);
    }

    /* Footer hint */
    const char *l_ok   = v->remote.labels.ok[0]   ? v->remote.labels.ok   : _("sao.conflict.ok");
    const char *l_back = v->remote.labels.back[0] ? v->remote.labels.back : _("sao.conflict.back");
    const char *l_exit = v->remote.labels.exit[0] ? v->remote.labels.exit : _("sao.conflict.exit");
    char footer[160];
    if (v->remote.caps & AUGMA_RCAP_EXIT) {
        snprintf(footer, sizeof(footer), _("sao.conflict.footer_with_exit"), l_ok, l_back, l_exit);
    } else {
        snprintf(footer, sizeof(footer), _("sao.conflict.footer_basic"), l_ok, l_back);
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ r.x + 36, r.y + r.h - 58, r.w - 72, 40 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, footer);
}
