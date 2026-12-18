#include "core/i18n.h"
#include "themes/normal/normal_style.h"
#include <stdio.h>
#include <string.h>

void norm_paint_splash(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    cairo_save(cr);
    cairo_set_source_rgba(cr, 0.04, 0.06, 0.11, 0.96);
    cairo_rectangle(cr, 0, 0, AUGMA_LOGICAL_W, AUGMA_LOGICAL_H);
    cairo_fill(cr);
    cairo_restore(cr);

    augma_text_draw(&t->tc, cr, t->f_hero, pal->ink_primary,
                    (AugmaRect){ 0, 420, AUGMA_LOGICAL_W, 80 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, "Augma");
    const char *sub = (v->live == LIVE_FAILED) ? _("normal.startup_error") : _("normal.starting");
    augma_text_draw(&t->tc, cr, t->f_row,
                    (v->live == LIVE_FAILED) ? pal->status_err : pal->ink_muted,
                    (AugmaRect){ 0, 510, AUGMA_LOGICAL_W, 44 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, sub);
}

void norm_paint_volume(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_VOLUME_RECT;
    norm_draw_panel(cr, r, r.h * 0.5, pal, NULL);

    const char *lbl = v->volume.muted ? _("normal.volume.muted") : _("normal.volume.label");
    AugmaColor lcol = v->volume.muted ? pal->status_err : pal->ink_muted;
    augma_text_draw(&t->tc, cr, t->f_badge, lcol,
                    (AugmaRect){ r.x + 20, r.y, 64, r.h },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, lbl);

    double frac = v->volume.muted ? 0.0 : (double)v->volume.level / 100.0;
    norm_draw_progress(cr, r.x + 92, r.y + (r.h - 8.0) * 0.5, r.w - 166, 8.0,
                       frac, v->volume.muted ? &pal->status_err : NULL, pal);

    char val[8];
    snprintf(val, sizeof(val), "%d", v->volume.muted ? 0 : v->volume.level);
    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ r.x + r.w - 64, r.y, 44, r.h },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, val);
}

void norm_paint_zap(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_ZAP_RECT;
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);

    if (v->zap.band[0]) {
        norm_draw_badge(t, cr, r.x + 16, r.y + 18, 32.0, v->zap.band, AUGMA_BADGE_ACCENT, pal);
    }

    char disp[12] = "";
    size_t pos = 0;
    for (size_t i = 0; i < 3; i++) {
        if (i < v->zap.n_digits && v->zap.digits[i]) {
            disp[pos++] = v->zap.digits[i];
        } else if (v->zap.direct_mode) {
            disp[pos++] = '-';
        }
    }
    disp[pos] = '\0';

    augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                    (AugmaRect){ r.x + 92, r.y, r.w - 110, r.h },
                    AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, disp);
}

AugmaRect norm_alert_bounds(NormalTheme *t, const AugmaView *v) {
    (void)t;
    (void)v;
    return (AugmaRect){ 640, 48, 640, 88 };
}

void norm_paint_alert(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    AugmaRect r = norm_alert_bounds(t, v);
    const AugmaColor *bcol = v->alert.is_error ? &pal->status_err : &pal->accent;
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, bcol);

    if (v->alert.err.code[0]) {
        norm_draw_badge(t, cr, r.x + 18, r.y + 26, 34.0, v->alert.err.code,
                        v->alert.is_error ? AUGMA_BADGE_ERR : AUGMA_BADGE_ACCENT, pal);
    }
    int32_t tx = v->alert.err.code[0] ? (r.x + 140) : (r.x + 22);
    int32_t tw = r.x + r.w - tx - 20;
    augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                    (AugmaRect){ tx, r.y + 12, tw, 34 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, v->alert.err.what);
    const char *sub = v->alert.err.why[0] ? v->alert.err.why : v->alert.err.detail;
    if (sub[0]) {
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                        (AugmaRect){ tx, r.y + 46, tw, 28 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, sub);
    }
}

void norm_paint_ota(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_OTA_RECT;
    bool err = (v->ota.state == AUGMA_ACTION_FAILED);
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, err ? &pal->status_err : NULL);

    const char *hdr = err ? _("normal.update_error") : _("normal.system_update");
    augma_text_draw(&t->tc, cr, t->f_header, err ? pal->status_err : pal->ink_primary,
                    (AugmaRect){ r.x + 28, r.y + 24, r.w - 56, 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, hdr);
    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + 78.0, pal);

    augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                    (AugmaRect){ r.x + 28, r.y + 96, r.w - 56, 120 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, 3, false, v->ota.message);

    if (v->ota.error_code[0]) {
        norm_draw_badge(t, cr, r.x + 28, r.y + r.h - 60, 32.0, v->ota.error_code,
                        AUGMA_BADGE_ERR, pal);
    }
}

void norm_paint_about(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_ABOUT_RECT;
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);

    augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                    (AugmaRect){ r.x + 28, r.y + 20, r.w - 56, 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.about.title"));
    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + 72.0, pal);

    const struct { const char *k; const char *val; } items[] = {
        { _("normal.about.version"), v->about.version },
        { _("normal.about.profile"), v->about.profile },
        { _("normal.about.renderer"), v->about.renderer },
        { _("normal.about.tuner"), v->about.tuner },
        { _("normal.about.player"), v->about.player },
        { "CAS", v->about.cas },
        { _("normal.about.network"), v->about.net_mem },
        { _("normal.about.remote"), v->about.remote },
    };

    for (size_t i = 0; i < 8; i++) {
        int32_t y = r.y + 86 + (int32_t)i * 68;
        if (i > 0) norm_draw_divider(cr, r.x + 28, r.x + r.w - 28, (double)y, pal);
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ r.x + 28, y + 6, 200, 56 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, items[i].k);
        augma_text_draw(&t->tc, cr, t->f_row, pal->ink_primary,
                        (AugmaRect){ r.x + 240, y + 6, r.w - 268, 56 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true,
                        items[i].val[0] ? items[i].val : "-");
    }

    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + r.h - 54.0, pal);
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                    (AugmaRect){ r.x + 28, r.y + r.h - 48, r.w - 56, 38 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.nav.back_close"));
}

void norm_paint_conflict(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_CONFLICT_RECT;
    norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, &pal->status_warn);

    augma_text_draw(&t->tc, cr, t->f_header, pal->status_warn,
                    (AugmaRect){ r.x + 28, r.y + 22, r.w - 56, 44 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.tuner_conflict"));
    norm_draw_divider(cr, r.x + 24, r.x + r.w - 24, r.y + 76.0, pal);

    char msg[256];
    snprintf(msg, sizeof(msg), _("normal.tuner_conflict.detail"),
             v->conflict.holder_tuner, v->conflict.holder_service_text, v->conflict.holder_agents);
    augma_text_draw(&t->tc, cr, t->f_row, pal->ink_secondary,
                    (AugmaRect){ r.x + 28, r.y + 92, r.w - 56, 84 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, 2, false, msg);

    const char *opts[2] = { _("normal.cancel"), _("normal.force_switch") };
    size_t n_opts = v->conflict.force_allowed ? 2 : 1;
    for (size_t i = 0; i < n_opts; i++) {
        AugmaRect row = { r.x + 28, r.y + 210 + (int32_t)i * 78, r.w - 56, 66 };
        bool focused = (i == v->conflict.focus_row);
        if (focused) {
            norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, i == 1);
        } else {
            norm_draw_divider(cr, row.x, row.x + row.w, row.y, pal);
        }
        augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row,
                        (i == 1 && focused) ? pal->status_err : pal->ink_primary,
                        (AugmaRect){ row.x + 18, row.y, row.w - 36, row.h },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, opts[i]);
    }
}
