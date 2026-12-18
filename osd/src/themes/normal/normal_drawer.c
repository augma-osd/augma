#include "core/i18n.h"
#include "themes/normal/normal_style.h"
#include <stdio.h>
#include <string.h>

void norm_paint_drawer(NormalTheme *t, cairo_t *cr, const AugmaView *v) {
    const NormalPalette *pal = norm_pal(v);
    const AugmaRect r = NORM_DRAWER_RECT;

    if (norm_clip_hits(t, r)) {
        norm_draw_panel(cr, r, NORM_RAD_PANEL, pal, NULL);

        /* Compact Header + Inline Network Tabs */
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ r.x + 18, r.y + 12, 130, 38 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.channel"));

        double tx = r.x + r.w - 16.0;
        for (size_t idx = v->drawer.n_tabs; idx > 0; idx--) {
            size_t i = idx - 1;
            const char *lbl = v->drawer.tabs[i];
            double tw = augma_text_measure_width(&t->tc, t->f_badge, lbl, true) + 16.0;
            tx -= tw;
            bool active = (i == v->drawer.active_tab);
            if (active) {
                cairo_save(cr);
                norm_round_rect(cr, tx, r.y + 15.0, tw, 32.0, NORM_RAD_PILL);
                norm_set_rgba(cr, pal->accent_solid);
                cairo_fill(cr);
                cairo_restore(cr);
            }
            augma_text_draw(&t->tc, cr, t->f_badge,
                            active ? pal->ink_on_accent : pal->ink_muted,
                            (AugmaRect){ (int32_t)tx, r.y + 15, (int32_t)tw, 32 },
                            AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 1, true, lbl);
            tx -= 4.0;
        }

        norm_draw_divider(cr, r.x + 14, r.x + r.w - 14, r.y + 56.0, pal);

        /* Channel Rows (up to 9 rows, flat dividers) */
        if (v->drawer.list == VIEW_EMPTY || v->drawer.n_rows == 0) {
            const char *msg = (v->drawer.list == VIEW_LOADING) ? _("normal.loading") : _("normal.no_channels");
            augma_text_draw(&t->tc, cr, t->f_row, pal->ink_muted,
                            (AugmaRect){ r.x + 20, r.y + 80, r.w - 40, 120 },
                            AUGMA_ALIGN_CENTER, AUGMA_VALIGN_MIDDLE, 2, false, msg);
        } else {
            const int32_t row_y0 = r.y + 64;
            const int32_t row_h = 82;
            for (size_t i = 0; i < v->drawer.n_rows && i < 9; i++) {
                const AugmaViewChannel *ch = &v->drawer.rows[i];
                AugmaRect row = { r.x + 12, row_y0 + (int32_t)i * row_h, r.w - 24, row_h - 4 };
                if (!norm_clip_hits(t, row)) continue;

                bool focused = (i == v->drawer.focus_row);
                if (focused) {
                    norm_draw_focus_row(cr, row, NORM_RAD_ROW, pal, false);
                } else if (i > 0 && (i - 1) != v->drawer.focus_row) {
                    norm_draw_divider(cr, row.x + 8, row.x + row.w - 8, row.y, pal);
                }

                AugmaColor num_col = focused ? pal->accent
                                             : (ch->playable ? pal->ink_secondary : pal->ink_muted);
                augma_text_draw(&t->tc, cr, t->f_row_bold, num_col,
                                (AugmaRect){ row.x + 14, row.y + 8, 66, 32 },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, ch->number_text);

                AugmaColor name_col = ch->playable ? pal->ink_primary : pal->ink_muted;
                augma_text_draw(&t->tc, cr, focused ? t->f_row_bold : t->f_row, name_col,
                                (AugmaRect){ row.x + 84, row.y + 8, row.w - 130, 32 },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ch->name);

                if (ch->is_playing) {
                    cairo_save(cr);
                    norm_set_rgba(cr, pal->status_ok);
                    cairo_arc(cr, row.x + row.w - 22.0, row.y + 24.0, 5.0, 0, 2 * 3.14159265);
                    cairo_fill(cr);
                    cairo_restore(cr);
                }

                const char *ptitle = (ch->now.valid && ch->now.title[0])
                    ? ch->now.title
                    : (ch->playable ? _("normal.no_program_info") : _("normal.unsupported"));
                augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                                (AugmaRect){ row.x + 84, row.y + 42, row.w - 100, 28 },
                                AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ptitle);
            }
        }

        /* Compact Footer */
        norm_draw_divider(cr, r.x + 14, r.x + r.w - 14, r.y + r.h - 46.0, pal);
        char pos[24] = "";
        if (v->drawer.total > 0) {
            snprintf(pos, sizeof(pos), "%zu / %zu",
                     v->drawer.first_index + v->drawer.focus_row + 1, v->drawer.total);
        }
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ r.x + 18, r.y + r.h - 42, 110, 36 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, pos);
        augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                        (AugmaRect){ r.x + 130, r.y + r.h - 42, r.w - 148, 36 },
                        AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, false, _("normal.nav.select_switch"));
    }

    /* Slim Bottom-Aligned Inspector Pill */
    const AugmaRect insp = NORM_DRAWER_INSP;
    if (v->drawer.n_rows > 0 && v->drawer.focus_row < v->drawer.n_rows && norm_clip_hits(t, insp)) {
        const AugmaViewChannel *ch = &v->drawer.rows[v->drawer.focus_row];
        norm_draw_panel(cr, insp, NORM_RAD_PANEL, pal, NULL);

        int32_t ix = insp.x + 20;
        int32_t iw = insp.w - 40;
        if (v->drawer.insp_logo) {
            norm_draw_logo(cr, v->drawer.insp_logo, (AugmaRect){ ix, insp.y + 16, 64, 36 }, pal);
            ix += 76;
            iw -= 76;
        }

        char hdr[112];
        snprintf(hdr, sizeof(hdr), "%s %s · %s", ch->network, ch->number_text, ch->name);
        augma_text_draw(&t->tc, cr, t->f_small, pal->accent,
                        (AugmaRect){ ix, insp.y + 16, iw - 140, 30 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, true, hdr);

        if (v->drawer.insp_now.valid && v->drawer.insp_now.duration_ms > 1) {
            char a[8], b[8], tb[24];
            augma_fmt_hhmm(v->drawer.insp_now.start_ms, a);
            augma_fmt_hhmm(v->drawer.insp_now.start_ms + v->drawer.insp_now.duration_ms, b);
            snprintf(tb, sizeof(tb), "%s–%s", a, b);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ insp.x + insp.w - 160, insp.y + 16, 140, 30 },
                            AUGMA_ALIGN_RIGHT, AUGMA_VALIGN_MIDDLE, 1, true, tb);
        }

        const char *ntitle = (v->drawer.insp_now.valid && v->drawer.insp_now.title[0])
            ? v->drawer.insp_now.title : _("normal.no_program_info");
        augma_text_draw(&t->tc, cr, t->f_row_bold, pal->ink_primary,
                        (AugmaRect){ insp.x + 20, insp.y + 58, insp.w - 40, 34 },
                        AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, ntitle);

        if (v->drawer.insp_now.valid && v->drawer.insp_now.synopsis[0]) {
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_secondary,
                            (AugmaRect){ insp.x + 20, insp.y + 96, insp.w - 40, 56 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_TOP, 2, false, v->drawer.insp_now.synopsis);
        }

        if (v->drawer.insp_next.valid && v->drawer.insp_next.title[0]) {
            char ns[8], nb[192];
            augma_fmt_hhmm(v->drawer.insp_next.start_ms, ns);
            snprintf(nb, sizeof(nb), _("normal.next_program"), ns, v->drawer.insp_next.title);
            augma_text_draw(&t->tc, cr, t->f_small, pal->ink_muted,
                            (AugmaRect){ insp.x + 20, insp.y + insp.h - 34, insp.w - 40, 26 },
                            AUGMA_ALIGN_LEFT, AUGMA_VALIGN_MIDDLE, 1, false, nb);
        }
    }
}
