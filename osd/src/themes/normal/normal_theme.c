#include "core/i18n.h"
#include "themes/normal/normal.h"
#include "themes/normal/normal_style.h"
#include <stdlib.h>
#include <string.h>

static AugmaTheme *normal_create(const AugmaThemeEnv *env) {
    NormalTheme *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->base.ops = &augma_theme_normal;
    augma_text_ctx_init(&t->tc, env ? env->font_family : NULL);

    const char *fam = t->tc.font_family;
    t->f_hero     = augma_font_desc_new(fam, 56.0, PANGO_WEIGHT_BOLD);
    t->f_header   = augma_font_desc_new(fam, 34.0, PANGO_WEIGHT_BOLD);
    t->f_title    = augma_font_desc_new(fam, 30.0, PANGO_WEIGHT_BOLD);
    t->f_row_bold = augma_font_desc_new(fam, 25.0, PANGO_WEIGHT_BOLD);
    t->f_row      = augma_font_desc_new(fam, 24.0, PANGO_WEIGHT_NORMAL);
    t->f_badge    = augma_font_desc_new(fam, 20.0, PANGO_WEIGHT_BOLD);
    t->f_small    = augma_font_desc_new(fam, 20.0, PANGO_WEIGHT_NORMAL);
    return &t->base;
}

static void normal_destroy(AugmaTheme *theme) {
    NormalTheme *t = (NormalTheme *)theme;
    if (!t) return;
    if (t->trans_cache) cairo_surface_destroy(t->trans_cache);
    pango_font_description_free(t->f_hero);
    pango_font_description_free(t->f_header);
    pango_font_description_free(t->f_title);
    pango_font_description_free(t->f_row_bold);
    pango_font_description_free(t->f_row);
    pango_font_description_free(t->f_badge);
    pango_font_description_free(t->f_small);
    augma_text_ctx_free(&t->tc);
    free(t);
}

static void normal_prewarm(AugmaTheme *theme, const AugmaView *tools, const AugmaView *settings_view,
                           const AugmaSettingsRegistry *settings) {
    (void)theme;
    (void)tools;
    (void)settings_view;
    (void)settings;
}

static AugmaRect pad_rect(AugmaRect r, int32_t pad) {
    int32_t x1 = r.x - pad;
    int32_t y1 = r.y - pad;
    int32_t x2 = r.x + r.w + pad;
    int32_t y2 = r.y + r.h + pad;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > AUGMA_LOGICAL_W) x2 = AUGMA_LOGICAL_W;
    if (y2 > AUGMA_LOGICAL_H) y2 = AUGMA_LOGICAL_H;
    return (AugmaRect){ x1, y1, x2 - x1, y2 - y1 };
}

static bool show_stalled_pill(const AugmaView *v) {
    return v->live == LIVE_STALLED && v->screen != SCREEN_STANDBY && !v->alert.visible;
}

static size_t normal_bounds(AugmaTheme *theme, const AugmaView *v, AugmaRect *out, size_t max) {
    NormalTheme *t = (NormalTheme *)theme;
    if (!v || !out || max == 0) return 0;
    size_t n = 0;

    if (show_stalled_pill(v) && n < max)
        out[n++] = pad_rect(NORM_STALLED_RECT, 6);

    if (v->screen == SCREEN_SPLASH) {
        out[n++] = (AugmaRect){ 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H };
        return n;
    }

    switch (v->screen) {
    case SCREEN_INFO_BANNER:
        if (n < max) out[n++] = pad_rect(NORM_CLOCK_RECT, 6);
        if (n < max) out[n++] = pad_rect(NORM_BANNER_RECT, 6);
        break;
    case SCREEN_CHANNEL_DRAWER:
        if (n < max) out[n++] = pad_rect(NORM_DRAWER_RECT, 6);
        if (n < max) out[n++] = pad_rect(NORM_DRAWER_INSP, 6);
        break;
    case SCREEN_QUICK_TOOLS:
        if (n < max) out[n++] = pad_rect(NORM_TOOLS_RECT, 6);
        break;
    case SCREEN_SETTINGS:
        if (v->settings.text_editing || v->settings.qr_active) {
            out[n++] = (AugmaRect){ 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H };
            return n;
        }
        if (n < max) out[n++] = pad_rect(NORM_SETTINGS_CAT, 6);
        if (n < max) out[n++] = pad_rect(NORM_SETTINGS_SUB, 6);
        break;
    case SCREEN_ABOUT:
        if (n < max) out[n++] = pad_rect(NORM_ABOUT_RECT, 6);
        break;
    case SCREEN_TUNER_CONFLICT:
        if (n < max) out[n++] = pad_rect(NORM_CONFLICT_RECT, 6);
        break;
    case SCREEN_SCAN_WIZARD:
        if (v->scan_wizard.action_open) {
            out[n++] = (AugmaRect){ 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H };
            return n;
        }
        if (n < max) out[n++] = pad_rect(NORM_SCAN_RECT, 6);
        break;
    case SCREEN_OTA:
        if (n < max) out[n++] = pad_rect(NORM_OTA_RECT, 6);
        break;
    case SCREEN_NUMERIC_ZAP:
        if (n < max) out[n++] = pad_rect(NORM_ZAP_RECT, 6);
        break;
    case SCREEN_IDLE:
    case SCREEN_STANDBY:
    default:
        break;
    }

    if (v->alert.visible && n < max)
        out[n++] = pad_rect(norm_alert_bounds(t, v), 6);
    if (v->volume.visible && n < max)
        out[n++] = pad_rect(NORM_VOLUME_RECT, 6);

    return n;
}

static size_t normal_damage(AugmaTheme *theme, const AugmaView *prev, const AugmaView *next,
                            AugmaRect *out, size_t max) {
    (void)theme;
    if (!prev || !next || !out || max < 4) return (size_t)-1;
    if (prev->screen != next->screen || prev->color_scheme != next->color_scheme) return (size_t)-1;
    if (prev->transition_t < 1.0f || next->transition_t < 1.0f) return (size_t)-1;
    if (prev->alert.visible != next->alert.visible ||
        (next->alert.visible && memcmp(&prev->alert, &next->alert, sizeof(prev->alert)) != 0)) {
        return (size_t)-1;
    }
    if (show_stalled_pill(prev) != show_stalled_pill(next)) return (size_t)-1;

    bool vol_changed = (prev->volume.visible != next->volume.visible) ||
                       (next->volume.visible &&
                        (prev->volume.level != next->volume.level ||
                         prev->volume.muted != next->volume.muted));

    size_t n = 0;
    if (vol_changed && n < max) out[n++] = pad_rect(NORM_VOLUME_RECT, 6);

    if (next->screen == SCREEN_IDLE || next->screen == SCREEN_STANDBY) return n;
    return (size_t)-1;
}

static void paint_content(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    t->n_clip_rects = 0;

    switch (v->screen) {
    case SCREEN_SPLASH:
        norm_paint_splash(t, cr, v);
        return;
    case SCREEN_INFO_BANNER:
        norm_paint_banner(t, cr, v);
        break;
    case SCREEN_CHANNEL_DRAWER:
        norm_paint_drawer(t, cr, v);
        break;
    case SCREEN_QUICK_TOOLS:
        norm_paint_tools(t, cr, v);
        break;
    case SCREEN_SETTINGS:
        norm_paint_settings(t, cr, v);
        break;
    case SCREEN_ABOUT:
        norm_paint_about(t, cr, v);
        break;
    case SCREEN_TUNER_CONFLICT:
        norm_paint_conflict(t, cr, v);
        break;
    case SCREEN_SCAN_WIZARD:
        norm_paint_scan_wizard(t, cr, v);
        break;
    case SCREEN_OTA:
        norm_paint_ota(t, cr, v);
        break;
    case SCREEN_NUMERIC_ZAP:
        norm_paint_zap(t, cr, v);
        break;
    case SCREEN_IDLE:
    case SCREEN_STANDBY:
    default:
        break;
    }

    if (v->alert.visible) norm_paint_alert(t, cr, v);
    if (v->volume.visible) norm_paint_volume(t, cr, v);

    if (show_stalled_pill(v)) {
        const NormalPalette *pal = norm_pal(v);
        norm_draw_panel(cr, NORM_STALLED_RECT, NORM_RAD_ROW, pal, &pal->status_err);
        augma_text_draw(&t->tc, cr, t->f_small, pal->status_err,
                        NORM_STALLED_RECT, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE,
                        1, false, _("normal.video.stalled"));
    }
}

static void normal_paint(AugmaTheme *theme, cairo_t *cr, const AugmaView *v) {
    NormalTheme *t = (NormalTheme *)theme;
    if (!t || !cr || !v) return;

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (v->transition_t > 0.0f && v->transition_t < 0.999f &&
        v->screen != SCREEN_IDLE && v->screen != SCREEN_STANDBY && v->screen != SCREEN_SPLASH) {
        cairo_push_group(cr);
        paint_content(t, cr, v);
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, (double)v->transition_t);
        return;
    }
    paint_content(t, cr, v);
}

static int32_t normal_next_frame_ms(AugmaTheme *theme, const AugmaView *v) {
    (void)theme;
    if (!v) return -1;
    if (v->screen == SCREEN_SPLASH) return -1;
    if (v->screen != SCREEN_IDLE && v->screen != SCREEN_STANDBY && v->transition_t < 0.999f) {
        return 16;
    }
    if (v->screen == SCREEN_INFO_BANNER) {
        int32_t rem = (int32_t)(1000 - (v->wall_ms % 1000));
        return rem > 0 ? rem : 1000;
    }
    if (v->screen == SCREEN_NUMERIC_ZAP) return 100;
    return -1;
}

const AugmaThemeOps augma_theme_normal = {
    .name = "normal",
    .display_name = "Normal (Slim)",
    .create = normal_create,
    .destroy = normal_destroy,
    .prewarm = normal_prewarm,
    .bounds = normal_bounds,
    .damage = normal_damage,
    .paint = normal_paint,
    .next_frame_ms = normal_next_frame_ms,
};
