#include "themes/sao/sao_style.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void sao_set_rgba(cairo_t *cr, AugmaColor c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

void sao_round_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (r < 0.0) r = 0.0;
    if (r > w * 0.5) r = w * 0.5;
    if (r > h * 0.5) r = h * 0.5;
    const double pi2 = M_PI * 0.5;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r,     r, -pi2, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0,  pi2);
    cairo_arc(cr, x + r,     y + h - r, r, pi2,  M_PI);
    cairo_arc(cr, x + r,     y + r,     r, M_PI, M_PI + pi2);
    cairo_close_path(cr);
}

void sao_draw_card(cairo_t *cr, AugmaRect r, double radius, double header_h,
                   const SaoPalette *pal, const AugmaColor *override_hdr,
                   const AugmaColor *override_border) {
    cairo_save(cr);

    /* Soft outer shadow ring (strictly +2px, inside 3px padded bounds!) */
    sao_round_rect(cr, r.x - 1.0, r.y - 0.5, r.w + 2.0, r.h + 2.0, radius + 1.0);
    sao_set_rgba(cr, pal->outer_shadow);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    /* Frosted 2-stop glass fill */
    sao_round_rect(cr, r.x, r.y, r.w, r.h, radius);
    cairo_pattern_t *pat = cairo_pattern_create_linear(r.x, r.y, r.x, r.y + r.h);
    cairo_pattern_add_color_stop_rgba(pat, 0.0,
        pal->panel_top.r, pal->panel_top.g, pal->panel_top.b, pal->panel_top.a);
    cairo_pattern_add_color_stop_rgba(pat, 1.0,
        pal->panel_bot.r, pal->panel_bot.g, pal->panel_bot.b, pal->panel_bot.a);
    cairo_set_source(cr, pat);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(pat);

    if (header_h > 0.0) {
        cairo_save(cr);
        cairo_clip_preserve(cr);
        cairo_new_path(cr);
        AugmaColor hcol = override_hdr ? *override_hdr : pal->header_bg;
        sao_set_rgba(cr, hcol);
        cairo_rectangle(cr, r.x, r.y, r.w, header_h);
        cairo_fill(cr);

        sao_set_rgba(cr, pal->divider);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, r.x, r.y + header_h - 0.5);
        cairo_line_to(cr, r.x + r.w, r.y + header_h - 0.5);
        cairo_stroke(cr);
        cairo_restore(cr);
    }

    /* Crisp rim stroke */
    AugmaColor bcol = override_border ? *override_border : pal->panel_border;
    sao_set_rgba(cr, bcol);
    cairo_set_line_width(cr, override_border ? 1.6 : 1.2);
    cairo_stroke(cr);

    cairo_restore(cr);
}

void sao_draw_divider(cairo_t *cr, double x1, double x2, double y, const SaoPalette *pal) {
    cairo_save(cr);
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x1 + 6.0, y);
    cairo_line_to(cr, x2 - 6.0, y);
    cairo_stroke(cr);

    sao_set_rgba(cr, pal->accent_sky);
    cairo_arc(cr, x1 + 2.5, y, 2.2, 0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_arc(cr, x2 - 2.5, y, 2.2, 0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_restore(cr);
}

void sao_capsule_gauge(cairo_t *cr, double x, double y, double w, double h,
                       double frac, int segments, bool warn_style, const SaoPalette *pal) {
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    double rad = h * 0.5;

    cairo_save(cr);
    sao_round_rect(cr, x, y, w, h, rad);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);

    cairo_save(cr);
    cairo_clip_preserve(cr);
    cairo_new_path(cr);

    if (frac > 0.005) {
        double fw = w * frac;
        if (fw < h) fw = h;
        sao_round_rect(cr, x, y, fw, h, rad);
        cairo_pattern_t *pat = cairo_pattern_create_linear(x, y, x + w, y);
        if (warn_style) {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 0.961, 0.620, 0.043, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 1.0, 0.984, 0.749, 0.141, 1.0);
        } else {
            cairo_pattern_add_color_stop_rgba(pat, 0.0,
                SAO_GAUGE_START.r, SAO_GAUGE_START.g, SAO_GAUGE_START.b, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 1.0,
                SAO_GAUGE_END.r, SAO_GAUGE_END.g, SAO_GAUGE_END.b, 1.0);
        }
        cairo_set_source(cr, pat);
        cairo_fill(cr);
        cairo_pattern_destroy(pat);

        /* Subtle 10% tick notches */
        if (segments > 1) {
            cairo_set_source_rgba(cr, pal->is_dark ? 0.04 : 1.0, pal->is_dark ? 0.07 : 1.0,
                                  pal->is_dark ? 0.14 : 1.0, pal->is_dark ? 0.40 : 0.45);
            cairo_set_line_width(cr, 1.0);
            for (int i = 1; i < segments; i++) {
                double sx = x + w * ((double)i / (double)segments);
                if (sx >= x + fw - rad) break;
                cairo_move_to(cr, sx, y);
                cairo_line_to(cr, sx, y + h);
                cairo_stroke(cr);
            }
        }

        /* Crisp white circular end-cap dot */
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
        cairo_arc(cr, x + fw - rad, y + rad, rad * 0.52, 0, 2.0 * M_PI);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    /* Subtle rim */
    sao_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

double sao_measure_badge(SaoTheme *t, const char *label) {
    if (!label || !label[0]) return 0.0;
    double tw = augma_text_measure_width(&t->tc, t->f_badge, label, true);
    return ceil(tw) + 28.0;
}

double sao_draw_badge(SaoTheme *t, cairo_t *cr, double x, double y, double h,
                      const char *label, AugmaBadgeStyle style, const SaoPalette *pal) {
    if (!label || !label[0]) return 0.0;
    double w = sao_measure_badge(t, label);
    AugmaColor fill, border, fg;

    switch (style) {
    case AUGMA_BADGE_ACCENT:
        fill   = pal->accent_tint;
        border = pal->accent_sky;
        fg     = pal->accent_sky;
        break;
    case AUGMA_BADGE_OK:
        fill   = pal->status_ok_fill;
        border = pal->status_ok;
        fg     = pal->status_ok;
        break;
    case AUGMA_BADGE_WARN:
        fill   = pal->status_warn_fill;
        border = pal->status_warn;
        fg     = pal->status_warn;
        break;
    case AUGMA_BADGE_ERR:
        fill   = pal->status_err_fill;
        border = pal->status_err;
        fg     = pal->status_err;
        break;
    default:
        fill   = pal->slot_recess;
        border = pal->divider;
        fg     = pal->ink_secondary;
        break;
    }

    cairo_save(cr);
    sao_round_rect(cr, x, y, w, h, h * 0.5);
    sao_set_rgba(cr, fill);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, border);
    cairo_set_line_width(cr, 1.1);
    cairo_stroke(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_badge, fg,
                    (AugmaRect){ (int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, label);
    return w;
}

double sao_draw_remote_key(SaoTheme *t, cairo_t *cr, double x, double y, double h,
                           const char *key_text, bool focused, const SaoPalette *pal) {
    if (!key_text || !key_text[0]) return 0.0;
    double w = (strlen(key_text) > 1) ? 46.0 : 36.0;
    cairo_save(cr);
    sao_round_rect(cr, x, y, w, h, 8.0);
    if (focused) {
        sao_set_rgba(cr, pal->focus_bar);
        cairo_fill(cr);
    } else {
        sao_set_rgba(cr, pal->accent_tint);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->accent_sky);
        cairo_set_line_width(cr, 1.1);
        cairo_stroke(cr);
    }
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_badge,
                    focused ? SAO_WHITE : pal->accent_sky,
                    (AugmaRect){ (int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, key_text);
    return w;
}

bool sao_band_color(const char *band, AugmaColor *out) {
    if (!band || !out) return false;
    if (strcmp(band, "GR") == 0 || strcmp(band, "GR-ALT") == 0) { *out = SAO_KEY_BLUE; return true; }
    if (strcmp(band, "BS") == 0) { *out = SAO_KEY_RED; return true; }
    if (strcmp(band, "CS") == 0 || strcmp(band, "SKY") == 0) { *out = SAO_KEY_GREEN; return true; }
    if (strcmp(band, "BS4K") == 0 || strcmp(band, "CS4K") == 0) { *out = SAO_KEY_YELLOW; return true; }
    return false;
}

AugmaColor sao_category_color(AugmaSettingCategory kind) {
    switch (kind) {
    case AUGMA_CAT_DISPLAY:   return (AugmaColor){ 0.055, 0.647, 0.914, 1.00 }; /* #0EA5E9 Sky */
    case AUGMA_CAT_AUDIO:     return (AugmaColor){ 0.957, 0.247, 0.369, 1.00 }; /* #F43F5E Rose */
    case AUGMA_CAT_TUNER:     return (AugmaColor){ 0.063, 0.725, 0.506, 1.00 }; /* #10B981 Emerald */
    case AUGMA_CAT_SOURCES:   return (AugmaColor){ 0.024, 0.714, 0.831, 1.00 }; /* #06B6D4 Cyan */
    case AUGMA_CAT_SMARTCARD: return (AugmaColor){ 0.961, 0.620, 0.043, 1.00 }; /* #F59E0B Amber */
    case AUGMA_CAT_SYSTEM:    return (AugmaColor){ 0.388, 0.400, 0.945, 1.00 }; /* #6366F1 Indigo */
    case AUGMA_CAT_NETWORK:   return (AugmaColor){ 0.961, 0.620, 0.043, 1.00 }; /* #F59E0B Amber */
    case AUGMA_CAT_PLUGIN:    return (AugmaColor){ 0.925, 0.282, 0.600, 1.00 }; /* #EC4899 Pink */
    case AUGMA_CAT_ABOUT:     return (AugmaColor){ 0.545, 0.361, 0.965, 1.00 }; /* #8B5CF6 Violet */
    default:                  return (AugmaColor){ 0.055, 0.647, 0.914, 1.00 };
    }
}

/* ARIB Station Logo Plate: full-bleed rounded clip with hairline rim when logo_surf != NULL,
 * band-tinted monogram fallback plate when logo_surf == NULL. */
void sao_draw_logo_plate(SaoTheme *t, cairo_t *cr, AugmaRect r, double radius,
                         void *logo_surf_ptr, const char *band, const char *number_text,
                         const SaoPalette *pal) {
    cairo_surface_t *logo_surf = logo_surf_ptr;
    cairo_save(cr);

    if (logo_surf && cairo_surface_status(logo_surf) == CAIRO_STATUS_SUCCESS) {
        int lw = cairo_image_surface_get_width(logo_surf);
        int lh = cairo_image_surface_get_height(logo_surf);
        if (lw > 0 && lh > 0) {
            double sc_x = (double)r.w / (double)lw;
            double sc_y = (double)r.h / (double)lh;
            double sc = sc_x < sc_y ? sc_x : sc_y;
            double dw = (double)lw * sc;
            double dh = (double)lh * sc;
            double dx = (double)r.x + ((double)r.w - dw) * 0.5;
            double dy = (double)r.y + ((double)r.h - dh) * 0.5;

            cairo_save(cr);
            sao_round_rect(cr, dx, dy, dw, dh, radius);
            cairo_clip(cr);
            cairo_translate(cr, dx, dy);
            cairo_scale(cr, sc, sc);
            cairo_set_source_surface(cr, logo_surf, 0, 0);
            cairo_pattern_t *pat = cairo_get_source(cr);
            cairo_pattern_set_filter(pat, CAIRO_FILTER_GOOD);
            cairo_pattern_set_extend(pat, CAIRO_EXTEND_PAD);
            cairo_paint(cr);
            cairo_restore(cr);

            double ir = radius > 0.5 ? radius - 0.5 : 0.0;
            sao_round_rect(cr, dx + 0.5, dy + 0.5, dw - 1.0, dh - 1.0, ir);
            if (pal && pal->is_dark) {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
            } else {
                cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.08);
            }
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);
            cairo_restore(cr);
            return;
        }
    }

    /* Clean band-tinted monogram fallback inside the exact same slot (zero layout jump) */
    sao_round_rect(cr, r.x, r.y, r.w, r.h, radius);
    cairo_set_source_rgba(cr, 0.980, 0.988, 1.000, 0.96);
    cairo_fill_preserve(cr);

    AugmaColor bcol = { 0.055, 0.647, 0.914, 1.00 };
    sao_band_color(band, &bcol);
    cairo_save(cr);
    cairo_clip_preserve(cr);
    cairo_new_path(cr);
    cairo_set_source_rgba(cr, bcol.r, bcol.g, bcol.b, 0.16);
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, bcol.r, bcol.g, bcol.b, 0.95);
    cairo_rectangle(cr, r.x, r.y, 4.0, r.h);
    cairo_fill(cr);
    cairo_restore(cr);

    const char *mono = (number_text && number_text[0]) ? number_text
                     : (band && band[0]) ? band : "TV";
    augma_text_draw(&t->tc, cr, r.h >= 60 ? t->f_header : t->f_badge,
                    (AugmaColor){ 0.059, 0.090, 0.165, 1.00 },
                    (AugmaRect){ r.x + 4, r.y, r.w - 6, r.h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, mono);

    /* Subtle porcelain border */
    sao_round_rect(cr, r.x, r.y, r.w, r.h, radius);
    cairo_set_source_rgba(cr, 0.580, 0.639, 0.722, 0.42);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

/* Canonical 4-Facet Split-Diamond AUGMA Emblem (#83 §2.1, Movie Image 1) */
void sao_draw_augma_diamond(cairo_t *cr, double cx, double cy, double w, double h, bool is_dark) {
    double hw = w * 0.5;
    double hh = h * 0.5;
    double seam = (w >= 60.0) ? 3.5 : 1.4;

    /* Outer rounded-side diamond path */
    cairo_save(cr);
    cairo_new_sub_path(cr);
    cairo_move_to(cr, cx, cy - hh);
    cairo_curve_to(cr, cx + hw * 0.65, cy - hh * 0.35, cx + hw, cy - hh * 0.18, cx + hw, cy);
    cairo_curve_to(cr, cx + hw, cy + hh * 0.18, cx + hw * 0.65, cy + hh * 0.35, cx, cy + hh);
    cairo_curve_to(cr, cx - hw * 0.65, cy + hh * 0.35, cx - hw, cy + hh * 0.18, cx - hw, cy);
    cairo_curve_to(cr, cx - hw, cy - hh * 0.18, cx - hw * 0.65, cy - hh * 0.35, cx, cy - hh);
    cairo_close_path(cr);
    cairo_clip(cr);

    /* 4 facets: TL inner (#486B86), BL outer (#8FA3B5), TR outer (#9EB2C3), BR inner (#758EA6) */
    /* Left half base: BL outer */
    cairo_set_source_rgb(cr, 0.561, 0.639, 0.710);
    cairo_rectangle(cr, cx - hw - 2, cy - hh - 2, hw + 2, h + 4);
    cairo_fill(cr);

    /* TL inner facet (above 45-deg fold) */
    cairo_move_to(cr, cx, cy - hh - 2);
    cairo_line_to(cr, cx, cy + hh * 0.22);
    cairo_line_to(cr, cx - hw - 2, cy - hh * 0.25);
    cairo_line_to(cr, cx - hw - 2, cy - hh - 2);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 0.282, 0.420, 0.525);
    cairo_fill(cr);

    /* Right half base: TR outer */
    cairo_set_source_rgb(cr, 0.620, 0.698, 0.765);
    cairo_rectangle(cr, cx, cy - hh - 2, hw + 2, h + 4);
    cairo_fill(cr);

    /* BR inner facet (below 45-deg fold) */
    cairo_move_to(cr, cx, cy - hh * 0.18);
    cairo_line_to(cr, cx + hw + 2, cy + hh * 0.28);
    cairo_line_to(cr, cx + hw + 2, cy + hh + 2);
    cairo_line_to(cr, cx, cy + hh + 2);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 0.459, 0.557, 0.651);
    cairo_fill(cr);

    /* Crisp negative-space fold seams */
    if (is_dark) cairo_set_source_rgba(cr, 0.055, 0.090, 0.149, 0.96);
    else         cairo_set_source_rgba(cr, 0.957, 0.969, 0.980, 0.96);
    cairo_set_line_width(cr, seam);
    cairo_move_to(cr, cx, cy - hh - 4);
    cairo_line_to(cr, cx, cy + hh + 4);
    cairo_stroke(cr);

    cairo_move_to(cr, cx, cy + hh * 0.22);
    cairo_line_to(cr, cx - hw - 2, cy - hh * 0.25);
    cairo_stroke(cr);

    cairo_move_to(cr, cx, cy - hh * 0.18);
    cairo_line_to(cr, cx + hw + 2, cy + hh * 0.28);
    cairo_stroke(cr);

    cairo_restore(cr);
}

/* Active-HUD Top AR Visor Horizon Arc (SAO_VISOR_TOP_RECT = {28, 20, 1864, 96}) */
void sao_paint_visor_top(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    cairo_save(cr);

    /* Concave quadratic Bezier (102, 60) Q (960, 146) (1818, 60) -> nadir (960, 103) */
    double x0 = 102.0, y0 = 60.0;
    double qx = 960.0, qy = 146.0;
    double x1 = 1818.0, y1 = 60.0;
    /* Convert quadratic Bezier (P0, Q, P1) to cubic Bezier control points */
    double c1x = x0 + (2.0 / 3.0) * (qx - x0), c1y = y0 + (2.0 / 3.0) * (qy - y0);
    double c2x = x1 + (2.0 / 3.0) * (qx - x1), c2y = y1 + (2.0 / 3.0) * (qy - y1);

    /* Shadow under-stroke so curve reads cleanly over bright white sky OR dark night video */
    cairo_move_to(cr, x0, y0);
    cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
    sao_set_rgba(cr, pal->visor_shadow);
    cairo_set_line_width(cr, 4.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);

    /* Primary crisp white / ice-cyan horizon line */
    cairo_move_to(cr, x0, y0);
    cairo_curve_to(cr, c1x, c1y, c2x, c2y, x1, y1);
    sao_set_rgba(cr, pal->visor_stroke);
    cairo_set_line_width(cr, 2.2);
    cairo_stroke(cr);

    /* Left Orb (cx=64, cy=60, r=28) — split-diamond Augma icon + live dot */
    cairo_new_path(cr);
    cairo_arc(cr, 64.0, 60.0, 28.0, 0, 2.0 * M_PI);
    sao_set_rgba(cr, pal->visor_orb_fill);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->visor_stroke);
    cairo_set_line_width(cr, 1.8);
    cairo_stroke(cr);
    sao_draw_augma_diamond(cr, 64.0, 60.0, 24.0, 29.0, pal->is_dark);

    /* Live status dot on lower-right rim of left orb */
    cairo_new_path(cr);
    cairo_arc(cr, 84.0, 78.0, 6.0, 0, 2.0 * M_PI);
    sao_set_rgba(cr, v->live == LIVE_PLAYING ? pal->status_ok
                   : (v->live == LIVE_FAILED ? pal->status_err : pal->accent_fill));
    cairo_fill(cr);

    /* Optional OS AR Telemetry micro-label (strictly inside SAO_VISOR_TOP_RECT) */
    if (v->os_telemetry) {
        augma_text_draw(&t->tc, cr, t->f_small,
                        (AugmaColor){ 0.059, 0.090, 0.165, 0.55 },
                        (AugmaRect){ 109, 31, 210, 28 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, "AR-LINK // OS");
        augma_text_draw(&t->tc, cr, t->f_small, SAO_WHITE,
                        (AugmaRect){ 108, 30, 210, 28 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, "AR-LINK // OS");
    }

    /* Right Orb (cx=1856, cy=60, r=28) — canonical '• • •' glyph */
    cairo_new_path(cr);
    cairo_arc(cr, 1856.0, 60.0, 28.0, 0, 2.0 * M_PI);
    sao_set_rgba(cr, pal->visor_orb_fill);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->visor_stroke);
    cairo_set_line_width(cr, 1.8);
    cairo_stroke(cr);

    sao_set_rgba(cr, pal->ink_secondary);
    for (int i = -1; i <= 1; i++) {
        cairo_new_path(cr);
        cairo_arc(cr, 1856.0 + (double)i * 9.5, 60.0, 3.0, 0, 2.0 * M_PI);
        cairo_fill(cr);
    }

    /* Centered Horizon Clock (48px Bold tabular HH:MM in frosted glass capsule, 10-ft TV legible) */
    char clk[8];
    augma_fmt_hhmm(v->wall_ms, clk);
    AugmaRect cpill = { 846, 28, 228, 64 };
    cairo_save(cr);
    cairo_new_path(cr);
    sao_round_rect(cr, cpill.x - 1.0, cpill.y - 0.5, cpill.w + 2.0, cpill.h + 2.0, 33.0);
    sao_set_rgba(cr, pal->visor_shadow);
    cairo_set_line_width(cr, 2.6);
    cairo_stroke(cr);

    cairo_new_path(cr);
    sao_round_rect(cr, cpill.x, cpill.y, cpill.w, cpill.h, 32.0);
    sao_set_rgba(cr, pal->visor_orb_fill);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, pal->visor_stroke);
    cairo_set_line_width(cr, 1.8);
    cairo_stroke(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_visor_clk, pal->ink_primary,
                    (AugmaRect){ cpill.x, cpill.y + 1, cpill.w, cpill.h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, clk);

    cairo_restore(cr);
}

void sao_draw_icon(cairo_t *cr, AugmaSettingCategory kind, AugmaRect r, AugmaColor col) {
    double cx = r.x + r.w * 0.5;
    double cy = r.y + r.h * 0.5;
    double s = (r.w < r.h ? r.w : r.h) * 0.42;

    cairo_save(cr);
    cairo_new_path(cr);
    sao_set_rgba(cr, col);
    cairo_set_line_width(cr, 2.1);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    switch (kind) {
    case AUGMA_CAT_DISPLAY:
        cairo_rectangle(cr, cx - s, cy - s * 0.78, s * 2.0, s * 1.28);
        cairo_stroke(cr);
        cairo_move_to(cr, cx - s * 0.45, cy + s * 0.85);
        cairo_line_to(cr, cx + s * 0.45, cy + s * 0.85);
        cairo_move_to(cr, cx, cy + s * 0.5);
        cairo_line_to(cr, cx, cy + s * 0.85);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_AUDIO:
        cairo_move_to(cr, cx - s * 0.9, cy - s * 0.35);
        cairo_line_to(cr, cx - s * 0.4, cy - s * 0.35);
        cairo_line_to(cr, cx + s * 0.1, cy - s * 0.8);
        cairo_line_to(cr, cx + s * 0.1, cy + s * 0.8);
        cairo_line_to(cr, cx - s * 0.4, cy + s * 0.35);
        cairo_line_to(cr, cx - s * 0.9, cy + s * 0.35);
        cairo_close_path(cr);
        cairo_stroke(cr);
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx + s * 0.15, cy, s * 0.45, -0.7, 0.7);
        cairo_stroke(cr);
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx + s * 0.15, cy, s * 0.82, -0.7, 0.7);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_TUNER:
        cairo_arc(cr, cx - s * 0.1, cy + s * 0.1, s * 0.7, 0.6, 2.55);
        cairo_stroke(cr);
        cairo_move_to(cr, cx - s * 0.1, cy + s * 0.1);
        cairo_line_to(cr, cx + s * 0.45, cy - s * 0.45);
        cairo_stroke(cr);
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx + s * 0.45, cy - s * 0.45, s * 0.16, 0, 2.0 * M_PI);
        cairo_fill(cr);
        cairo_move_to(cr, cx - s * 0.65, cy + s * 0.85);
        cairo_line_to(cr, cx + s * 0.45, cy + s * 0.85);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_SOURCES:
        sao_round_rect(cr, cx - s * 0.9, cy - s * 0.8, s * 1.8, s * 0.65, 2.5);
        cairo_stroke(cr);
        sao_round_rect(cr, cx - s * 0.9, cy + s * 0.15, s * 1.8, s * 0.65, 2.5);
        cairo_stroke(cr);
        cairo_arc(cr, cx - s * 0.5, cy - s * 0.48, s * 0.12, 0, 2.0 * M_PI);
        cairo_fill(cr);
        cairo_arc(cr, cx - s * 0.5, cy + s * 0.48, s * 0.12, 0, 2.0 * M_PI);
        cairo_fill(cr);
        break;
    case AUGMA_CAT_SMARTCARD:
        sao_round_rect(cr, cx - s, cy - s * 0.72, s * 2.0, s * 1.44, 3.0);
        cairo_stroke(cr);
        cairo_rectangle(cr, cx - s * 0.55, cy - s * 0.25, s * 0.65, s * 0.55);
        cairo_stroke(cr);
        cairo_move_to(cr, cx + s * 0.3, cy - s * 0.2);
        cairo_line_to(cr, cx + s * 0.7, cy - s * 0.2);
        cairo_move_to(cr, cx + s * 0.3, cy + s * 0.2);
        cairo_line_to(cr, cx + s * 0.7, cy + s * 0.2);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_SYSTEM:
        for (int i = 0; i < 6; i++) {
            double ang = (double)i * M_PI / 3.0 - M_PI / 6.0;
            double px = cx + cos(ang) * s * 0.92;
            double py = cy + sin(ang) * s * 0.92;
            if (i == 0) cairo_move_to(cr, px, py);
            else cairo_line_to(cr, px, py);
        }
        cairo_close_path(cr);
        cairo_stroke(cr);
        cairo_arc(cr, cx, cy, s * 0.34, 0, 2.0 * M_PI);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_NETWORK:
        cairo_arc(cr, cx, cy, s * 0.92, 0, 2.0 * M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, cx - s * 0.92, cy);
        cairo_line_to(cr, cx + s * 0.92, cy);
        cairo_stroke(cr);
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, 0.48, 1.0);
        cairo_new_path(cr);
        cairo_arc(cr, 0.0, 0.0, s * 0.92, 0, 2.0 * M_PI);
        cairo_stroke(cr);
        cairo_restore(cr);
        break;
    case AUGMA_CAT_ABOUT:
        cairo_arc(cr, cx, cy, s * 0.92, 0, 2.0 * M_PI);
        cairo_stroke(cr);
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, cy - s * 0.42, s * 0.12, 0, 2.0 * M_PI);
        cairo_fill(cr);
        cairo_move_to(cr, cx, cy - s * 0.12);
        cairo_line_to(cr, cx, cy + s * 0.48);
        cairo_stroke(cr);
        break;
    case AUGMA_CAT_PLUGIN:
    default:
        cairo_move_to(cr, cx, cy - s);
        cairo_line_to(cr, cx + s, cy);
        cairo_line_to(cr, cx, cy + s);
        cairo_line_to(cr, cx - s, cy);
        cairo_close_path(cr);
        cairo_stroke(cr);
        break;
    }
    cairo_restore(cr);
}
