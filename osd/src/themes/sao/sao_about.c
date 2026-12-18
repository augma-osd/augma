#include "core/i18n.h"
#include "themes/sao/sao_style.h"
#include <stdio.h>
#include <string.h>

/* Canonical SCREEN_ABOUT ("About Augma") + SAO / Ordinal Scale Easter Eggs (#90) */
void sao_paint_about(SaoTheme *t, cairo_t *cr, const AugmaView *v) {
    const SaoPalette *pal = sao_pal(v);
    const AugmaRect r = SAO_ABOUT_RECT;
    sao_draw_card(cr, r, SAO_RAD_MAIN, 0.0, pal, NULL, NULL);

    /* 1. Left Hero Subcard */
    AugmaRect hero = { r.x + 32, r.y + 32, 448, r.h - 64 };
    cairo_save(cr);
    sao_round_rect(cr, hero.x, hero.y, hero.w, hero.h, 16.0);
    sao_set_rgba(cr, pal->slot_recess);
    cairo_fill_preserve(cr);
    sao_set_rgba(cr, v->about.easter_egg_unlocked ? pal->focus_stroke : pal->divider);
    cairo_set_line_width(cr, v->about.easter_egg_unlocked ? 2.2 : 1.2);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* 4-Facet Split-Diamond AUGMA Emblem */
    sao_draw_augma_diamond(cr, hero.x + hero.w * 0.5, hero.y + 132.0, 134.0, 152.0, pal->is_dark);

    /* Title A U G M A + version badge */
    augma_text_draw(&t->tc, cr, t->f_header, pal->ink_primary,
                    (AugmaRect){ hero.x + 20, hero.y + 224, hero.w - 40, 48 },
                    AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, false, "A  U  G  M  A");

    char ver_badge[64];
    snprintf(ver_badge, sizeof(ver_badge), _("sao.about.internal_beater_badge"),
             v->about.version[0] ? v->about.version : "0.1.0");
    double vbw = sao_measure_badge(t, ver_badge);
    sao_draw_badge(t, cr, hero.x + (hero.w - vbw) * 0.5, hero.y + 282.0, 38.0,
                   ver_badge, AUGMA_BADGE_ACCENT, pal);

    sao_draw_divider(cr, hero.x + 24, hero.x + hero.w - 24, hero.y + 344.0, pal);

    /* Canonical Lore Status Block */
    const bool egg = v->about.easter_egg_unlocked;
    const AugmaColor gold = pal->focus_stroke;
    const char *lore_k[4] = { "UNIT MODEL", "CARDINAL", "OS AR RANK", "IDLE ALPHA" };
    const char *lore_v[4] = {
        "AUGMA-OS // REV.2026",
        egg ? "SEED NEXUS // 11.07" : "NORMAL (SEED LINK)",
        egg ? "#0001  [CROWN]" : "#0009  [ACTIVE]",
        "0x00000000 (PASS)",
    };
    for (int i = 0; i < 4; i++) {
        int32_t ly = hero.y + 374 + i * 102;
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ hero.x + 24, ly, hero.w - 48, 30 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, lore_k[i]);
        AugmaColor vc = ((i == 1 || i == 2) && egg) ? gold
                      : (i == 3 ? pal->status_ok : pal->ink_primary);
        augma_text_draw(&t->tc, cr, t->f_badge, vc,
                        (AugmaRect){ hero.x + 24, ly + 34, hero.w - 48, 34 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, lore_v[i]);
    }

    /* 2. Right Live Telemetry Grid */
    int32_t rx = r.x + 512;
    int32_t rw = r.w - 544;
    int32_t ry = r.y + 32;

    augma_text_draw(&t->tc, cr, t->f_panel_hdr, pal->accent_sky,
                    (AugmaRect){ rx, ry + 2, rw - 240, 50 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false,
                    "// SYSTEM TELEMETRY");

    const char *mode_lbl = pal->is_dark ? "DARK MODE" : "LIGHT MODE";
    double mlw = sao_measure_badge(t, mode_lbl);
    sao_draw_badge(t, cr, rx + rw - mlw, ry + 8.0, 38.0, mode_lbl, AUGMA_BADGE_ACCENT, pal);

    sao_draw_divider(cr, rx, rx + rw, ry + 62.0, pal);

    const char *row_k[7] = {
        "Platform Profile",
        "Overlay Renderer",
        "Tuner Backend",
        "Player Router",
        "Remote / Input",
        "CAS / Smartcard",
        "Network & Memory",
    };
    const char *row_v[7] = {
        v->about.profile[0]  ? v->about.profile  : "Augma",
        v->about.renderer[0] ? v->about.renderer : "Wayland SHM ARGB8888 • 1920x1080",
        v->about.tuner[0]    ? v->about.tuner    : "--",
        v->about.player[0]   ? v->about.player   : "Multi-Route Player Router",
        v->about.remote[0]   ? v->about.remote   : (v->remote.name[0] ? v->remote.name : "--"),
        v->about.cas[0]      ? v->about.cas      : "--",
        v->about.net_mem[0]  ? v->about.net_mem  : "--",
    };

    for (int i = 0; i < 7; i++) {
        int32_t cy = ry + 78 + i * 96;
        AugmaRect card = { rx, cy, rw, 84 };
        cairo_save(cr);
        sao_round_rect(cr, card.x, card.y, card.w, card.h, 12.0);
        sao_set_rgba(cr, pal->slot_recess);
        cairo_fill_preserve(cr);
        sao_set_rgba(cr, pal->divider);
        cairo_set_line_width(cr, 1.1);
        cairo_stroke(cr);
        cairo_restore(cr);

        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ card.x + 22, card.y + 8, card.w - 44, 26 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, row_k[i]);
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ card.x + 22, card.y + 38, card.w - 44, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, row_v[i]);
    }

    /* Footer */
    const char *l_back = v->remote.labels.back[0] ? v->remote.labels.back : _("sao.about.back");
    const char *l_exit = (v->remote.caps & AUGMA_RCAP_EXIT)
        ? (v->remote.labels.exit[0] ? v->remote.labels.exit : _("sao.about.exit"))
        : l_back;
    char footer[192];
    if (v->screen == SCREEN_SETTINGS) {
        snprintf(footer, sizeof(footer),
                 _("sao.about.settings_clear"), l_exit);
    } else {
        snprintf(footer, sizeof(footer),
                 _("sao.about.settings_return"), l_back, l_exit);
    }
    augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                    (AugmaRect){ rx, ry + 772, rw, 46 },
                    AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, footer);
}
