#include "core/i18n.h"
#include "themes/sao/sao.h"
#include "themes/sao/sao_style.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SAO_STALLED_RECT ((AugmaRect){ 1510, 132, 370, 76 })

static AugmaTheme *sao_create(const AugmaThemeEnv *env) {
    SaoTheme *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->base.ops = &augma_theme_sao;
    augma_text_ctx_init(&t->tc, env ? env->font_family : NULL);

    const char *fam = t->tc.font_family;
    t->f_hero      = augma_font_desc_new(fam, 62.0, PANGO_WEIGHT_BOLD);
    t->f_clock     = augma_font_desc_new(fam, 54.0, PANGO_WEIGHT_BOLD);
    t->f_header    = augma_font_desc_new(fam, 38.0, PANGO_WEIGHT_BOLD);
    t->f_panel_hdr = augma_font_desc_new(fam, 34.0, PANGO_WEIGHT_BOLD);
    t->f_title     = augma_font_desc_new(fam, 33.0, PANGO_WEIGHT_BOLD);
    t->f_visor_clk = augma_font_desc_new(fam, 48.0, PANGO_WEIGHT_BOLD);
    t->f_cat       = augma_font_desc_new(fam, 28.0, PANGO_WEIGHT_BOLD);
    t->f_row_bold  = augma_font_desc_new(fam, 27.0, PANGO_WEIGHT_BOLD);
    t->f_row       = augma_font_desc_new(fam, 26.0, PANGO_WEIGHT_NORMAL);
    t->f_syn       = augma_font_desc_new(fam, 25.0, PANGO_WEIGHT_NORMAL);
    t->f_badge     = augma_font_desc_new(fam, 23.0, PANGO_WEIGHT_BOLD);
    t->f_small     = augma_font_desc_new(fam, 22.0, PANGO_WEIGHT_NORMAL);
    for (int i = 0; i < AUGMA_CAT__COUNT; i++) {
        char title[32], subtitle[48];
        augma_settings_category_meta((AugmaSettingCategory)i, env ? env->locale : NULL,
                                     title, subtitle);
        augma_text_prewarm_label(&t->tc, t->f_cat, SAO_SETTINGS_CARD_W - 32, title);
        augma_text_prewarm_label(&t->tc, t->f_small, SAO_SETTINGS_CARD_W - 32, subtitle);
    }
    return &t->base;
}

static void sao_destroy(AugmaTheme *theme) {
    SaoTheme *t = (SaoTheme *)theme;
    if (!t) return;
    for (size_t i = 0; i < 2; i++) {
        if (t->settings_card_cache[i]) cairo_surface_destroy(t->settings_card_cache[i]);
        if (t->tools_card_cache[i]) cairo_surface_destroy(t->tools_card_cache[i]);
    }
    if (t->settings_warm_cache) cairo_surface_destroy(t->settings_warm_cache);
    if (t->trans_cache) {
        cairo_surface_destroy(t->trans_cache);
        t->trans_cache = NULL;
    }
    pango_font_description_free(t->f_hero);
    pango_font_description_free(t->f_clock);
    pango_font_description_free(t->f_header);
    pango_font_description_free(t->f_panel_hdr);
    pango_font_description_free(t->f_title);
    pango_font_description_free(t->f_visor_clk);
    pango_font_description_free(t->f_cat);
    pango_font_description_free(t->f_row_bold);
    pango_font_description_free(t->f_row);
    pango_font_description_free(t->f_syn);
    pango_font_description_free(t->f_badge);
    pango_font_description_free(t->f_small);
    augma_text_ctx_free(&t->tc);
    free(t);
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

static bool has_top_visor(AugmaScreen s) {
    return s == SCREEN_INFO_BANNER || s == SCREEN_CHANNEL_DRAWER ||
           s == SCREEN_SETTINGS || s == SCREEN_ABOUT ||
           s == SCREEN_TUNER_CONFLICT || s == SCREEN_SCAN_WIZARD || s == SCREEN_NUMERIC_ZAP;
}

static bool show_stalled_pill(const AugmaView *v) {
    return v->live == LIVE_STALLED && v->screen != SCREEN_STANDBY && !v->alert.visible;
}

static const AugmaRect QUICK_TOOLS_RECT = { 1410, 190, 460, 600 };

static void paint_tools_card(SaoTheme *t, cairo_t *cr, const SaoPalette *pal) {
    cairo_matrix_t matrix;
    cairo_get_matrix(cr, &matrix);
    if (matrix.xx != 1.0 || matrix.yy != 1.0 || matrix.xy != 0.0 || matrix.yx != 0.0) {
        sao_draw_card(cr, QUICK_TOOLS_RECT, SAO_RAD_MAIN, 68, pal, NULL, NULL);
        return;
    }
    size_t index = pal->is_dark ? 1 : 0;
    if (!t->tools_card_cache[index]) {
        t->tools_card_cache[index] = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
            QUICK_TOOLS_RECT.w + 8, QUICK_TOOLS_RECT.h + 8);
        cairo_t *cache = cairo_create(t->tools_card_cache[index]);
        cairo_translate(cache, 4 - QUICK_TOOLS_RECT.x, 4 - QUICK_TOOLS_RECT.y);
        sao_draw_card(cache, QUICK_TOOLS_RECT, SAO_RAD_MAIN, 68, pal, NULL, NULL);
        cairo_destroy(cache);
        cairo_surface_flush(t->tools_card_cache[index]);
    }
    cairo_save(cr);
    cairo_rectangle(cr, QUICK_TOOLS_RECT.x - 4, QUICK_TOOLS_RECT.y - 4,
                    QUICK_TOOLS_RECT.w + 8, QUICK_TOOLS_RECT.h + 8);
    cairo_clip(cr);
    cairo_set_source_surface(cr, t->tools_card_cache[index],
                             QUICK_TOOLS_RECT.x - 4, QUICK_TOOLS_RECT.y - 4);
    cairo_paint(cr);
    cairo_restore(cr);
}

static void paint_quick_tools(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    paint_tools_card(t, cr, pal);
    AugmaRect header = {1434, 204, 410, 42};
    if (sao_clip_hits(t, header))
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        header, AUGMA_ALIGN_LEFT,
                        AUGMA_VALIGN_MIDDLE, 1, false, _("sao.theme.tools"));
    for (size_t i = 0; i < v->tools.n_rows; i++) {
        int y = 274 + (int)i * 88;
        if (!sao_clip_hits(t, (AugmaRect){1426, y - 2, 428, 80})) continue;
        bool selected = i == v->tools.focus_row;
        cairo_save(cr);
        sao_round_rect(cr, 1428, y, 424, 76, 10);
        sao_set_rgba(cr, selected ? pal->focus_fill : pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, selected ? pal->focus_stroke : pal->divider);
        cairo_set_line_width(cr, selected ? 2 : 1);
        cairo_stroke(cr);
        cairo_restore(cr);
        augma_text_draw(&t->tc, cr, t->f_row, pal->ink_primary,
                        (AugmaRect){1442, y, 270, 76}, AUGMA_ALIGN_LEFT,
                        AUGMA_VALIGN_MIDDLE, 1, false, v->tools.rows[i].label);
        augma_text_draw(&t->tc, cr, t->f_small, selected ? pal->focus_stroke : pal->ink_secondary,
                        (AugmaRect){1712, y, 124, 76}, AUGMA_ALIGN_RIGHT,
                        AUGMA_VALIGN_MIDDLE, 1, true, v->tools.rows[i].value_text);
    }
    AugmaRect footer = {1432, 742, 420, 34};
    if (sao_clip_hits(t, footer))
        augma_text_draw(&t->tc, cr, t->f_badge, pal->ink_secondary,
                        footer, AUGMA_ALIGN_LEFT,
                        AUGMA_VALIGN_MIDDLE, 1, false, _("sao.theme.navigation_hint"));
}

static void sao_prewarm(AugmaTheme *theme, const AugmaView *view, const AugmaView *settings_view,
                        const AugmaSettingsRegistry *settings) {
    SaoTheme *t = (SaoTheme *)theme;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
        QUICK_TOOLS_RECT.w + 8, QUICK_TOOLS_RECT.h + 8);
    cairo_t *cr = cairo_create(surface);
    cairo_translate(cr, 4 - QUICK_TOOLS_RECT.x, 4 - QUICK_TOOLS_RECT.y);
    paint_quick_tools(t, cr, view);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    const int32_t label_width = (SAO_SETTINGS_SUB_RECT.w - 56) / 2 - 20;
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 860, 100);
    cr = cairo_create(surface);
    const SaoPalette *pal = sao_pal(view);
    for (size_t c = 0; c < augma_settings_category_count(settings); c++) {
        AugmaSettingCategory cat = augma_settings_category_at(settings, c);
        char title[32], subtitle[48];
        augma_settings_category_meta(cat, NULL, title, subtitle);
        augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->ink_primary,
                        (AugmaRect){0, 0, 860, 54}, AUGMA_ALIGN_LEFT,
                        AUGMA_VALIGN_MIDDLE, 1, false, title);
        size_t count = augma_settings_item_count(settings, cat);
        for (size_t i = 0; i < count && i < 5; i++) {
            const AugmaSettingEntry *entry = augma_settings_item_at(settings, cat, i);
            if (!entry || !entry->desc) continue;
            augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                            (AugmaRect){0, 0, label_width, 38}, AUGMA_ALIGN_LEFT,
                            AUGMA_VALIGN_MIDDLE, 1, false, _(entry->desc->label));
            if (entry->desc->hint[0])
                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                                (AugmaRect){0, 52, label_width - 8, 32}, AUGMA_ALIGN_LEFT,
                                AUGMA_VALIGN_MIDDLE, 1, false, _(entry->desc->hint));
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    t->settings_warm_cache = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
        SAO_SETTINGS_RECT.w, SAO_SETTINGS_RECT.h);
    t->settings_warm_view = *settings_view;
    cr = cairo_create(t->settings_warm_cache);
    cairo_translate(cr, -SAO_SETTINGS_RECT.x, -SAO_SETTINGS_RECT.y);
    sao_paint_settings(t, cr, settings_view);
    cairo_destroy(cr);
    cairo_surface_flush(t->settings_warm_cache);
}

static size_t sao_bounds(AugmaTheme *theme, const AugmaView *v, AugmaRect *out, size_t max) {
    SaoTheme *t = (SaoTheme *)theme;
    if (!v || !out || max == 0) return 0;
    size_t n = 0;

    if (show_stalled_pill(v) && n < max)
        out[n++] = pad_rect(SAO_STALLED_RECT, 3);

    if (v->screen == SCREEN_SPLASH || v->screen == SCREEN_OTA) {
        out[n++] = (AugmaRect){ 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H };
        return n;
    }

    if (has_top_visor(v->screen) && n < max) {
        out[n++] = pad_rect(SAO_VISOR_TOP_RECT, 3);
    }

    switch (v->screen) {
    case SCREEN_INFO_BANNER:
        if (n < max) out[n++] = pad_rect(SAO_BANNER_RECT, 3);
        break;
    case SCREEN_CHANNEL_DRAWER:
        if (n < max) out[n++] = pad_rect(SAO_DRAWER_RECT, 3);
        break;
    case SCREEN_QUICK_TOOLS:
        if (n < max) out[n++] = pad_rect(QUICK_TOOLS_RECT, 3);
        break;
    case SCREEN_SETTINGS:
        if (n < max) out[n++] = pad_rect(SAO_SETTINGS_RECT, 3);
        break;
    case SCREEN_ABOUT:
        if (n < max) out[n++] = pad_rect(SAO_ABOUT_RECT, 3);
        break;
    case SCREEN_TUNER_CONFLICT:
        if (n < max) out[n++] = pad_rect(SAO_CONFLICT_RECT, 3);
        break;
    case SCREEN_SCAN_WIZARD:
        if (n < max) out[n++] = pad_rect(SAO_SCAN_WIZARD_RECT, 3);
        break;
    case SCREEN_NUMERIC_ZAP:
        if (n < max) out[n++] = pad_rect(SAO_ZAP_RECT, 3);
        break;
    case SCREEN_IDLE:
    case SCREEN_STANDBY:
    default:
        break;
    }

    if (v->alert.visible && n < max) {
        out[n++] = pad_rect(sao_alert_bounds(t, v), 3);
    }
    if (v->volume.visible && n < max) {
        out[n++] = pad_rect(SAO_VOLUME_RECT, 3);
    }
    return n;
}

static size_t sao_damage(AugmaTheme *theme, const AugmaView *prev, const AugmaView *next,
                         AugmaRect *out, size_t max) {
    (void)theme;
    if (!prev || !next || !out || max < 4) return (size_t)-1;
    if (prev->screen != next->screen || prev->color_scheme != next->color_scheme) return (size_t)-1;
    if (prev->transition_t < 1.0f || next->transition_t < 1.0f) return (size_t)-1;
    if (prev->alert.visible != next->alert.visible ||
        (next->alert.visible && (prev->alert.is_error != next->alert.is_error ||
         memcmp(&prev->alert.err, &next->alert.err, sizeof(prev->alert.err)) != 0))) {
        return (size_t)-1;
    }

    bool vol_changed = (prev->volume.visible != next->volume.visible) ||
                       (next->volume.visible &&
                        (prev->volume.level != next->volume.level ||
                         prev->volume.muted != next->volume.muted));

    size_t n = 0;
    if (show_stalled_pill(prev) != show_stalled_pill(next))
        return (size_t)-1;
    if (vol_changed && n < max) {
        out[n++] = pad_rect(SAO_VOLUME_RECT, 3);
    }

    switch (next->screen) {
    case SCREEN_IDLE:
    case SCREEN_STANDBY:
        return n;

    case SCREEN_SPLASH:
    case SCREEN_OTA:
    case SCREEN_ABOUT:
    case SCREEN_TUNER_CONFLICT:
    case SCREEN_SCAN_WIZARD:
        return (size_t)-1;

    case SCREEN_QUICK_TOOLS:
        if (prev->tools.n_rows != next->tools.n_rows) return (size_t)-1;
        for (size_t i = 0; i < next->tools.n_rows; i++) {
            if (memcmp(&prev->tools.rows[i], &next->tools.rows[i], sizeof(next->tools.rows[i])) != 0 ||
                ((i == prev->tools.focus_row) != (i == next->tools.focus_row))) {
                if (n == max) return (size_t)-1;
                out[n++] = pad_rect((AugmaRect){1428, 274 + (int32_t)i * 88, 424, 76}, 3);
            }
        }
        return n;

    case SCREEN_INFO_BANNER:
        if (memcmp(&prev->current, &next->current, sizeof(prev->current)) == 0 &&
            prev->live == next->live &&
            prev->epg == next->epg &&
            memcmp(&prev->now, &next->now, sizeof(prev->now)) == 0 &&
            memcmp(&prev->next, &next->next, sizeof(prev->next)) == 0 &&
            prev->n_badges == next->n_badges &&
            memcmp(prev->badges, next->badges, sizeof(prev->badges)) == 0 &&
            memcmp(prev->summary, next->summary, sizeof(prev->summary)) == 0) {
            if (prev->wall_ms / 1000 != next->wall_ms / 1000) {
                out[n++] = pad_rect(SAO_BANNER_GAUGE, 3);
                if (prev->wall_ms / 60000 != next->wall_ms / 60000) {
                    out[n++] = pad_rect((AugmaRect){ 842, 32, 236, 72 }, 3);
                }
            }
            return n;
        }
        return (size_t)-1;

    case SCREEN_CHANNEL_DRAWER:
        if (!memcmp(&prev->drawer, &next->drawer, sizeof(next->drawer)) &&
            !memcmp(&prev->remote, &next->remote, sizeof(next->remote)) &&
            prev->live == next->live && prev->os_telemetry == next->os_telemetry &&
            prev->insp_service_id == next->insp_service_id) {
            if (prev->wall_ms / 60000 != next->wall_ms / 60000)
                out[n++] = pad_rect((AugmaRect){ 842, 32, 236, 72 }, 3);
            if (prev->wall_ms / 1000 != next->wall_ms / 1000) {
                if (max - n < 7) return (size_t)-1;
                for (size_t i = 0; i < next->drawer.n_rows && i < 6; i++) {
                    if (!next->drawer.rows[i].now.valid) continue;
                    out[n++] = pad_rect((AugmaRect){
                        SAO_DRAWER_LIST_X + 16,
                        SAO_DRAWER_LIST_Y + (int32_t)i * SAO_DRAWER_ROW_PITCH + SAO_DRAWER_ROW_H - 11,
                        SAO_DRAWER_LIST_W - 32, 5
                    }, 3);
                }
                if (next->drawer.insp_now.valid)
                    out[n++] = pad_rect((AugmaRect){ SAO_DRAWER_INSP_X + 18, 482,
                                                   SAO_DRAWER_INSP_W - 36, 13 }, 3);
            }
            return n;
        }
        if (prev->drawer.active_tab == next->drawer.active_tab &&
            prev->drawer.first_index == next->drawer.first_index &&
            prev->drawer.n_rows == next->drawer.n_rows &&
            prev->drawer.list == next->drawer.list) {
            if (prev->drawer.focus_row != next->drawer.focus_row) {
                out[n++] = pad_rect((AugmaRect){
                    SAO_DRAWER_LIST_X,
                    SAO_DRAWER_LIST_Y + (int32_t)prev->drawer.focus_row * SAO_DRAWER_ROW_PITCH,
                    SAO_DRAWER_LIST_W, SAO_DRAWER_ROW_H
                }, 3);
                out[n++] = pad_rect((AugmaRect){
                    SAO_DRAWER_LIST_X,
                    SAO_DRAWER_LIST_Y + (int32_t)next->drawer.focus_row * SAO_DRAWER_ROW_PITCH,
                    SAO_DRAWER_LIST_W, SAO_DRAWER_ROW_H
                }, 3);
                out[n++] = pad_rect((AugmaRect){ SAO_DRAWER_INSP_X, 212, SAO_DRAWER_INSP_W, 742 }, 3);
                return n;
            }
        }
        return (size_t)-1;

    case SCREEN_SETTINGS:
        if (prev->settings.active_cat != next->settings.active_cat &&
            prev->settings.n_cats == next->settings.n_cats &&
            !memcmp(prev->settings.cats, next->settings.cats, sizeof(next->settings.cats)) &&
            prev->settings.rail_focused == next->settings.rail_focused &&
            prev->settings.logout_focused == next->settings.logout_focused &&
            !prev->settings.sources_open && !next->settings.sources_open &&
            !prev->settings.local_editor && !next->settings.local_editor &&
            !prev->settings.about_card_open && !next->settings.about_card_open &&
            !prev->settings.text_editing && !next->settings.text_editing && max >= 6) {
            out[n++] = pad_rect((AugmaRect){ 40,
                SAO_SETTINGS_RAIL_Y + (int32_t)prev->settings.active_cat * SAO_SETTINGS_PILL_PITCH,
                530, SAO_SETTINGS_PILL_H }, 8);
            out[n++] = pad_rect((AugmaRect){ 40,
                SAO_SETTINGS_RAIL_Y + (int32_t)next->settings.active_cat * SAO_SETTINGS_PILL_PITCH,
                530, SAO_SETTINGS_PILL_H }, 8);
            out[n++] = pad_rect(SAO_SETTINGS_SUB_RECT, 8);
            out[n++] = pad_rect(SAO_SETTINGS_DOCK_RECT, 3);
            if (prev->live != next->live || prev->os_telemetry != next->os_telemetry)
                out[n++] = pad_rect(SAO_VISOR_TOP_RECT, 3);
            else if (prev->wall_ms / 60000 != next->wall_ms / 60000)
                out[n++] = pad_rect((AugmaRect){ 842, 32, 236, 72 }, 3);
            return n;
        }
        if (!memcmp(&prev->settings, &next->settings, sizeof(next->settings))) {
            if (prev->live != next->live || prev->os_telemetry != next->os_telemetry)
                out[n++] = pad_rect(SAO_VISOR_TOP_RECT, 3);
            else if (prev->wall_ms / 60000 != next->wall_ms / 60000)
                out[n++] = pad_rect((AugmaRect){ 842, 32, 236, 72 }, 3);
            return n;
        }
        if (prev->settings.active_cat == next->settings.active_cat &&
            prev->settings.sources_open == next->settings.sources_open &&
            prev->settings.local_editor == next->settings.local_editor &&
            prev->settings.rail_focused == next->settings.rail_focused &&
            prev->settings.logout_focused == next->settings.logout_focused &&
            prev->settings.about_card_open == next->settings.about_card_open &&
            prev->settings.first_index == next->settings.first_index &&
            prev->settings.n_rows == next->settings.n_rows &&
            !prev->settings.text_editing && !next->settings.text_editing) {
            if (!next->settings.rail_focused && prev->settings.focus_row != next->settings.focus_row) {
                out[n++] = pad_rect((AugmaRect){
                    SAO_SETTINGS_SUB_RECT.x + 18,
                    SAO_SETTINGS_ROW_Y + (int32_t)prev->settings.focus_row * SAO_SETTINGS_ROW_PITCH,
                    SAO_SETTINGS_SUB_RECT.w - 44, SAO_SETTINGS_ROW_H
                }, 3);
                out[n++] = pad_rect((AugmaRect){
                    SAO_SETTINGS_SUB_RECT.x + 18,
                    SAO_SETTINGS_ROW_Y + (int32_t)next->settings.focus_row * SAO_SETTINGS_ROW_PITCH,
                    SAO_SETTINGS_SUB_RECT.w - 44, SAO_SETTINGS_ROW_H
                }, 3);
                out[n++] = pad_rect(SAO_SETTINGS_STATUS_RECT, 3);
                return n;
            }
            if (memcmp(&prev->settings.status, &next->settings.status, sizeof(prev->settings.status)) != 0) {
                out[n++] = pad_rect(SAO_SETTINGS_STATUS_RECT, 3);
                return n;
            }
        }
        return (size_t)-1;

    case SCREEN_NUMERIC_ZAP:
        out[n++] = pad_rect(SAO_ZAP_RECT, 3);
        return n;
    }
    return (size_t)-1;
}

static void sao_clip_begin(SaoTheme *t, cairo_t *cr) {
    t->n_clip_rects = 0;
    cairo_rectangle_list_t *rl = cairo_copy_clip_rectangle_list(cr);
    if (rl && rl->status == CAIRO_STATUS_SUCCESS &&
        rl->num_rectangles > 0 && rl->num_rectangles <= 16) {
        for (int i = 0; i < rl->num_rectangles; i++) {
            const cairo_rectangle_t *rr = &rl->rectangles[i];
            int32_t x1 = (int32_t)floor(rr->x) - 1;
            int32_t y1 = (int32_t)floor(rr->y) - 1;
            int32_t x2 = (int32_t)ceil(rr->x + rr->width) + 1;
            int32_t y2 = (int32_t)ceil(rr->y + rr->height) + 1;
            t->clip_rects[t->n_clip_rects++] = (AugmaRect){ x1, y1, x2 - x1, y2 - y1 };
        }
    }
    if (rl) cairo_rectangle_list_destroy(rl);
}

static void paint_content(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    sao_clip_begin(t, cr);

    if (v->screen == SCREEN_SPLASH) {
        sao_paint_splash(t, cr, v);
        if (v->alert.visible && sao_clip_hits(t, sao_alert_bounds(t, v)))
            sao_paint_alert(t, cr, v);
        return;
    }

    if (v->screen == SCREEN_OTA) {
        sao_paint_ota(t, cr, v);
        if (v->alert.visible && sao_clip_hits(t, sao_alert_bounds(t, v)))
            sao_paint_alert(t, cr, v);
        return;
    }

    if (has_top_visor(v->screen) && sao_clip_hits(t, SAO_VISOR_TOP_RECT)) {
        sao_paint_visor_top(t, cr, v);
    }

    switch (v->screen) {
    case SCREEN_INFO_BANNER:
        if (sao_clip_hits(t, SAO_BANNER_RECT)) sao_paint_banner(t, cr, v);
        break;
    case SCREEN_QUICK_TOOLS:
        if (sao_clip_hits(t, QUICK_TOOLS_RECT)) paint_quick_tools(t, cr, v);
        break;
    case SCREEN_CHANNEL_DRAWER:
        if (sao_clip_hits(t, SAO_DRAWER_RECT)) sao_paint_drawer(t, cr, v);
        break;
    case SCREEN_SETTINGS:
        if (sao_clip_hits(t, SAO_SETTINGS_RECT)) {
            if (t->settings_warm_cache && v->color_scheme == t->settings_warm_view.color_scheme &&
                memcmp(&v->settings, &t->settings_warm_view.settings, sizeof(v->settings)) == 0) {
                cairo_save(cr);
                cairo_rectangle(cr, SAO_SETTINGS_RECT.x, SAO_SETTINGS_RECT.y,
                                SAO_SETTINGS_RECT.w, SAO_SETTINGS_RECT.h);
                cairo_clip(cr);
                if (t->rendering_transition_cache) cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                cairo_set_source_surface(cr, t->settings_warm_cache,
                                         SAO_SETTINGS_RECT.x, SAO_SETTINGS_RECT.y);
                cairo_paint(cr);
                cairo_restore(cr);
            } else {
                sao_paint_settings(t, cr, v);
            }
        }
        break;
    case SCREEN_ABOUT:
        if (sao_clip_hits(t, SAO_ABOUT_RECT)) sao_paint_about(t, cr, v);
        break;
    case SCREEN_TUNER_CONFLICT:
        if (sao_clip_hits(t, SAO_CONFLICT_RECT)) sao_paint_conflict(t, cr, v);
        break;
    case SCREEN_SCAN_WIZARD:
        if (sao_clip_hits(t, SAO_SCAN_WIZARD_RECT)) sao_paint_scan_wizard(t, cr, v);
        break;
    case SCREEN_NUMERIC_ZAP:
        if (sao_clip_hits(t, SAO_ZAP_RECT)) sao_paint_zap(t, cr, v);
        break;
    case SCREEN_IDLE:
    case SCREEN_STANDBY:
    default:
        break;
    }

    if (v->alert.visible && sao_clip_hits(t, sao_alert_bounds(t, v))) {
        sao_paint_alert(t, cr, v);
    }
    if (v->volume.visible && sao_clip_hits(t, SAO_VOLUME_RECT)) {
        sao_paint_volume(t, cr, v);
    }
    if (show_stalled_pill(v) && sao_clip_hits(t, SAO_STALLED_RECT)) {
        const SaoPalette *pal = sao_pal(v);
        sao_draw_card(cr, SAO_STALLED_RECT, SAO_RAD_MAIN, 0.0, pal, NULL, &pal->status_err);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        SAO_STALLED_RECT, AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE,
                        1, false, _("sao.theme.video_stalled"));
    }
}

static void sao_paint(AugmaTheme *theme, cairo_t *cr, const AugmaView *v) {
    SaoTheme *t = (SaoTheme *)theme;
    if (!t || !cr || !v) return;

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (v->transition_t > 0.0f && v->transition_t < 0.999f &&
        v->screen != SCREEN_IDLE && v->screen != SCREEN_STANDBY && v->screen != SCREEN_SPLASH) {
        bool cache_valid = t->trans_cache &&
                           t->trans_serial == v->serial &&
                           t->trans_screen == v->screen &&
                           t->trans_scheme == v->color_scheme;
        if (!cache_valid) {
            AugmaRect parts[8];
            size_t n_parts = sao_bounds(&t->base, v, parts, 8);
            AugmaRect bounds = parts[0];
            for (size_t i = 1; i < n_parts; i++) {
                int32_t x1 = bounds.x < parts[i].x ? bounds.x : parts[i].x;
                int32_t y1 = bounds.y < parts[i].y ? bounds.y : parts[i].y;
                int32_t x2 = bounds.x + bounds.w > parts[i].x + parts[i].w
                    ? bounds.x + bounds.w : parts[i].x + parts[i].w;
                int32_t y2 = bounds.y + bounds.h > parts[i].y + parts[i].h
                    ? bounds.y + bounds.h : parts[i].y + parts[i].h;
                bounds = (AugmaRect){x1, y1, x2 - x1, y2 - y1};
            }
            if (t->trans_cache && (t->trans_bounds.w != bounds.w || t->trans_bounds.h != bounds.h)) {
                cairo_surface_destroy(t->trans_cache);
                t->trans_cache = NULL;
            }
            t->trans_bounds = bounds;
            if (!t->trans_cache) {
                t->trans_cache = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                            bounds.w, bounds.h);
            }
            if (t->trans_cache && cairo_surface_status(t->trans_cache) == CAIRO_STATUS_SUCCESS) {
                cairo_t *ccr = cairo_create(t->trans_cache);
                cairo_set_operator(ccr, CAIRO_OPERATOR_SOURCE);
                cairo_set_source_rgba(ccr, 0, 0, 0, 0);
                cairo_paint(ccr);
                cairo_set_operator(ccr, CAIRO_OPERATOR_OVER);
                cairo_translate(ccr, -bounds.x, -bounds.y);
                t->rendering_transition_cache = true;
                paint_content(t, ccr, v);
                t->rendering_transition_cache = false;
                cairo_destroy(ccr);
                t->trans_serial = v->serial;
                t->trans_screen = v->screen;
                t->trans_scheme = v->color_scheme;
                cache_valid = true;
            }
        }
        if (cache_valid) {
            cairo_set_source_surface(cr, t->trans_cache, t->trans_bounds.x, t->trans_bounds.y);
            cairo_paint_with_alpha(cr, (double)v->transition_t);
            return;
        }
        cairo_push_group(cr);
        paint_content(t, cr, v);
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, (double)v->transition_t);
        return;
    }

    if (t->trans_cache) {
        bool reuse = (v->screen != SCREEN_IDLE && v->screen != SCREEN_STANDBY &&
                      v->screen != SCREEN_INFO_BANNER &&
                      t->trans_serial == v->serial &&
                      t->trans_screen == v->screen &&
                      t->trans_scheme == v->color_scheme);
        if (reuse) {
            cairo_set_source_surface(cr, t->trans_cache, t->trans_bounds.x, t->trans_bounds.y);
            cairo_paint(cr);
            cairo_surface_destroy(t->trans_cache);
            t->trans_cache = NULL;
            return;
        }
        cairo_surface_destroy(t->trans_cache);
        t->trans_cache = NULL;
    }
    paint_content(t, cr, v);
}

static int32_t sao_next_frame_ms(AugmaTheme *theme, const AugmaView *v) {
    (void)theme;
    if (!v) return -1;
    if (v->screen == SCREEN_SPLASH) return -1;
    if (v->screen != SCREEN_IDLE && v->screen != SCREEN_STANDBY && v->transition_t < 0.999f) {
        return 16; /* ~160ms ease-out, capped by wl max_fps, stops at t>=1.0 -> 0% CPU */
    }
    if (v->screen == SCREEN_INFO_BANNER) {
        int32_t rem = (int32_t)(1000 - (v->wall_ms % 1000));
        return rem > 0 ? rem : 1000;
    }
    if (v->screen == SCREEN_NUMERIC_ZAP) {
        return 100;
    }
    return -1;
}

const AugmaThemeOps augma_theme_sao = {
    .name = "sao",
    .display_name = "SAO Ordinal Scale",
    .create = sao_create,
    .destroy = sao_destroy,
    .prewarm = sao_prewarm,
    .bounds = sao_bounds,
    .damage = sao_damage,
    .paint = sao_paint,
    .next_frame_ms = sao_next_frame_ms,
};
