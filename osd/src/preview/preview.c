#include "preview/preview.h"
#include "backend/tv/tv.h"
#include "core/app.h"
#include "core/errors.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/ui.h"
#include "presenter/presenter.h"
#include "theme/theme.h"
#include "util/logo_cache.h"
#include <cairo.h>
#include <json-c/json.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static void mkdir_p(const char *dir) {
    char tmp[512];
    augma_strlcpy(tmp, dir, sizeof(tmp));
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static double now_mono_ms_hi(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static int64_t parse_iso8601_jst(const char *iso) {
    int Y = 2026, M = 12, D = 1, h = 20, m = 36, s = 0;
    if (iso && iso[0]) {
        sscanf(iso, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s);
    }
    setenv("TZ", "Asia/Tokyo", 1);
    tzset();
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = Y - 1900;
    tm.tm_mon = M - 1;
    tm.tm_mday = D;
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = s;
    tm.tm_isdst = 0;
    time_t t = mktime(&tm);
    return (int64_t)t * 1000LL;
}

static const char *screen_name(AugmaScreen s) {
    switch (s) {
    case SCREEN_IDLE:           return "IDLE";
    case SCREEN_SPLASH:         return "SPLASH";
    case SCREEN_INFO_BANNER:    return "INFO_BANNER";
    case SCREEN_CHANNEL_DRAWER: return "CHANNEL_DRAWER";
    case SCREEN_SETTINGS:       return "SETTINGS_MENU";
    case SCREEN_ABOUT:          return "ABOUT_AUGMA";
    case SCREEN_TUNER_CONFLICT: return "TUNER_CONFLICT";
    case SCREEN_OTA:            return "OTA";
    case SCREEN_NUMERIC_ZAP:    return "NUMERIC_ZAP";
    case SCREEN_STANDBY:        return "STANDBY";
    default:                    return "UNKNOWN";
    }
}

static bool is_surface_fully_transparent(cairo_surface_t *surf) {
    cairo_surface_flush(surf);
    const unsigned char *data = cairo_image_surface_get_data(surf);
    int w = cairo_image_surface_get_width(surf);
    int h = cairo_image_surface_get_height(surf);
    int stride = cairo_image_surface_get_stride(surf);
    for (int y = 0; y < h; y++) {
        const uint32_t *row = (const uint32_t *)(data + y * stride);
        for (int x = 0; x < w; x++) {
            if (row[x] != 0) return false;
        }
    }
    return true;
}

/* Daytime Tokyo / Ginza bright sky & glass towers backdrop for Light Mode composite review */
static void paint_daytime_tokyo_backdrop(cairo_t *cr, int w, int h) {
    cairo_save(cr);
    /* Bright azure daytime sky */
    cairo_pattern_t *sky = cairo_pattern_create_linear(0, 0, 0, h * 0.72);
    cairo_pattern_add_color_stop_rgb(sky, 0.00, 0.24, 0.56, 0.88);
    cairo_pattern_add_color_stop_rgb(sky, 0.52, 0.55, 0.79, 0.96);
    cairo_pattern_add_color_stop_rgb(sky, 1.00, 0.85, 0.93, 0.98);
    cairo_set_source(cr, sky);
    cairo_paint(cr);
    cairo_pattern_destroy(sky);

    /* Soft sunlit clouds */
    static const double CLOUDS[][3] = {
        { 260, 190, 170 }, { 420, 175, 130 }, { 1420, 165, 195 },
        { 1590, 185, 145 }, { 880, 230, 150 },
    };
    for (size_t i = 0; i < sizeof(CLOUDS) / sizeof(CLOUDS[0]); i++) {
        cairo_pattern_t *cl = cairo_pattern_create_radial(
            CLOUDS[i][0], CLOUDS[i][1], 10, CLOUDS[i][0], CLOUDS[i][1], CLOUDS[i][2]);
        cairo_pattern_add_color_stop_rgba(cl, 0.0, 1.0, 1.0, 1.0, 0.65);
        cairo_pattern_add_color_stop_rgba(cl, 1.0, 1.0, 1.0, 1.0, 0.0);
        cairo_set_source(cr, cl);
        cairo_paint(cr);
        cairo_pattern_destroy(cl);
    }

    /* Distant Ginza / Shibuya glass buildings */
    static const int BLDGS[][4] = {
        {   30, 125, 430, 0 }, {  175, 105, 510, 1 }, {  295, 145, 460, 0 },
        {  460, 115, 560, 1 }, {  595, 130, 420, 0 }, {  745,  95, 590, 1 },
        {  860, 155, 490, 0 }, { 1035, 120, 440, 1 }, { 1175, 145, 620, 0 },
        { 1340, 110, 520, 1 }, { 1470, 155, 650, 0 }, { 1645, 125, 480, 1 },
        { 1790, 115, 410, 0 },
    };
    for (size_t i = 0; i < sizeof(BLDGS) / sizeof(BLDGS[0]); i++) {
        int bx = BLDGS[i][0], bw = BLDGS[i][1], bh = BLDGS[i][2], style = BLDGS[i][3];
        int by = h - bh;
        cairo_pattern_t *bp = cairo_pattern_create_linear(bx, by, bx + bw, by + bh);
        if (style == 0) {
            cairo_pattern_add_color_stop_rgb(bp, 0.0, 0.56, 0.69, 0.80);
            cairo_pattern_add_color_stop_rgb(bp, 1.0, 0.34, 0.47, 0.60);
        } else {
            cairo_pattern_add_color_stop_rgb(bp, 0.0, 0.72, 0.80, 0.88);
            cairo_pattern_add_color_stop_rgb(bp, 1.0, 0.45, 0.55, 0.66);
        }
        cairo_set_source(cr, bp);
        cairo_rectangle(cr, bx, by, bw, bh);
        cairo_fill(cr);
        cairo_pattern_destroy(bp);

        /* Glass facade reflection grid */
        cairo_set_source_rgba(cr, 0.92, 0.97, 1.0, 0.35);
        for (int wy = by + 16; wy < h - 180; wy += 22) {
            cairo_rectangle(cr, bx + 8, wy, bw - 16, 10);
            cairo_fill(cr);
        }
    }

    /* Sunlit boulevard / Ginza crossing hint at bottom */
    cairo_pattern_t *road = cairo_pattern_create_linear(0, h * 0.76, 0, h);
    cairo_pattern_add_color_stop_rgb(road, 0.0, 0.46, 0.52, 0.59);
    cairo_pattern_add_color_stop_rgb(road, 1.0, 0.25, 0.30, 0.37);
    cairo_set_source(cr, road);
    cairo_rectangle(cr, 0, h * 0.76, w, h * 0.24);
    cairo_fill(cr);
    cairo_pattern_destroy(road);

    /* Crosswalk stripes */
    cairo_set_source_rgba(cr, 0.95, 0.97, 1.0, 0.35);
    for (int cx = 140; cx < w - 140; cx += 90) {
        cairo_rectangle(cr, cx, h * 0.84, 46, 80);
        cairo_fill(cr);
    }

    cairo_restore(cr);
}

/* Cinema night Tokyo skyline backdrop for Dark Mode composite review */
static void paint_night_tokyo_backdrop(cairo_t *cr, int w, int h) {
    cairo_save(cr);
    cairo_pattern_t *sky = cairo_pattern_create_linear(0, 0, 0, h);
    cairo_pattern_add_color_stop_rgb(sky, 0.00, 0.03, 0.05, 0.11);
    cairo_pattern_add_color_stop_rgb(sky, 0.48, 0.08, 0.13, 0.23);
    cairo_pattern_add_color_stop_rgb(sky, 0.72, 0.16, 0.14, 0.25);
    cairo_pattern_add_color_stop_rgb(sky, 1.00, 0.04, 0.06, 0.10);
    cairo_set_source(cr, sky);
    cairo_paint(cr);
    cairo_pattern_destroy(sky);

    cairo_pattern_t *glow = cairo_pattern_create_radial(w * 0.68, h * 0.56, 40, w * 0.68, h * 0.56, 720);
    cairo_pattern_add_color_stop_rgba(glow, 0.0, 0.30, 0.55, 0.85, 0.30);
    cairo_pattern_add_color_stop_rgba(glow, 0.5, 0.85, 0.42, 0.25, 0.14);
    cairo_pattern_add_color_stop_rgba(glow, 1.0, 0.00, 0.00, 0.00, 0.00);
    cairo_set_source(cr, glow);
    cairo_paint(cr);
    cairo_pattern_destroy(glow);

    cairo_move_to(cr, 0, h * 0.72);
    cairo_line_to(cr, w * 0.24, h * 0.68);
    cairo_line_to(cr, w * 0.38, h * 0.49);
    cairo_line_to(cr, w * 0.42, h * 0.49);
    cairo_line_to(cr, w * 0.56, h * 0.68);
    cairo_line_to(cr, w, h * 0.71);
    cairo_line_to(cr, w, h);
    cairo_line_to(cr, 0, h);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, 0.05, 0.08, 0.14, 0.92);
    cairo_fill(cr);

    static const int BLDGS[][3] = {
        {  40, 110, 340 }, { 165,  88, 420 }, { 270, 130, 380 }, { 420,  95, 480 },
        { 540, 120, 360 }, { 690,  82, 510 }, { 790, 140, 440 }, { 960, 100, 390 },
        {1090, 135, 540 }, {1245,  90, 460 }, {1360, 145, 580 }, {1530, 110, 430 },
        {1665, 130, 490 }, {1815,  95, 370 },
    };
    size_t nb = sizeof(BLDGS) / sizeof(BLDGS[0]);
    for (size_t i = 0; i < nb; i++) {
        int bx = BLDGS[i][0], bw = BLDGS[i][1], bh = BLDGS[i][2];
        int by = h - bh;
        cairo_set_source_rgba(cr, 0.04, 0.06, 0.11, 0.95);
        cairo_rectangle(cr, bx, by, bw, bh);
        cairo_fill(cr);

        for (int wy = by + 18; wy < h - 40; wy += 24) {
            for (int wx = bx + 12; wx < bx + bw - 16; wx += 18) {
                unsigned hash = (unsigned)(wx * 73 + wy * 131 + (int)i * 17);
                if ((hash % 5) == 0) continue;
                if ((hash % 3) == 0) {
                    cairo_set_source_rgba(cr, 0.96, 0.74, 0.34, 0.55);
                } else {
                    cairo_set_source_rgba(cr, 0.35, 0.78, 0.96, 0.40);
                }
                cairo_rectangle(cr, wx, wy, 10, 8);
                cairo_fill(cr);
            }
        }
    }

    cairo_pattern_t *water = cairo_pattern_create_linear(0, h * 0.78, 0, h);
    cairo_pattern_add_color_stop_rgba(water, 0.0, 0.03, 0.08, 0.16, 0.65);
    cairo_pattern_add_color_stop_rgba(water, 1.0, 0.02, 0.04, 0.09, 0.92);
    cairo_set_source(cr, water);
    cairo_rectangle(cr, 0, h * 0.78, w, h * 0.22);
    cairo_fill(cr);
    cairo_pattern_destroy(water);
    cairo_restore(cr);
}

static bool render_one(AugmaTheme *theme, const AugmaView *v, const char *out_dir,
                       const char *filename, bool make_composite, bool night_backdrop,
                       bool check_idle_transparent, struct json_object *manifest) {
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);

    double t_start = now_mono_ms_hi();
    augma_presenter_paint_view(theme, v, surf, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
    double paint_ms = now_mono_ms_hi() - t_start;

    if (check_idle_transparent && !is_surface_fully_transparent(surf)) {
        AUGMA_ERR("preview", "%s is NOT fully transparent!", filename);
        cairo_surface_destroy(surf);
        return false;
    }

    char path[512];
    snprintf(path, sizeof(path), "%s/%s", out_dir, filename);
    cairo_status_t st = cairo_surface_write_to_png(surf, path);
    if (st != CAIRO_STATUS_SUCCESS) {
        AUGMA_ERR("preview", "failed writing %s: %s", path, cairo_status_to_string(st));
        cairo_surface_destroy(surf);
        return false;
    }

    if (make_composite) {
        cairo_surface_t *comp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_t *ccr = cairo_create(comp);
        if (night_backdrop) paint_night_tokyo_backdrop(ccr, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        else                paint_daytime_tokyo_backdrop(ccr, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
        cairo_set_operator(ccr, CAIRO_OPERATOR_OVER);
        cairo_set_source_surface(ccr, surf, 0, 0);
        cairo_paint(ccr);
        cairo_destroy(ccr);

        char cpath[512];
        snprintf(cpath, sizeof(cpath), "%s/preview_composite_%s", out_dir, filename);
        cairo_surface_write_to_png(comp, cpath);
        cairo_surface_destroy(comp);
    }

    /* Record bounds & render timing in manifest.json */
    AugmaRect bounds[8];
    size_t nb = theme->ops->bounds(theme, v, bounds, 8);
    struct json_object *entry = json_object_new_object();
    json_object_object_add(entry, "screen", json_object_new_string(screen_name(v->screen)));
    json_object_object_add(entry, "scheme",
                           json_object_new_string(v->color_scheme == AUGMA_SCHEME_DARK ? "dark" : "light"));
    json_object_object_add(entry, "paint_ms", json_object_new_double(paint_ms));
    struct json_object *barr = json_object_new_array();
    for (size_t i = 0; i < nb; i++) {
        struct json_object *ro = json_object_new_object();
        json_object_object_add(ro, "x", json_object_new_int(bounds[i].x));
        json_object_object_add(ro, "y", json_object_new_int(bounds[i].y));
        json_object_object_add(ro, "w", json_object_new_int(bounds[i].w));
        json_object_object_add(ro, "h", json_object_new_int(bounds[i].h));
        json_object_array_add(barr, ro);
    }
    json_object_object_add(entry, "bounds", barr);
    json_object_object_add(manifest, filename, entry);

    cairo_surface_destroy(surf);
    AUGMA_INFO("preview", "rendered %-34s (%-14s %-5s, %zu bounds, %.2f ms)",
               filename, screen_name(v->screen),
               v->color_scheme == AUGMA_SCHEME_DARK ? "dark" : "light", nb, paint_ms);
    return true;
}

static struct {
    AugmaSettingDesc descs[4];
    AugmaSettingsProvider provider;
    bool adb_on;
} g_prev_dev;

static size_t prev_dev_count(void *self) { (void)self; return 4; }
static const AugmaSettingDesc *prev_dev_describe(void *self, size_t i) {
    (void)self;
    return i < 4 ? &g_prev_dev.descs[i] : NULL;
}
static bool prev_dev_get(void *self, const char *id, AugmaSettingValue *out) {
    (void)self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "ota.current") == 0) {
        augma_strlcpy(out->text, "Slot A • 0.1.0 インターナル・ビーター", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.adb") == 0) {
        out->i = g_prev_dev.adb_on ? 1 : 0;
        return true;
    }
    if (strcmp(id, "procinfo.tty") == 0) {
        augma_strlcpy(out->text, "切り替え / TTY", sizeof(out->text));
        return true;
    }
    return false;
}
static void prev_dev_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    (void)self; (void)cb; (void)ud;
    if (strcmp(id, "procinfo.debug_unlock") == 0) {
        g_prev_dev.descs[1].flags &= ~AUGMA_SETTING_F_HIDDEN;
        g_prev_dev.descs[2].flags &= ~AUGMA_SETTING_F_HIDDEN;
    }
}

static void ensure_preview_dev_settings(AugmaModel *m) {
    if (!m || !m->settings || augma_settings_find(m->settings, "ota.current")) return;
    g_prev_dev.descs[0] = (AugmaSettingDesc){
        .id = "ota.current", .label = "ファームウェア情報",
        .hint = "現在の起動スロットとバージョン",
        .category = AUGMA_CAT_ABOUT, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE, .order = 20,
    };
    g_prev_dev.descs[1] = (AugmaSettingDesc){
        .id = "procinfo.adb", .label = "ADB デバッグ",
        .hint = "ネットワーク経由の ADB 接続（TCP 5555・再起動で無効）",
        .category = AUGMA_CAT_ABOUT, .type = AUGMA_SET_TOGGLE,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_HIDDEN,
        .order = 30,
    };
    g_prev_dev.descs[2] = (AugmaSettingDesc){
        .id = "procinfo.tty", .label = "HDMI TTY モード",
        .hint = "HDMI にコンソールを表示（USB キーボード必要）",
        .category = AUGMA_CAT_ABOUT, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_HIDDEN,
        .order = 35,
    };
    g_prev_dev.descs[3] = (AugmaSettingDesc){
        .id = "procinfo.debug_unlock", .label = "Debug Unlock",
        .category = AUGMA_CAT_ABOUT, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 36,
    };
    g_prev_dev.provider = (AugmaSettingsProvider){
        .name = "preview_dev", .self = &g_prev_dev,
        .count = prev_dev_count, .describe = prev_dev_describe,
        .get = prev_dev_get, .invoke = prev_dev_invoke,
    };
    augma_settings_registry_add(m->settings, &g_prev_dev.provider);
    augma_settings_registry_rebuild(m->settings);
}

static void preview_setting_invoke(void *ud, const char *id) {
    AugmaModel *m = ud;
    if (!m || !m->settings || !id) return;
    const AugmaSettingEntry *e = augma_settings_find(m->settings, id);
    if (e && e->provider && e->provider->invoke) {
        e->provider->invoke(e->provider->self, id, NULL, NULL);
    }
    if (strcmp(id, "procinfo.debug_unlock") == 0) {
        augma_settings_registry_rebuild(m->settings);
    }
}

static AugmaUi *make_fresh_ui_with_model(const AugmaConfig *cfg, AugmaModel *m) {
    AugmaUiConfig uic = {
        .splash_timeout_ms = cfg->splash_timeout_ms,
        .banner_timeout_ms = cfg->banner_timeout_ms,
        .zap_timeout_ms = cfg->zap_timeout_ms,
        .direct_timeout_ms = cfg->direct_timeout_ms,
        .alert_timeout_ms = cfg->alert_timeout_ms,
        .repeat_hz = cfg->repeat_hz,
        .power_action = cfg->power_action,
        .zap_mode = cfg->zap_mode,
        .color_bands = { cfg->color_bands[0], cfg->color_bands[1],
                         cfg->color_bands[2], cfg->color_bands[3] },
    };
    AugmaUiIntents in = { .setting_invoke = m ? preview_setting_invoke : NULL };
    return augma_ui_new(&uic, &in, m);
}

static AugmaUi *make_fresh_ui(const AugmaConfig *cfg) {
    return make_fresh_ui_with_model(cfg, NULL);
}

static void navigate_to_setting(AugmaUi *ui, const AugmaModel *m,
                                AugmaSettingCategory cat, const char *id,
                                int64_t t0, bool enter_sub) {
    augma_ui_action(ui, m, ACT_MENU, false, t0);
    size_t nc = augma_settings_category_count(m->settings);
    size_t cat_idx = 0;
    for (size_t c = 0; c < nc; c++) {
        if (augma_settings_category_at(m->settings, c) == cat) {
            cat_idx = c;
            break;
        }
    }
    for (size_t k = 0; k < cat_idx; k++) {
        augma_ui_action(ui, m, ACT_DOWN, false, t0 + 20 + (int64_t)k * 10);
    }
    if (!enter_sub) return;
    augma_ui_action(ui, m, ACT_OK, false, t0 + 150);
    if (!id) return;
    size_t ni = augma_settings_item_count(m->settings, cat);
    size_t target = 0;
    for (size_t i = 0; i < ni; i++) {
        const AugmaSettingEntry *e = augma_settings_item_at(m->settings, cat, i);
        if (e && e->desc && strstr(e->desc->id, id) != NULL) {
            target = i;
            break;
        }
    }
    if (target == 0 && strcmp(id, "__LAST__") == 0 && ni > 0) target = ni - 1;
    for (size_t k = 0; k < target; k++) {
        augma_ui_action(ui, m, ACT_DOWN, false, t0 + 200 + (int64_t)k * 10);
    }
}

static cairo_surface_t *make_demo_station_logo(void) {
    /* Synthetic 144x72 (2:1 ARIB rectangular blue station logo) for offline preview QA */
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 144, 72);
    cairo_t *cr = cairo_create(s);
    cairo_set_source_rgb(cr, 0.02, 0.34, 0.90);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 18.0);
    cairo_move_to(cr, 50.0, 24.0);
    cairo_show_text(cr, "PUB");
    cairo_set_font_size(cr, 34.0);
    cairo_move_to(cr, 30.0, 60.0);
    cairo_show_text(cr, "BS4K");
    cairo_destroy(cr);
    return s;
}

static bool render_scheme_suite(const AugmaConfig *cfg, AugmaTheme *theme,
                                AugmaModel *model, AugmaTvBackend *tv,
                                int64_t wall_ms, const char *out_dir,
                                AugmaColorScheme scheme, bool is_live_mirakurun,
                                struct json_object *manifest) {
    bool ok = true;
    bool dark = (scheme == AUGMA_SCHEME_DARK);
    const char *f_banner  = dark ? "07_dark_info_banner.png"         : "02_info_banner.png";
    const char *f_drawer  = dark ? "08_dark_channel_drawer.png"      : "03_channel_drawer.png";
    const char *f_menu    = dark ? "09_dark_settings_menu.png"       : "04_settings_menu.png";
    const char *f_zap     = dark ? "10_dark_numeric_and_error.png"   : "05_numeric_and_error.png";
    const char *f_scan    = dark ? "11_dark_settings_tuner_scan.png" : "06_settings_tuner_scan.png";
    int64_t t0 = 10000;

    model->color_scheme = scheme;
    model->inline_status.visible = false;

    /* Info Banner (attach synthetic rectangular logo when offline to verify zero white border) */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_INFO, false, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        cairo_surface_t *demo_logo = (!is_live_mirakurun && !v.current.logo) ? make_demo_station_logo() : NULL;
        if (demo_logo) v.current.logo = demo_logo;
        ok &= render_one(theme, &v, out_dir, f_banner, true, dark, false, manifest);
        if (demo_logo) cairo_surface_destroy(demo_logo);
        augma_ui_free(ui);
    }

    /* Channel Drawer */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_EPG, false, t0);
        augma_ui_action(ui, model, ACT_DOWN, false, t0 + 100);
        augma_ui_action(ui, model, ACT_DOWN, false, t0 + 200);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, f_drawer, true, dark, false, manifest);
        augma_ui_free(ui);
    }

    /* Settings Menu */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_MENU, false, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, f_menu, true, dark, false, manifest);
        augma_ui_free(ui);
    }

    /* Numeric Zap + Alert */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_TUNER_UNREACHABLE, "127.0.0.1:40772");
        augma_ui_show_alert(ui, &err, true, t0);
        augma_ui_action(ui, model, ACT_DIRECT_INPUT, false, t0);
        augma_ui_action(ui, model, ACT_DIGIT_1, false, t0 + 100);
        augma_ui_action(ui, model, ACT_DIGIT_0, false, t0 + 200);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, f_zap, true, dark, false, manifest);
        augma_ui_free(ui);
    }

    /* Settings -> Tuner Scan (64% live scan strip — strictly read-only on live Mirakurun!) */
    {
        if (!is_live_mirakurun) {
#ifdef AUGMA_HAVE_MOCK
            augma_tv_mock_freeze_scan(tv, "BS4K", "BS15_0", 64, 3);
#endif
        } else {
            model->inline_status_cat = AUGMA_CAT_TUNER;
            model->inline_status.visible = true;
            model->inline_status.progress_pct = 64;
            model->inline_status.style = AUGMA_BADGE_ACCENT;
            model->inline_status.code[0] = '\0';
            augma_strlcpy(model->inline_status.text,
                          "◈ SCANNING [BS4K]: BS15_0  (64% • +3 局検出)",
                          sizeof(model->inline_status.text));
        }

        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_MENU, false, t0);

        size_t tuner_cat_idx = 0;
        size_t nc = augma_settings_category_count(model->settings);
        for (size_t c = 0; c < nc; c++) {
            if (augma_settings_category_at(model->settings, c) == AUGMA_CAT_TUNER) {
                tuner_cat_idx = c;
                break;
            }
        }
        for (size_t k = 0; k < tuner_cat_idx; k++) {
            augma_ui_action(ui, model, ACT_DOWN, false, t0 + 50 + (int64_t)k * 20);
        }
        augma_ui_action(ui, model, ACT_OK, false, t0 + 200);

        size_t scan_row = 0;
        size_t ni = augma_settings_item_count(model->settings, AUGMA_CAT_TUNER);
        for (size_t i = 0; i < ni; i++) {
            const AugmaSettingEntry *e = augma_settings_item_at(model->settings, AUGMA_CAT_TUNER, i);
            if (e && e->desc && strcmp(e->desc->id, "tv.scan.run") == 0) {
                scan_row = i;
                break;
            }
        }
        for (size_t k = 0; k < scan_row; k++) {
            augma_ui_action(ui, model, ACT_DOWN, false, t0 + 300 + (int64_t)k * 20);
        }

        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, f_scan, true, dark, false, manifest);
        augma_ui_free(ui);
        model->inline_status.visible = false;
    }

    return ok;
}

int augma_render_preview(const AugmaConfig *cfg, const char *out_dir,
                         const char *iso_time, const char *mirakurun_url) {
    if (!out_dir || !out_dir[0]) out_dir = "out/preview";
    mkdir_p(out_dir);

    bool is_live = (mirakurun_url && mirakurun_url[0]);
    int64_t wall_ms;
    if (iso_time && iso_time[0]) {
        wall_ms = parse_iso8601_jst(iso_time);
        augma_wall_set_fixed(wall_ms);
    } else {
        setenv("TZ", "Asia/Tokyo", 1);
        tzset();
        wall_ms = (int64_t)time(NULL) * 1000LL;
        augma_wall_set_fixed(wall_ms);
    }

    AugmaConfig pcfg = *cfg;
    if (cfg->tv_json) pcfg.tv_json = json_object_get(cfg->tv_json);
    if (cfg->players_json) pcfg.players_json = json_object_get(cfg->players_json);
    if (cfg->databroadcast_json) pcfg.databroadcast_json = json_object_get(cfg->databroadcast_json);
    if (cfg->device_modules_json) pcfg.device_modules_json = json_object_get(cfg->device_modules_json);
    snprintf(pcfg.state_dir, sizeof(pcfg.state_dir), "%s/.preview_state", out_dir);
    mkdir_p(pcfg.state_dir);

    if (is_live) {
        augma_strlcpy(pcfg.tv_adapter, "mirakurun", sizeof(pcfg.tv_adapter));
        pcfg.n_endpoints = 1;
        augma_strlcpy(pcfg.endpoints[0].name, "live", sizeof(pcfg.endpoints[0].name));
        augma_strlcpy(pcfg.endpoints[0].url, mirakurun_url, sizeof(pcfg.endpoints[0].url));
        augma_strlcpy(pcfg.tv_endpoint, "live", sizeof(pcfg.tv_endpoint));
        AUGMA_INFO("preview", "read-only live Mirakurun preview from %s", mirakurun_url);
    }

    AugmaApp *app = augma_app_new(&pcfg, true);
    if (pcfg.tv_json) json_object_put(pcfg.tv_json);
    if (pcfg.players_json) json_object_put(pcfg.players_json);
    if (pcfg.databroadcast_json) json_object_put(pcfg.databroadcast_json);
    if (pcfg.device_modules_json) json_object_put(pcfg.device_modules_json);
    if (!app) {
        AUGMA_ERR("preview", "failed to initialize app");
        augma_wall_set_fixed(-1);
        return 1;
    }
    augma_app_start(app);
    augma_app_set_renderer_info(app, "Wayland SHM ARGB8888 • 1920x1080");

    AugmaTheme *theme = augma_app_theme(app);
    AugmaModel *model = augma_app_model(app);
    AugmaTvBackend *tv = augma_app_tv(app);
    AugmaLogoCache *logos = augma_app_logos(app);

    /* Pick a rich BS4K active service (prefer BS4K 101 or 211 with logo, else first BS4K, else first) */
    uint64_t active_id = 0;
    size_t ns = augma_model_service_count(model);
    for (size_t i = 0; i < ns; i++) {
        const AugmaService *s = augma_model_service_at(model, i);
        if (s && strcmp(s->type, "BS4K") == 0 && (s->number == 101 || s->number == 211) && s->has_logo) {
            active_id = s->id;
            break;
        }
    }
    if (!active_id) {
        for (size_t i = 0; i < ns; i++) {
            const AugmaService *s = augma_model_service_at(model, i);
            if (s && strcmp(s->type, "BS4K") == 0) { active_id = s->id; break; }
        }
    }
    if (!active_id && ns > 0) active_id = augma_model_service_at(model, 0)->id;
    model->current_service = active_id;
    model->live_state = LIVE_PLAYING;

    /* For read-only live Mirakurun preview, prefetch real EPG & station logos for visible services */
    if (is_live && tv && ns > 0) {
        size_t logos_loaded = 0;
        const AugmaService *cur_s = augma_model_find_service(model, active_id);
        if (cur_s) {
            if (tv->ops->fetch_programs) tv->ops->fetch_programs(tv, cur_s->id, NULL, NULL);
            if (logos && cur_s->has_logo && augma_logo_cache_fetch_sync(logos, tv, cur_s)) {
                logos_loaded++;
            }
        }
        /* Prefetch first 16 services around current + top of list (strictly read-only GETs) */
        size_t limit = ns < 20 ? ns : 20;
        for (size_t i = 0; i < limit; i++) {
            const AugmaService *s = augma_model_service_at(model, i);
            if (!s) continue;
            if (tv->ops->fetch_programs && i < 12) {
                tv->ops->fetch_programs(tv, s->id, NULL, NULL);
            }
            if (logos && s->has_logo && s->id != active_id) {
                if (augma_logo_cache_fetch_sync(logos, tv, s)) logos_loaded++;
            }
        }
        /* Also prefetch logos around active_id in list order so drawer rows around cursor have real logos */
        for (size_t i = 0; i < ns; i++) {
            const AugmaService *s = augma_model_service_at(model, i);
            if (s && s->id == active_id) {
                size_t start = (i > 4) ? (i - 4) : 0;
                size_t end = (i + 12 < ns) ? (i + 12) : ns;
                for (size_t k = start; k < end; k++) {
                    const AugmaService *ks = augma_model_service_at(model, k);
                    if (!ks) continue;
                    if (tv->ops->fetch_programs) tv->ops->fetch_programs(tv, ks->id, NULL, NULL);
                    if (logos && ks->has_logo) {
                        if (augma_logo_cache_fetch_sync(logos, tv, ks)) logos_loaded++;
                    }
                }
                break;
            }
        }
        AUGMA_INFO("preview", "loaded %zu services, %zu real ARIB station logos (read-only)", ns, logos_loaded);
    }

    struct json_object *manifest = json_object_new_object();
    bool ok = true;
    int64_t t0 = 10000;

    /* 00_splash.png — Canonical Image-1 Boot/Wake Visor Splash */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_show_splash(ui, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "00_splash.png", true, false, false, manifest);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_TUNER_UNREACHABLE, "%s", "127.0.0.1:40772");
        augma_ui_show_alert(ui, &err, true, t0);
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "00_splash_error.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 01_idle.png — Strictly 100% transparent 0x00000000 */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "01_idle.png", false, false, true, manifest);
        augma_ui_free(ui);
    }

    /* 02..06 Light Mode (Augma Canonical Default, over daytime Tokyo backdrop) */
    ok &= render_scheme_suite(cfg, theme, model, tv, wall_ms, out_dir,
                              AUGMA_SCHEME_LIGHT, is_live, manifest);

    /* 07..11 Dark Mode (Cinema Night, over night Tokyo skyline backdrop) */
    ok &= render_scheme_suite(cfg, theme, model, tv, wall_ms, out_dir,
                              AUGMA_SCHEME_DARK, is_live, manifest);

    /* 12_about_augma.png — About Augma card inside Settings (keeping sidebar) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_ABOUT, "core.about", t0, true);
        augma_ui_action(ui, model, ACT_OK, false, t0 + 400);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "12_about_augma.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 13_tuner_conflict.png — SCREEN_TUNER_CONFLICT (BLUEPRINT §6.4b + #102) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaTunePreflight pf;
        memset(&pf, 0, sizeof(pf));
        pf.conflict = true;
        pf.n_holders = 1;
        const AugmaService *holder = NULL;
        const AugmaService *target = NULL;
        for (size_t i = 0; i < ns; i++) {
            const AugmaService *s = augma_model_service_at(model, i);
            if (!s) continue;
            if (!holder && strcmp(s->type, "BS4K") == 0 && s->number == 101) holder = s;
            if (!target && strcmp(s->type, "BS4K") == 0 && s->number == 211) target = s;
        }
        if (!holder && ns > 0) holder = augma_model_service_at(model, 0);
        if (!target && ns > 1) target = augma_model_service_at(model, 1);
        if (!target) target = holder;

        augma_strlcpy(pf.holders[0].tuner_name, "XCode6-ISDB-S3-0", sizeof(pf.holders[0].tuner_name));
        if (holder) {
            augma_strlcpy(pf.holders[0].channel_type, holder->type, sizeof(pf.holders[0].channel_type));
            augma_strlcpy(pf.holders[0].channel, holder->channel, sizeof(pf.holders[0].channel));
            pf.holders[0].service = holder->id;
            snprintf(pf.holders[0].service_text, sizeof(pf.holders[0].service_text),
                     "%.7s %03u %.44s", holder->type, (unsigned)holder->number, holder->name);
        }
        augma_strlcpy(pf.holders[0].agents, "KonomiTV/0.15.0-dev (192.0.2.20)",
                      sizeof(pf.holders[0].agents));
        pf.holders[0].max_priority = 0;
        pf.force_priority = 1;
        pf.force_allowed = true;

        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_show_conflict(ui, target ? target->id : 0, &pf, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "13_tuner_conflict.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 32_scan_wizard.png — SCREEN_SCAN_WIZARD Step 2: Scan active progress */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_show_scan_wizard(ui, "XCode6-SAT-0 [BS/CS/BS4K]  •  mb86H_usb-adapter1 [GR]", "GR", t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_OK, false, t0); /* Step 1 -> Step 2 (Scan) */
        static const AugmaScanChannelEntry sample_chs[7] = {
            { "ch13", "473 MHz", "テストEテレ",   "26.8 dB", true },
            { "ch14", "479 MHz", "テスト放送1",   "26.4 dB", true },
            { "ch15", "485 MHz", "テレビテスト",  "25.4 dB", true },
            { "ch16", "491 MHz", "サンテスト1",   "25.3 dB", true },
            { "ch18", "503 MHz", "メトロTV1",     "23.2 dB", true },
            { "ch24", "539 MHz", "テスト総合1",   "26.9 dB", true },
            { "ch26", "551 MHz", "テスト教育",    "17.1 dB", true },
        };
        augma_ui_update_scan_wizard(ui, true, false, 45, 32, 7, 0,
                                    "ch27 (557 MHz)", sample_chs, 7);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "32_scan_wizard.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 33_tuner_manager.png — SCREEN_SCAN_WIZARD Step 1: Tuner Manager & Pin */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        static const AugmaTunerEntry sample_tuners[3] = {
            { "XCode6-SAT-0", "SC1501A ISDB-S/S3 Tuner", "/dev/dvb/adapter0", "BS, CS, BS4K", 0, true, true, true },
            { "mb86H_usb-adapter1", "Sony torne CECH-ZD1 J ISDB-T Tuner", "/dev/dvb/adapter1", "GR", 1, true, true, true },
            { "mb86H_usb-adapter2", "I-O DATA GV-MVP/XZ Tuner", "/dev/dvb/adapter2", "GR, BS, CS", 2, false, true, true },
        };
        augma_ui_set_scan_wizard_tuners(ui, sample_tuners, 3);
        augma_ui_show_scan_wizard(ui, "XCode6-SAT-0 [BS/CS/BS4K]  •  mb86H_usb-adapter1 [GR]  •  mb86H_usb-adapter2 [GR, BS, CS]", "GR", t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "33_tuner_manager.png", true, false, false, manifest);

        /* 34_wizard_hdmi.png — Step 3: HDMI Settings */
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_OK, false, t0); /* -> Step 2 (Scan) */
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_OK, false, t0); /* -> Step 3 (HDMI) */
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "34_wizard_hdmi.png", true, false, false, manifest);

        /* 35_wizard_welcome.png — Step 4: Welcome */
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0);
        augma_ui_action(ui, model, ACT_OK, false, t0); /* -> Step 4 (Welcome) */
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "35_wizard_welcome.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 14_volume_osd.png — Light Mode Volume OSD (65%) over IDLE TV */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        model->audio_volume = 65;
        model->audio_muted = false;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_show_volume(ui, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "14_volume_osd.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 15_volume_muted_dark.png — Dark Mode Muted Volume OSD + Banner MUTE badge */
    {
        model->color_scheme = AUGMA_SCHEME_DARK;
        model->audio_volume = 65;
        model->audio_muted = true;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_show_banner(ui, t0);
        augma_ui_show_volume(ui, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "15_volume_muted_dark.png", true, true, false, manifest);
        augma_ui_free(ui);
    }

    /* 16_mini_toast_light.png — Light Mode Compact Mini Micro-Toast (Subtitle ON) over IDLE TV */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError info;
        augma_error_info(&info, "CAPTION", "字幕", "オン", "");
        augma_ui_show_alert(ui, &info, false, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "16_mini_toast_light.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 17_mini_toast_dark.png — Dark Mode Compact Mini Micro-Toast (Audio Track) over IDLE TV */
    {
        model->color_scheme = AUGMA_SCHEME_DARK;
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError info;
        augma_error_info(&info, "AUDIO_MONO", "音声切換", "主音声", "");
        augma_ui_show_alert(ui, &info, false, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "17_mini_toast_dark.png", true, true, false, manifest);
        augma_ui_free(ui);
    }

    /* 18_no_signal_light.png — Persistent Rain-Fade / No-Signal Alert Card over IDLE */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_NO_SIGNAL, "no stream data");
        augma_ui_show_alert(ui, &err, true, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "18_no_signal_light.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 19_tuner_preempted_light.png — Persistent Tuner Preemption Alert Card over IDLE */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_TUNER_PREEMPTED,
                        "KonomiTV/0.15 (192.0.2.50)（優先度 2・BS4K 101 公共放送 4K）");
        augma_ui_show_alert(ui, &err, true, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "19_tuner_preempted_light.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 20_scrambled_light.png — Persistent Cannot-Decrypt / Scrambled Alert Card over IDLE */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_SCRAMBLED, "scrambled A/V");
        augma_ui_show_alert(ui, &err, true, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "20_scrambled_light.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 21_settings_edit_lr.png — Settings ENUM Left/Right Value Editing (◀ Option ▶) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_MENU, false, t0);
        augma_ui_action(ui, model, ACT_DOWN, false, t0 + 50);   /* TUNER BACKEND */
        augma_ui_action(ui, model, ACT_RIGHT, false, t0 + 100); /* enter sub-panel via RIGHT */
        augma_ui_action(ui, model, ACT_DOWN, false, t0 + 150);  /* focus チューナー優先度 */
        augma_ui_action(ui, model, ACT_OK, false, t0 + 200);    /* open inline ◀ ▶ editor */
        augma_ui_action(ui, model, ACT_RIGHT, false, t0 + 250); /* step to リモート優先 via RIGHT */
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "21_settings_edit_lr.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 22_settings_scrolled.png — Scrollable Settings List (THEME & GENERAL scrolled to bottom) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_SYSTEM, "__LAST__", t0, true);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "22_settings_scrolled.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 23_settings_system_about.png — SYSTEM & ABOUT default list (before 5x right-tap unlock) */
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_TUNER, "core.tv.sources", t0, true);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "37_sources_entry.png", true, false, false, manifest);
        augma_ui_action(ui, model, ACT_OK, false, t0 + 1000);
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= v.settings.sources_open && v.settings.total > 0;
        ok &= render_one(theme, &v, out_dir, "38_sources_menu.png", true, false, false, manifest);
        augma_ui_action(ui, model, ACT_BACK, false, t0 + 1100);
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= !v.settings.sources_open && !v.settings.rail_focused &&
              strcmp(v.settings.rows[v.settings.focus_row].label, "Mirakurun / mirakc") == 0;
        augma_ui_free(ui);
    }
    {
        AugmaUi *ui = make_fresh_ui(cfg);
        model->audio_switch_supported = true;
        augma_ui_action(ui, model, ACT_TOOLS, false, t0);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, t0 + 200, &v);
        ok &= render_one(theme, &v, out_dir, "36_quick_tools.png", true, false, false, manifest);
        model->audio_switch_supported = false;
        augma_ui_free(ui);
    }
    ensure_preview_dev_settings(model);
    {
        AugmaConfig demo_cfg = *cfg;
        demo_cfg.n_endpoints = 2;
        augma_strlcpy(demo_cfg.endpoints[0].name, "local", sizeof(demo_cfg.endpoints[0].name));
        augma_strlcpy(demo_cfg.endpoints[0].url, "unix:///var/run/mirakurun.sock", sizeof(demo_cfg.endpoints[0].url));
        augma_strlcpy(demo_cfg.endpoints[1].name, "remote", sizeof(demo_cfg.endpoints[1].name));
        augma_strlcpy(demo_cfg.endpoints[1].url, "http://192.0.2.1:40772", sizeof(demo_cfg.endpoints[1].url));
        augma_strlcpy(demo_cfg.tv_endpoint, "local", sizeof(demo_cfg.tv_endpoint));
        AugmaCoreSettingsCallbacks cbs = {0};
        AugmaCoreSettings *settings = augma_core_settings_new(&demo_cfg, &cbs);
        const AugmaSettingsProvider *provider = augma_core_settings_provider(settings);
        AugmaSettingsRegistry *registry = augma_settings_registry_new();
        augma_settings_registry_add(registry, provider);
        augma_settings_registry_rebuild(registry);
        AugmaModel preview_model = *model;
        preview_model.settings = registry;
        for (int remote = 0; remote < 2; remote++) {
            AugmaSettingValue selected = { .i = remote };
            provider->set(provider->self, "core.tv.endpoint", &selected, NULL, NULL);
            AugmaUi *ui = make_fresh_ui(cfg);
            navigate_to_setting(ui, &preview_model, AUGMA_CAT_TUNER, "core.tv.sources", t0, true);
            augma_ui_action(ui, &preview_model, ACT_OK, false, t0 + 1000);
            size_t n = augma_settings_item_count(registry, AUGMA_CAT_SOURCES);
            for (size_t i = 0; i < n; i++) {
                const AugmaSettingEntry *entry = augma_settings_item_at(registry, AUGMA_CAT_SOURCES, i);
                if (!strcmp(entry->desc->id, "core.tv.delete")) break;
                augma_ui_action(ui, &preview_model, ACT_DOWN, false, t0 + 1100 + (int64_t)i * 10);
            }
            AugmaView v;
            augma_ui_build_view(ui, &preview_model, wall_ms, -1, &v);
            ok &= render_one(theme, &v, out_dir, remote ? "42_delete_remote.png" : "41_delete_local.png", true, false, false, manifest);
            augma_ui_free(ui);
        }
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, &preview_model, AUGMA_CAT_TUNER, "core.local.channel.open", t0, true);
        augma_ui_action(ui, &preview_model, ACT_OK, false, t0 + 1000);
        AugmaView v;
        augma_ui_build_view(ui, &preview_model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "43_channel_edit.png", true, false, false, manifest);
        augma_ui_free(ui);
        augma_settings_registry_free(registry);
        augma_core_settings_free(settings);
    }
    for (int overlay = 0; overlay < 2; overlay++) {
        AugmaCoreSettingsCallbacks cbs = { .factory_reset_available = overlay != 0 };
        AugmaCoreSettings *settings = augma_core_settings_new(cfg, &cbs);
        AugmaSettingsRegistry *registry = augma_settings_registry_new();
        augma_settings_registry_add(registry, augma_core_settings_provider(settings));
        augma_settings_registry_rebuild(registry);
        AugmaModel preview_model = *model;
        preview_model.settings = registry;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, &preview_model, AUGMA_CAT_ABOUT, "core.factory_reset", t0, true);
        AugmaView v;
        augma_ui_build_view(ui, &preview_model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir,
                         overlay ? "40_reset_overlay.png" : "39_reset_normal.png",
                         true, false, false, manifest);
        augma_ui_free(ui);
        augma_settings_registry_free(registry);
        augma_core_settings_free(settings);
    }
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_ABOUT, "core.about", t0, true);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "23_settings_system_about.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 24_settings_dev_countdown.png — 3x right-tap countdown on ota.current */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui_with_model(cfg, model);
        navigate_to_setting(ui, model, AUGMA_CAT_ABOUT, "ota.current", t0, true);
        for (int k = 0; k < 3; k++) {
            augma_ui_action(ui, model, ACT_RIGHT, false, t0 + 400 + k * 20);
        }
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, t0 + 500, &v);
        ok &= render_one(theme, &v, out_dir, "24_settings_dev_countdown.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 25..27 — Developer Options unlocked (ADB + HDMI TTY), plus ADB_CONFIRM & TTY_CONFIRM modals */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui_with_model(cfg, model);
        navigate_to_setting(ui, model, AUGMA_CAT_ABOUT, "ota.current", t0, true);
        for (int k = 0; k < 5; k++) {
            augma_ui_action(ui, model, ACT_RIGHT, false, t0 + 400 + k * 20);
        }
        /* Scroll down to procinfo.adb (now visible) */
        size_t ni = augma_settings_item_count(model->settings, AUGMA_CAT_ABOUT);
        for (size_t i = 0; i < ni; i++) {
            const AugmaSettingEntry *e = augma_settings_item_at(model->settings, AUGMA_CAT_ABOUT, i);
            if (e && e->desc && strcmp(e->desc->id, "procinfo.adb") == 0) {
                /* Already on ota.current (index 1); press DOWN (i - 1) times to focus procinfo.adb */
                for (size_t k = 1; k < i; k++) {
                    augma_ui_action(ui, model, ACT_DOWN, false, t0 + 600 + (int64_t)k * 20);
                }
                break;
            }
        }
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "25_settings_dev_unlocked.png", true, false, false, manifest);

        /* 26_settings_adb_confirm.png */
        augma_ui_action(ui, model, ACT_OK, false, t0 + 900);
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "26_settings_adb_confirm.png", true, false, false, manifest);
        augma_ui_action(ui, model, ACT_BACK, false, t0 + 950);

        /* 27_settings_tty_confirm.png */
        augma_ui_action(ui, model, ACT_DOWN, false, t0 + 1000);
        augma_ui_action(ui, model, ACT_OK, false, t0 + 1050);
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "27_settings_tty_confirm.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 28_settings_osk.png — On-Screen Keyboard (NETWORK -> IP Address) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_NETWORK, "net.address", t0, true);
        augma_ui_action(ui, model, ACT_OK, false, t0 + 400);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "28_settings_osk.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 29_settings_qr.png — QR Code Modal (SYSTEM & ABOUT -> Project URL) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        navigate_to_setting(ui, model, AUGMA_CAT_ABOUT, "core.project_url", t0, true);
        augma_ui_action(ui, model, ACT_OK, false, t0 + 400);
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "29_settings_qr.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 30_channel_drawer_scrolled.png — Scrolled Channel Drawer (with scrollbar) */
    {
        model->color_scheme = AUGMA_SCHEME_LIGHT;
        AugmaUi *ui = make_fresh_ui(cfg);
        augma_ui_action(ui, model, ACT_OK, false, t0);
        augma_ui_action(ui, model, ACT_RIGHT, false, t0 + 20); /* switch band to ALL (23 services) */
        for (int k = 0; k < 12; k++) {
            augma_ui_action(ui, model, ACT_DOWN, false, t0 + 50 + k * 20);
        }
        AugmaView v;
        augma_ui_build_view(ui, model, wall_ms, -1, &v);
        ok &= render_one(theme, &v, out_dir, "30_channel_drawer_scrolled.png", true, false, false, manifest);
        augma_ui_free(ui);
    }

    /* 44..49 — OTA Update Screen (Done / Pending / Failed in Light & Dark) */
    {
        static const struct {
            const char *fname;
            AugmaColorScheme scheme;
            AugmaActionState state;
            const char *msg;
        } ota_cases[] = {
            { "44_ota_done_light.png",    AUGMA_SCHEME_LIGHT, AUGMA_ACTION_DONE,
              "すでに最新です (0.1.0-lan-20261210)" },
            { "45_ota_pending_light.png", AUGMA_SCHEME_LIGHT, AUGMA_ACTION_PENDING,
              "イメージをダウンロード中... 64% (0.1.1-lan-20261211)" },
            { "46_ota_failed_light.png",  AUGMA_SCHEME_LIGHT, AUGMA_ACTION_FAILED,
              "マニフェストを取得できませんでした (HTTP 503)" },
            { "47_ota_done_dark.png",     AUGMA_SCHEME_DARK,  AUGMA_ACTION_DONE,
              "すでに最新です (0.1.0-lan-20261210)" },
            { "48_ota_pending_dark.png",  AUGMA_SCHEME_DARK,  AUGMA_ACTION_PENDING,
              "イメージをダウンロード中... 64% (0.1.1-lan-20261211)" },
            { "49_ota_failed_dark.png",   AUGMA_SCHEME_DARK,  AUGMA_ACTION_FAILED,
              "マニフェストを取得できませんでした (HTTP 503)" },
        };
        for (size_t i = 0; i < sizeof(ota_cases) / sizeof(ota_cases[0]); i++) {
            model->color_scheme = ota_cases[i].scheme;
            AugmaUi *ui = make_fresh_ui(cfg);
            AugmaView v;
            augma_ui_build_view(ui, model, wall_ms, -1, &v);
            v.screen = SCREEN_OTA;
            v.transition_t = 1.0f;
            v.ota.state = ota_cases[i].state;
            augma_strlcpy(v.ota.message, ota_cases[i].msg, sizeof(v.ota.message));
            ok &= render_one(theme, &v, out_dir, ota_cases[i].fname,
                             ota_cases[i].scheme == AUGMA_SCHEME_LIGHT,
                             false, false, manifest);
            augma_ui_free(ui);
        }
    }

    char mpath[512];
    snprintf(mpath, sizeof(mpath), "%s/manifest.json", out_dir);
    FILE *mf = fopen(mpath, "wb");
    if (mf) {
        const char *mstr = json_object_to_json_string_ext(manifest, JSON_C_TO_STRING_PRETTY);
        fprintf(mf, "%s\n", mstr ? mstr : "{}");
        fclose(mf);
    } else {
        ok = false;
    }

    json_object_put(manifest);
    augma_app_free(app);
    augma_wall_set_fixed(-1);
    return ok ? 0 : 1;
}
