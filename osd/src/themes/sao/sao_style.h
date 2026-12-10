#pragma once
#include "core/view.h"
#include "theme/draw_util.h"
#include "theme/theme.h"

/* Dual Canonical Augma Palette (Light = Ordinal Scale Frosted White, Dark = Cinema Night Slate) (#83 §3) */
typedef struct {
    AugmaColor panel_top;
    AugmaColor panel_bot;
    AugmaColor header_bg;
    AugmaColor slot_recess;
    AugmaColor panel_border;
    AugmaColor outer_shadow;
    AugmaColor divider;
    AugmaColor ink_primary;
    AugmaColor ink_secondary;
    AugmaColor ink_muted;
    AugmaColor ink_on_accent;
    AugmaColor accent_sky;
    AugmaColor accent_fill;
    AugmaColor accent_tint;
    AugmaColor focus_fill;
    AugmaColor focus_stroke;
    AugmaColor focus_bar;
    AugmaColor status_ok;
    AugmaColor status_ok_fill;
    AugmaColor status_warn;
    AugmaColor status_warn_fill;
    AugmaColor status_err;
    AugmaColor status_err_fill;
    AugmaColor alert_hdr;
    AugmaColor alert_stroke;
    AugmaColor visor_stroke;
    AugmaColor visor_shadow;
    AugmaColor visor_orb_fill;
    bool is_dark;
} SaoPalette;

static const SaoPalette SAO_PAL_LIGHT = {
    .panel_top        = { 0.965, 0.976, 0.992, 0.90 }, /* rgba(246, 249, 253, 0.90) */
    .panel_bot        = { 0.914, 0.941, 0.973, 0.94 }, /* rgba(233, 240, 248, 0.94) */
    .header_bg        = { 1.000, 1.000, 1.000, 0.96 }, /* rgba(255, 255, 255, 0.96) */
    .slot_recess      = { 0.859, 0.898, 0.941, 0.72 }, /* rgba(219, 229, 240, 0.72) */
    .panel_border     = { 1.000, 1.000, 1.000, 0.90 }, /* rgba(255, 255, 255, 0.90) */
    .outer_shadow     = { 0.059, 0.090, 0.165, 0.16 }, /* rgba(15, 23, 42, 0.16) */
    .divider          = { 0.580, 0.639, 0.722, 0.36 },
    .ink_primary      = { 0.059, 0.090, 0.165, 1.00 }, /* #0F172A */
    .ink_secondary    = { 0.200, 0.255, 0.333, 1.00 }, /* #334155 */
    .ink_muted        = { 0.392, 0.455, 0.545, 1.00 }, /* #64748B */
    .ink_on_accent    = { 1.000, 1.000, 1.000, 1.00 }, /* crisp white on sky/amber badges */
    .accent_sky       = { 0.008, 0.518, 0.780, 1.00 }, /* #0284C7 */
    .accent_fill      = { 0.055, 0.647, 0.914, 1.00 }, /* #0EA5E9 */
    .accent_tint      = { 0.055, 0.647, 0.914, 0.14 },
    .focus_fill       = { 0.961, 0.620, 0.043, 0.18 }, /* rgba(245, 158, 11, 0.18) */
    .focus_stroke     = { 0.851, 0.467, 0.024, 1.00 }, /* #D97706 */
    .focus_bar        = { 0.961, 0.620, 0.043, 1.00 }, /* #F59E0B */
    .status_ok        = { 0.020, 0.588, 0.412, 1.00 }, /* #059669 */
    .status_ok_fill   = { 0.063, 0.725, 0.506, 0.18 },
    .status_warn      = { 0.851, 0.467, 0.024, 1.00 }, /* #D97706 */
    .status_warn_fill = { 0.961, 0.620, 0.043, 0.20 },
    .status_err       = { 0.882, 0.114, 0.282, 1.00 }, /* #E11D48 */
    .status_err_fill  = { 0.957, 0.247, 0.369, 0.16 },
    .alert_hdr        = { 0.957, 0.247, 0.369, 0.92 }, /* rgba(244, 63, 94, 0.92) */
    .alert_stroke     = { 0.882, 0.114, 0.282, 1.00 }, /* #E11D48 */
    .visor_stroke     = { 1.000, 1.000, 1.000, 0.92 },
    .visor_shadow     = { 0.059, 0.090, 0.165, 0.24 },
    .visor_orb_fill   = { 0.965, 0.976, 0.992, 0.82 },
    .is_dark          = false,
};

static const SaoPalette SAO_PAL_DARK = {
    .panel_top        = { 0.063, 0.098, 0.165, 0.88 }, /* rgba(16, 25, 42, 0.88) */
    .panel_bot        = { 0.043, 0.071, 0.122, 0.92 }, /* rgba(11, 18, 31, 0.92) */
    .header_bg        = { 0.090, 0.145, 0.235, 0.94 }, /* rgba(23, 37, 60, 0.94) */
    .slot_recess      = { 0.031, 0.051, 0.094, 0.78 }, /* rgba(8, 13, 24, 0.78) */
    .panel_border     = { 0.490, 0.827, 0.988, 0.36 }, /* rgba(125, 211, 252, 0.36) */
    .outer_shadow     = { 0.008, 0.024, 0.090, 0.50 }, /* rgba(2, 6, 23, 0.50) */
    .divider          = { 0.490, 0.827, 0.988, 0.26 },
    .ink_primary      = { 0.945, 0.961, 0.976, 1.00 }, /* #F1F5F9 */
    .ink_secondary    = { 0.580, 0.639, 0.722, 1.00 }, /* #94A3B8 */
    .ink_muted        = { 0.392, 0.455, 0.545, 1.00 }, /* #64748B */
    .ink_on_accent    = { 0.024, 0.043, 0.078, 1.00 },
    .accent_sky       = { 0.220, 0.741, 0.973, 1.00 }, /* #38BDF8 */
    .accent_fill      = { 0.055, 0.647, 0.914, 1.00 }, /* #0EA5E9 */
    .accent_tint      = { 0.220, 0.741, 0.973, 0.16 },
    .focus_fill       = { 0.961, 0.620, 0.043, 0.22 }, /* rgba(245, 158, 11, 0.22) */
    .focus_stroke     = { 0.984, 0.749, 0.141, 1.00 }, /* #FBBF24 */
    .focus_bar        = { 0.961, 0.620, 0.043, 1.00 }, /* #F59E0B */
    .status_ok        = { 0.204, 0.827, 0.600, 1.00 }, /* #34D399 */
    .status_ok_fill   = { 0.204, 0.827, 0.600, 0.18 },
    .status_warn      = { 0.984, 0.749, 0.141, 1.00 }, /* #FBBF24 */
    .status_warn_fill = { 0.984, 0.749, 0.141, 0.20 },
    .status_err       = { 0.957, 0.247, 0.369, 1.00 }, /* #F43F5E */
    .status_err_fill  = { 0.957, 0.247, 0.369, 0.20 },
    .alert_hdr        = { 0.533, 0.075, 0.216, 0.94 }, /* rgba(136, 19, 55, 0.94) */
    .alert_stroke     = { 0.957, 0.247, 0.369, 1.00 }, /* #F43F5E */
    .visor_stroke     = { 0.729, 0.902, 0.992, 0.82 }, /* rgba(186, 230, 253, 0.82) */
    .visor_shadow     = { 0.008, 0.024, 0.090, 0.45 },
    .visor_orb_fill   = { 0.063, 0.098, 0.165, 0.82 },
    .is_dark          = true,
};

static inline const SaoPalette *sao_pal(const AugmaView *v) {
    return (v && v->color_scheme == AUGMA_SCHEME_DARK) ? &SAO_PAL_DARK : &SAO_PAL_LIGHT;
}

/* ARIB 4-Color Keys & Ordinal Scale Medallion Accents */
static const AugmaColor SAO_KEY_BLUE   = { 0.231, 0.510, 0.965, 1.00 }; /* #3B82F6 */
static const AugmaColor SAO_KEY_RED    = { 0.937, 0.267, 0.267, 1.00 }; /* #EF4444 */
static const AugmaColor SAO_KEY_GREEN  = { 0.063, 0.725, 0.506, 1.00 }; /* #10B981 */
static const AugmaColor SAO_KEY_YELLOW = { 0.918, 0.702, 0.031, 1.00 }; /* #EAB308 */

static const AugmaColor SAO_GAUGE_START = { 0.055, 0.647, 0.914, 1.00 }; /* #0EA5E9 */
static const AugmaColor SAO_GAUGE_END   = { 0.078, 0.722, 0.651, 1.00 }; /* #14B8A6 */
static const AugmaColor SAO_WHITE       = { 1.000, 1.000, 1.000, 1.00 };
static const AugmaColor SAO_CORAL_HALO  = { 0.957, 0.247, 0.369, 1.00 }; /* #F43F5E */

/* Corner radii */
#define SAO_RAD_MAIN   20.0
#define SAO_RAD_CARD   14.0
#define SAO_RAD_LOGO_L  8.0
#define SAO_RAD_LOGO_S  6.0

/* Disjoint 1920x1080 10-foot TV safe-zone geometry (~1.45x-1.5x scaled) */
#define SAO_VISOR_TOP_RECT     ((AugmaRect){   28,  20, 1864,  96 })
#define SAO_BANNER_RECT        ((AugmaRect){   40, 720, 1840, 320 })
#define SAO_BANNER_EMBLEM      ((AugmaRect){   64, 742,  276, 276 })
#define SAO_BANNER_GAUGE       ((AugmaRect){  368, 876, 1484,  40 })

#define SAO_DRAWER_RECT        ((AugmaRect){   40, 124, 1480, 916 })
#define SAO_DRAWER_LIST_X       64
#define SAO_DRAWER_LIST_Y      216
#define SAO_DRAWER_LIST_W      696
#define SAO_DRAWER_ROW_H       114
#define SAO_DRAWER_ROW_GAP      10
#define SAO_DRAWER_ROW_PITCH   124
#define SAO_DRAWER_SCROLL_X    772
#define SAO_DRAWER_INSP_X      792
#define SAO_DRAWER_INSP_W      704

#define SAO_SETTINGS_RECT        ((AugmaRect){  44, 128, 1832, 916 })
#define SAO_SETTINGS_RAIL_CX       94
#define SAO_SETTINGS_RAIL_Y       144
#define SAO_SETTINGS_PILL_H        90
#define SAO_SETTINGS_PILL_PITCH   116
#define SAO_SETTINGS_CARD_X       154
#define SAO_SETTINGS_CARD_W       352
#define SAO_SETTINGS_LINK_X1      506
#define SAO_SETTINGS_LINK_X2      564
#define SAO_SETTINGS_SUB_RECT    ((AugmaRect){ 564, 128, 1312, 790 })
#define SAO_SETTINGS_ROW_Y        224
#define SAO_SETTINGS_ROW_PITCH    106
#define SAO_SETTINGS_ROW_H         96
#define SAO_SETTINGS_STATUS_RECT ((AugmaRect){ 588, 766, 1264,  68 })
#define SAO_SETTINGS_DOCK_RECT   ((AugmaRect){ 480, 926,  960, 118 })

#define SAO_ZAP_RECT           ((AugmaRect){   48, 128,  808, 200 })
#define SAO_ALERT_RECT         ((AugmaRect){  892, 128,  980, 212 })
#define SAO_VOLUME_RECT        ((AugmaRect){ 1312, 132,  568, 124 })
#define SAO_ABOUT_RECT         ((AugmaRect){  160, 134, 1600, 888 })
#define SAO_CONFLICT_RECT      ((AugmaRect){  240, 196, 1440, 688 })
#define SAO_SCAN_WIZARD_RECT   ((AugmaRect){  240, 156, 1440, 768 })

typedef struct {
    AugmaTheme base;
    AugmaTextCtx tc;
    cairo_surface_t *settings_card_cache[2];
    cairo_surface_t *tools_card_cache[2];
    cairo_surface_t *settings_warm_cache;
    AugmaView settings_warm_view;
    PangoFontDescription *f_hero;       /* 42px Bold */
    PangoFontDescription *f_clock;      /* 30px Bold */
    PangoFontDescription *f_header;     /* 26px Bold */
    PangoFontDescription *f_panel_hdr;  /* 24px Bold */
    PangoFontDescription *f_title;      /* 23px Bold */
    PangoFontDescription *f_visor_clk;  /* 22px Regular */
    PangoFontDescription *f_cat;        /* 20px Bold */
    PangoFontDescription *f_row_bold;   /* 19px Bold */
    PangoFontDescription *f_row;        /* 19px Regular */
    PangoFontDescription *f_syn;        /* 18px Regular */
    PangoFontDescription *f_badge;      /* 16px Bold */
    PangoFontDescription *f_small;      /* 16px Regular */

    /* Offscreen surface cache for transition_t alpha blits */
    cairo_surface_t *trans_cache;
    AugmaRect trans_bounds;
    bool rendering_transition_cache;
    uint32_t trans_serial;
    AugmaScreen trans_screen;
    AugmaColorScheme trans_scheme;

    /* Active Cairo clip rectangles for O(1) damage-skipping of Pango text shaping */
    AugmaRect clip_rects[16];
    int n_clip_rects;
} SaoTheme;

static inline bool sao_clip_hits(const SaoTheme *t, AugmaRect r) {
    if (!t || t->n_clip_rects <= 0) return true;
    for (int i = 0; i < t->n_clip_rects; i++) {
        const AugmaRect *c = &t->clip_rects[i];
        if (r.x < c->x + c->w && r.x + r.w > c->x &&
            r.y < c->y + c->h && r.y + r.h > c->y) {
            return true;
        }
    }
    return false;
}

/* Primitives (sao_primitives.c) */
void sao_set_rgba(cairo_t *cr, AugmaColor c);
void sao_round_rect(cairo_t *cr, double x, double y, double w, double h, double r);
void sao_draw_card(cairo_t *cr, AugmaRect r, double radius, double header_h,
                   const SaoPalette *pal, const AugmaColor *override_hdr,
                   const AugmaColor *override_border);
void sao_draw_divider(cairo_t *cr, double x1, double x2, double y, const SaoPalette *pal);
void sao_capsule_gauge(cairo_t *cr, double x, double y, double w, double h,
                       double frac, int segments, bool warn_style, const SaoPalette *pal);
double sao_measure_badge(SaoTheme *t, const char *label);
double sao_draw_badge(SaoTheme *t, cairo_t *cr, double x, double y, double h,
                      const char *label, AugmaBadgeStyle style, const SaoPalette *pal);
double sao_draw_remote_key(SaoTheme *t, cairo_t *cr, double x, double y, double h,
                           const char *key_text, bool focused, const SaoPalette *pal);
void sao_draw_logo_plate(SaoTheme *t, cairo_t *cr, AugmaRect r, double radius,
                         void *logo_surf, const char *band, const char *number_text,
                         const SaoPalette *pal);
void sao_draw_augma_diamond(cairo_t *cr, double cx, double cy, double w, double h, bool is_dark);
void sao_draw_icon(cairo_t *cr, AugmaSettingCategory kind, AugmaRect r, AugmaColor col);
bool sao_band_color(const char *band, AugmaColor *out);
AugmaColor sao_category_color(AugmaSettingCategory kind);
void sao_paint_visor_top(SaoTheme *t, cairo_t *cr, const AugmaView *v);

/* Screen painters */
void sao_paint_splash(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_ota(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_about(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_conflict(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_scan_wizard(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_banner(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_drawer(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_settings(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_zap(SaoTheme *t, cairo_t *cr, const AugmaView *v);
AugmaRect sao_alert_bounds(SaoTheme *t, const AugmaView *v);
void sao_paint_alert(SaoTheme *t, cairo_t *cr, const AugmaView *v);
void sao_paint_volume(SaoTheme *t, cairo_t *cr, const AugmaView *v);
