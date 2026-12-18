#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <math.h>
#include <stdio.h>

static void draw_speaker_glyph(cairo_t *cr, double cx, double cy, double s,
                               int32_t level, bool muted, const SaoPalette *pal) {
    AugmaColor fg = muted ? pal->status_err
                          : (level > 0 ? pal->accent_sky : pal->ink_muted);

    cairo_save(cr);
    sao_set_rgba(cr, fg);
    cairo_set_line_width(cr, 2.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    /* Speaker body + cone */
    cairo_new_path(cr);
    cairo_move_to(cr, cx - s * 0.92, cy - s * 0.34);
    cairo_line_to(cr, cx - s * 0.44, cy - s * 0.34);
    cairo_line_to(cr, cx + s * 0.08, cy - s * 0.78);
    cairo_line_to(cr, cx + s * 0.08, cy + s * 0.78);
    cairo_line_to(cr, cx - s * 0.44, cy + s * 0.34);
    cairo_line_to(cr, cx - s * 0.92, cy + s * 0.34);
    cairo_close_path(cr);
    cairo_stroke(cr);

    if (muted) {
        /* Crisp cross slash on the right of the cone */
        double x0 = cx + s * 0.32;
        double x1 = cx + s * 0.94;
        double y0 = cy - s * 0.34;
        double y1 = cy + s * 0.34;
        cairo_set_line_width(cr, 2.8);
        cairo_move_to(cr, x0, y0);
        cairo_line_to(cr, x1, y1);
        cairo_move_to(cr, x1, y0);
        cairo_line_to(cr, x0, y1);
        cairo_stroke(cr);
    } else if (level > 0) {
        int arcs = (level >= 70) ? 3 : ((level >= 35) ? 2 : 1);
        static const double RADS[3] = { 0.38, 0.68, 0.98 };
        for (int i = 0; i < arcs; i++) {
            cairo_new_sub_path(cr);
            cairo_arc(cr, cx + s * 0.12, cy, s * RADS[i], -0.68, 0.68);
            cairo_stroke(cr);
        }
    }

    cairo_restore(cr);
}

void sao_paint_volume(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    if (!v || !v->volume.visible) return;
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_VOLUME_RECT;
    int32_t level = v->volume.level;
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    bool muted = v->volume.muted;

    /* Frosted SAO HUD card */
    const AugmaColor *bdr = muted ? &pal->status_err : NULL;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 0.0, pal, NULL, bdr);

    /* Left circular medallion orb (matching Settings rail aesthetic) */
    double orb_cx = r.x + 58.0;
    double orb_cy = r.y + r.h * 0.5;
    double orb_r  = 34.0;

    cairo_save(cr);
    cairo_new_path(cr);
    cairo_arc(cr, orb_cx, orb_cy, orb_r, 0.0, 2.0 * M_PI);
    sao_set_rgba(cr, muted ? pal->status_err_fill
                           : (level > 0 ? pal->accent_tint : pal->slot_recess));
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, muted ? pal->status_err
                           : (level > 0 ? pal->accent_sky : pal->divider));
    cairo_set_line_width(cr, 1.8);
    cairo_stroke(cr);
    cairo_restore(cr);

    draw_speaker_glyph(cr, orb_cx, orb_cy, 19.0, level, muted, pal);

    /* Content area to the right of the medallion */
    int32_t cx = r.x + 112;
    int32_t cw = r.w - 136;

    /* Label row: Japanese title + subtle English micro-tag */
    const char *jp_lbl = muted ? _("sao.volume.muted") : _("sao.volume.volume");
    const char *en_lbl = muted ? _("sao.volume.muted_badge") : _("sao.volume.volume_badge");
    AugmaColor title_col = muted ? pal->status_err : pal->ink_primary;
    AugmaColor sub_col   = muted ? pal->status_err : pal->ink_muted;

    augma_text_draw(&t->tc, cr, t->f_row_bold, title_col,
                    (AugmaRect){ cx, r.y + 18, 96, 40 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, jp_lbl);
    augma_text_draw(&t->tc, cr, t->f_small, sub_col,
                    (AugmaRect){ cx + 70, r.y + 21, 140, 36 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, en_lbl);

    /* Right-aligned numeric readout */
    char val_buf[16];
    if (muted) {
        snprintf(val_buf, sizeof(val_buf), "%s", _("sao.volume.mute"));
    } else {
        snprintf(val_buf, sizeof(val_buf), "%d%%", (int)level);
    }
    augma_text_draw(&t->tc, cr, t->f_panel_hdr,
                    muted ? pal->status_err : pal->ink_primary,
                    (AugmaRect){ cx + cw - 150, r.y + 14, 150, 48 },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, val_buf);

    /* Capsule gauge with 10% segment notches */
    double gx = (double)cx;
    double gy = (double)(r.y + 78);
    double gw = (double)cw;
    double gh = 20.0;
    double frac = (double)level / 100.0;

    if (muted) {
        /* Draw recessed empty track + faint ghost preview of saved volume */
        sao_capsule_gauge(cr, gx, gy, gw, gh, 0.0, 10, false, pal);
        if (level > 0) {
            double fw = gw * frac;
            if (fw < gh) fw = gh;
            cairo_save(cr);
            sao_round_rect(cr, gx, gy, gw, gh, gh * 0.5);
            cairo_clip(cr);
            sao_round_rect(cr, gx, gy, fw, gh, gh * 0.5);
            cairo_set_source_rgba(cr, pal->status_err.r, pal->status_err.g,
                                  pal->status_err.b, 0.28);
            cairo_fill(cr);
            cairo_restore(cr);
        }
    } else {
        sao_capsule_gauge(cr, gx, gy, gw, gh, frac, 10, false, pal);
    }
}
