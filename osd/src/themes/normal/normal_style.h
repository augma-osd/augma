#pragma once
#include "core/view.h"
#include "theme/draw_util.h"
#include "theme/theme.h"

/* Slim Broadcast Palette (Dark = Living Room Slate, Light = Daylight Frost) */
typedef struct {
    AugmaColor surface;
    AugmaColor surface_elevated;
    AugmaColor slot;
    AugmaColor border;
    AugmaColor divider;
    AugmaColor shadow;
    AugmaColor ink_primary;
    AugmaColor ink_secondary;
    AugmaColor ink_muted;
    AugmaColor ink_on_accent;
    AugmaColor accent;
    AugmaColor accent_solid;
    AugmaColor focus_bg;
    AugmaColor focus_ring;
    AugmaColor status_ok;
    AugmaColor status_ok_bg;
    AugmaColor status_warn;
    AugmaColor status_warn_bg;
    AugmaColor status_err;
    AugmaColor status_err_bg;
    bool is_dark;
} NormalPalette;

static const NormalPalette NORM_PAL_DARK = {
    .surface          = { 0.059, 0.090, 0.165, 0.86 }, /* rgba(15, 23, 42, 0.86) */
    .surface_elevated = { 0.118, 0.161, 0.231, 0.94 }, /* rgba(30, 41, 59, 0.94) */
    .slot             = { 1.000, 1.000, 1.000, 0.07 },
    .border           = { 1.000, 1.000, 1.000, 0.12 },
    .divider          = { 1.000, 1.000, 1.000, 0.09 },
    .shadow           = { 0.000, 0.000, 0.000, 0.45 },
    .ink_primary      = { 0.973, 0.980, 0.988, 1.00 }, /* #F8FAFC */
    .ink_secondary    = { 0.796, 0.835, 0.882, 1.00 }, /* #CBD5E1 */
    .ink_muted        = { 0.580, 0.639, 0.722, 1.00 }, /* #94A3B8 */
    .ink_on_accent    = { 1.000, 1.000, 1.000, 1.00 },
    .accent           = { 0.220, 0.741, 0.973, 1.00 }, /* #38BDF8 */
    .accent_solid     = { 0.008, 0.518, 0.780, 1.00 }, /* #0284C7 */
    .focus_bg         = { 0.220, 0.741, 0.973, 0.16 },
    .focus_ring       = { 0.220, 0.741, 0.973, 1.00 },
    .status_ok        = { 0.204, 0.827, 0.600, 1.00 }, /* #34D399 */
    .status_ok_bg     = { 0.204, 0.827, 0.600, 0.16 },
    .status_warn      = { 0.984, 0.749, 0.141, 1.00 }, /* #FBBF24 */
    .status_warn_bg   = { 0.984, 0.749, 0.141, 0.16 },
    .status_err       = { 0.984, 0.443, 0.522, 1.00 }, /* #FB7185 */
    .status_err_bg    = { 0.984, 0.443, 0.522, 0.16 },
    .is_dark          = true,
};

static const NormalPalette NORM_PAL_LIGHT = {
    .surface          = { 0.973, 0.980, 0.988, 0.90 }, /* rgba(248, 250, 252, 0.90) */
    .surface_elevated = { 1.000, 1.000, 1.000, 0.96 },
    .slot             = { 0.059, 0.090, 0.165, 0.06 },
    .border           = { 0.059, 0.090, 0.165, 0.11 },
    .divider          = { 0.059, 0.090, 0.165, 0.09 },
    .shadow           = { 0.059, 0.090, 0.165, 0.16 },
    .ink_primary      = { 0.059, 0.090, 0.165, 1.00 }, /* #0F172A */
    .ink_secondary    = { 0.200, 0.255, 0.333, 1.00 }, /* #334155 */
    .ink_muted        = { 0.392, 0.455, 0.545, 1.00 }, /* #64748B */
    .ink_on_accent    = { 1.000, 1.000, 1.000, 1.00 },
    .accent           = { 0.008, 0.518, 0.780, 1.00 }, /* #0284C7 */
    .accent_solid     = { 0.008, 0.518, 0.780, 1.00 }, /* #0284C7 */
    .focus_bg         = { 0.008, 0.518, 0.780, 0.12 },
    .focus_ring       = { 0.008, 0.518, 0.780, 1.00 },
    .status_ok        = { 0.020, 0.588, 0.412, 1.00 }, /* #059669 */
    .status_ok_bg     = { 0.020, 0.588, 0.412, 0.14 },
    .status_warn      = { 0.851, 0.467, 0.024, 1.00 }, /* #D97706 */
    .status_warn_bg   = { 0.851, 0.467, 0.024, 0.14 },
    .status_err       = { 0.882, 0.114, 0.282, 1.00 }, /* #E11D48 */
    .status_err_bg    = { 0.882, 0.114, 0.282, 0.14 },
    .is_dark          = false,
};

static inline const NormalPalette *norm_pal(const AugmaView *v) {
    return (v && v->color_scheme == AUGMA_SCHEME_LIGHT) ? &NORM_PAL_LIGHT : &NORM_PAL_DARK;
}

/* Slim 1080p Geometry (respecting ~4.5% safe margin: 86px H, 48px V) */
#define NORM_RAD_PANEL      14.0
#define NORM_RAD_ROW         8.0
#define NORM_RAD_PILL        6.0

#define NORM_CLOCK_RECT     ((AugmaRect){ 1700,  48,  134,  40 })
#define NORM_STALLED_RECT   ((AugmaRect){ 1544,  98,  290,  48 })
#define NORM_BANNER_RECT    ((AugmaRect){   86, 920, 1748, 112 })
#define NORM_DRAWER_RECT    ((AugmaRect){   86, 116,  430, 868 })
#define NORM_DRAWER_INSP    ((AugmaRect){  534, 800,  620, 184 })
#define NORM_TOOLS_RECT     ((AugmaRect){ 1434, 240,  400, 496 })
#define NORM_SETTINGS_CAT   ((AugmaRect){  820, 116,  310, 868 })
#define NORM_SETTINGS_SUB   ((AugmaRect){ 1148, 116,  686, 868 })
#define NORM_ZAP_RECT       ((AugmaRect){ 1594,  48,  240,  68 })
#define NORM_VOLUME_RECT    ((AugmaRect){  740,  48,  440,  52 })
#define NORM_ABOUT_RECT     ((AugmaRect){  540, 180,  840, 720 })
#define NORM_CONFLICT_RECT  ((AugmaRect){  590, 260,  740, 560 })
#define NORM_SCAN_RECT      ((AugmaRect){  410, 150, 1100, 780 })
#define NORM_OTA_RECT       ((AugmaRect){  640, 360,  640, 320 })

typedef struct {
    AugmaTheme base;
    AugmaTextCtx tc;

    PangoFontDescription *f_hero;
    PangoFontDescription *f_title;
    PangoFontDescription *f_header;
    PangoFontDescription *f_row_bold;
    PangoFontDescription *f_row;
    PangoFontDescription *f_small;
    PangoFontDescription *f_badge;

    AugmaRect clip_rects[8];
    size_t n_clip_rects;

    cairo_surface_t *trans_cache;
    AugmaRect trans_bounds;
    uint32_t trans_serial;
    AugmaScreen trans_screen;
    AugmaColorScheme trans_scheme;
} NormalTheme;

/* Primitives */
void norm_set_rgba(cairo_t *cr, AugmaColor c);
void norm_round_rect(cairo_t *cr, double x, double y, double w, double h, double r);
void norm_draw_panel(cairo_t *cr, AugmaRect r, double rad, const NormalPalette *pal,
                     const AugmaColor *border_override);
void norm_draw_focus_row(cairo_t *cr, AugmaRect r, double rad, const NormalPalette *pal,
                         bool danger);
void norm_draw_divider(cairo_t *cr, double x1, double x2, double y, const NormalPalette *pal);
void norm_draw_progress(cairo_t *cr, double x, double y, double w, double h,
                        double frac, const AugmaColor *fill_col, const NormalPalette *pal);
double norm_measure_badge(NormalTheme *t, const char *text);
double norm_draw_badge(NormalTheme *t, cairo_t *cr, double x, double y, double h,
                       const char *text, AugmaBadgeStyle style, const NormalPalette *pal);
void norm_draw_toggle(cairo_t *cr, double x, double y, bool on, const NormalPalette *pal);
void norm_draw_logo(cairo_t *cr, void *logo_ptr, AugmaRect box, const NormalPalette *pal);
bool norm_band_color(const char *net, AugmaColor *out);
bool norm_clip_hits(const NormalTheme *t, AugmaRect r);

/* Screen Painters */
void norm_paint_banner(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_drawer(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_settings(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_tools(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_splash(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_volume(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_zap(NormalTheme *t, cairo_t *cr, const AugmaView *v);
AugmaRect norm_alert_bounds(NormalTheme *t, const AugmaView *v);
void norm_paint_alert(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_ota(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_about(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_conflict(NormalTheme *t, cairo_t *cr, const AugmaView *v);
void norm_paint_scan_wizard(NormalTheme *t, cairo_t *cr, const AugmaView *v);
