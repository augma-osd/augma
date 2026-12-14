#include "themes/normal/normal_style.h"
#include <math.h>
#include <string.h>

void norm_set_rgba(cairo_t *cr, AugmaColor c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

void norm_round_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (w <= 0 || h <= 0) return;
    double mr = fmin(r, fmin(w * 0.5, h * 0.5));
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - mr, y + mr, mr, -M_PI_2, 0.0);
    cairo_arc(cr, x + w - mr, y + h - mr, mr, 0.0, M_PI_2);
    cairo_arc(cr, x + mr, y + h - mr, mr, M_PI_2, M_PI);
    cairo_arc(cr, x + mr, y + mr, mr, M_PI, 1.5 * M_PI);
    cairo_close_path(cr);
}

void norm_draw_panel(cairo_t *cr, AugmaRect r, double rad, const NormalPalette *pal,
                     const AugmaColor *border_override) {
    cairo_save(cr);
    /* Subtle soft drop shadow */
    norm_round_rect(cr, r.x, r.y + 4.0, r.w, r.h, rad);
    norm_set_rgba(cr, pal->shadow);
    cairo_fill(cr);

    /* Main frosted surface */
    norm_round_rect(cr, r.x, r.y, r.w, r.h, rad);
    norm_set_rgba(cr, pal->surface);
    cairo_fill_preserve(cr);

    /* Crisp 1px hairline border */
    norm_set_rgba(cr, border_override ? *border_override : pal->border);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void norm_draw_focus_row(cairo_t *cr, AugmaRect r, double rad, const NormalPalette *pal,
                         bool danger) {
    cairo_save(cr);
    norm_round_rect(cr, r.x, r.y, r.w, r.h, rad);
    norm_set_rgba(cr, danger ? pal->status_err_bg : pal->focus_bg);
    cairo_fill(cr);

    /* Slim 3px left accent bar */
    norm_round_rect(cr, r.x, r.y + 4.0, 3.5, r.h - 8.0, 1.75);
    norm_set_rgba(cr, danger ? pal->status_err : pal->focus_ring);
    cairo_fill(cr);
    cairo_restore(cr);
}

void norm_draw_divider(cairo_t *cr, double x1, double x2, double y, const NormalPalette *pal) {
    cairo_save(cr);
    norm_set_rgba(cr, pal->divider);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x1, y);
    cairo_line_to(cr, x2, y);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void norm_draw_progress(cairo_t *cr, double x, double y, double w, double h,
                        double frac, const AugmaColor *fill_col, const NormalPalette *pal) {
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    cairo_save(cr);
    norm_round_rect(cr, x, y, w, h, h * 0.5);
    norm_set_rgba(cr, pal->slot);
    cairo_fill(cr);
    if (frac > 0.005) {
        double fw = fmax(h, w * frac);
        norm_round_rect(cr, x, y, fw, h, h * 0.5);
        norm_set_rgba(cr, fill_col ? *fill_col : pal->accent);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

double norm_measure_badge(NormalTheme *t, const char *text) {
    if (!text || !text[0]) return 0.0;
    return augma_text_measure_width(&t->tc, t->f_badge, text, true) + 18.0;
}

double norm_draw_badge(NormalTheme *t, cairo_t *cr, double x, double y, double h,
                       const char *text, AugmaBadgeStyle style, const NormalPalette *pal) {
    if (!text || !text[0]) return 0.0;
    double w = norm_measure_badge(t, text);
    AugmaColor bg = pal->slot;
    AugmaColor fg = pal->ink_secondary;
    switch (style) {
    case AUGMA_BADGE_ACCENT:
        bg = pal->accent_solid;
        fg = pal->ink_on_accent;
        break;
    case AUGMA_BADGE_OK:
        bg = pal->status_ok_bg;
        fg = pal->status_ok;
        break;
    case AUGMA_BADGE_WARN:
        bg = pal->status_warn_bg;
        fg = pal->status_warn;
        break;
    case AUGMA_BADGE_ERR:
        bg = pal->status_err_bg;
        fg = pal->status_err;
        break;
    case AUGMA_BADGE_NEUTRAL:
    default:
        break;
    }
    cairo_save(cr);
    norm_round_rect(cr, x, y, w, h, NORM_RAD_PILL);
    norm_set_rgba(cr, bg);
    cairo_fill(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_badge, fg,
                    (AugmaRect){ (int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, text);
    return w;
}

void norm_draw_toggle(cairo_t *cr, double x, double y, bool on, const NormalPalette *pal) {
    const double pw = 48.0, ph = 26.0;
    cairo_save(cr);
    norm_round_rect(cr, x, y, pw, ph, ph * 0.5);
    norm_set_rgba(cr, on ? pal->accent_solid : pal->slot);
    cairo_fill(cr);

    double kx = on ? (x + pw - ph + 3.0) : (x + 3.0);
    double kd = ph - 6.0;
    norm_round_rect(cr, kx, y + 3.0, kd, kd, kd * 0.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, on ? 1.0 : 0.72);
    cairo_fill(cr);
    cairo_restore(cr);
}

void norm_draw_logo(cairo_t *cr, void *logo_ptr, AugmaRect box, const NormalPalette *pal) {
    if (!logo_ptr) return;
    cairo_surface_t *surf = (cairo_surface_t *)logo_ptr;
    int sw = cairo_image_surface_get_width(surf);
    int sh = cairo_image_surface_get_height(surf);
    if (sw <= 0 || sh <= 0) return;

    cairo_save(cr);
    norm_round_rect(cr, box.x, box.y, box.w, box.h, 6.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, pal->is_dark ? 0.92 : 1.0);
    cairo_fill_preserve(cr);
    cairo_clip(cr);

    double pad = 4.0;
    double sx = (box.w - pad * 2) / (double)sw;
    double sy = (box.h - pad * 2) / (double)sh;
    double sc = fmin(sx, sy);
    double dx = box.x + (box.w - sw * sc) * 0.5;
    double dy = box.y + (box.h - sh * sc) * 0.5;
    cairo_translate(cr, dx, dy);
    cairo_scale(cr, sc, sc);
    cairo_set_source_surface(cr, surf, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
}

bool norm_band_color(const char *net, AugmaColor *out) {
    if (!net || !out) return false;
    if (strcmp(net, "BS4K") == 0 || strcmp(net, "BS8K") == 0) {
        *out = (AugmaColor){ 0.545, 0.361, 0.965, 1.0 }; /* Indigo/Violet */
        return true;
    }
    if (strcmp(net, "BS") == 0) {
        *out = (AugmaColor){ 0.008, 0.518, 0.780, 1.0 }; /* Sky */
        return true;
    }
    if (strcmp(net, "CS") == 0) {
        *out = (AugmaColor){ 0.020, 0.588, 0.412, 1.0 }; /* Emerald */
        return true;
    }
    if (strcmp(net, "GR") == 0) {
        *out = (AugmaColor){ 0.851, 0.467, 0.024, 1.0 }; /* Amber */
        return true;
    }
    return false;
}

bool norm_clip_hits(const NormalTheme *t, AugmaRect r) {
    if (!t || t->n_clip_rects == 0) return true;
    for (size_t i = 0; i < t->n_clip_rects; i++) {
        AugmaRect c = t->clip_rects[i];
        if (r.x < c.x + c.w && r.x + r.w > c.x &&
            r.y < c.y + c.h && r.y + r.h > c.y) {
            return true;
        }
    }
    return false;
}
