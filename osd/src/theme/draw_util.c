#include "theme/draw_util.h"
#include "augma-build-config.h"
#ifdef AUGMA_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    PangoFontDescription *font;
    const char *text;
    int width, max_lines;
    AugmaTextAlign align;
    bool tabular;
} LayoutKey;

static guint layout_key_hash(gconstpointer ptr) {
    const LayoutKey *key = ptr;
    guint hash = key->font ? pango_font_description_hash(key->font) : 0;
    hash = hash * 31 + g_str_hash(key->text);
    hash = hash * 31 + (guint)key->width;
    hash = hash * 31 + (guint)key->max_lines;
    hash = hash * 31 + (guint)key->align;
    return hash * 31 + key->tabular;
}

static gboolean layout_key_equal(gconstpointer a, gconstpointer b) {
    const LayoutKey *x = a, *y = b;
    return x->width == y->width && x->max_lines == y->max_lines &&
           x->align == y->align && x->tabular == y->tabular &&
           ((!x->font && !y->font) || (x->font && y->font &&
             pango_font_description_equal(x->font, y->font))) &&
           strcmp(x->text, y->text) == 0;
}

static void layout_key_free(gpointer ptr) {
    LayoutKey *key = ptr;
    if (key->font) pango_font_description_free(key->font);
    g_free((char *)key->text);
    g_free(key);
}

void augma_text_ctx_init(AugmaTextCtx *tc, const char *font_family) {
    memset(tc, 0, sizeof(*tc));
#ifdef AUGMA_HAVE_FONTCONFIG
    static bool fc_inited = false;
    if (!fc_inited) {
        fc_inited = true;
        FcInit();
        char fdir[512];
        const char *env_dd = getenv("AUGMA_DATADIR");
        if (env_dd && env_dd[0]) {
            snprintf(fdir, sizeof(fdir), "%s/fonts", env_dd);
            if (access(fdir, R_OK) == 0) FcConfigAppFontAddDir(NULL, (const FcChar8 *)fdir);
        }
        snprintf(fdir, sizeof(fdir), "%s/fonts", AUGMA_DATADIR);
        if (access(fdir, R_OK) == 0) FcConfigAppFontAddDir(NULL, (const FcChar8 *)fdir);
        snprintf(fdir, sizeof(fdir), "%s/fonts", AUGMA_SOURCE_ROOT);
        if (access(fdir, R_OK) == 0) FcConfigAppFontAddDir(NULL, (const FcChar8 *)fdir);
    }
#endif
    augma_strlcpy(tc->font_family,
                  (font_family && font_family[0])
                      ? font_family
                      : "Kosugi Maru, Rounded M+ 1m for ARIB, Noto Sans CJK JP, IPAPGothic, WenQuanYi Zen Hei, DejaVu Sans",
                  sizeof(tc->font_family));
    snprintf(tc->tabular_family, sizeof(tc->tabular_family),
             "Rounded M+ 1m for ARIB, %s", tc->font_family);
#ifdef AUGMA_HAVE_FONTCONFIG
    tc->font_map = pango_cairo_font_map_new_for_font_type(CAIRO_FONT_TYPE_FT);
    if (!tc->font_map) tc->font_map = pango_cairo_font_map_new();
#else
    tc->font_map = pango_cairo_font_map_new();
#endif
    pango_cairo_font_map_set_resolution(PANGO_CAIRO_FONT_MAP(tc->font_map), 72.0);
    tc->pango_ctx = pango_font_map_create_context(tc->font_map);

    cairo_font_options_t *opts = cairo_font_options_create();
    cairo_font_options_set_antialias(opts, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(opts, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(opts, CAIRO_HINT_METRICS_ON);
    cairo_font_options_set_subpixel_order(opts, CAIRO_SUBPIXEL_ORDER_DEFAULT);
    pango_cairo_context_set_font_options(tc->pango_ctx, opts);
    cairo_font_options_destroy(opts);

    tc->tnum_attrs = pango_attr_list_new();
    pango_attr_list_insert(tc->tnum_attrs, pango_attr_font_features_new("tnum=1"));
    tc->layouts = g_hash_table_new_full(layout_key_hash, layout_key_equal, layout_key_free, g_object_unref);
    g_queue_init(&tc->layout_order);
}

void augma_text_ctx_free(AugmaTextCtx *tc) {
    if (!tc) return;
    g_queue_clear(&tc->layout_order);
    if (tc->layouts) g_hash_table_destroy(tc->layouts);
    if (tc->tnum_attrs) pango_attr_list_unref(tc->tnum_attrs);
    if (tc->pango_ctx) g_object_unref(tc->pango_ctx);
    if (tc->font_map) g_object_unref(tc->font_map);
    memset(tc, 0, sizeof(*tc));
}

PangoFontDescription *augma_font_desc_new(const char *family, double px_size, PangoWeight weight) {
    PangoFontDescription *d = pango_font_description_new();
    pango_font_description_set_family(d, family);
    pango_font_description_set_absolute_size(d, px_size * PANGO_SCALE);
    pango_font_description_set_weight(d, weight);
    return d;
}

static void apply_layout_font(AugmaTextCtx *tc, PangoLayout *layout,
                              PangoFontDescription *desc, bool tabular) {
    if (tabular && desc && tc->tabular_family[0]) {
        PangoFontDescription *td = pango_font_description_copy(desc);
        pango_font_description_set_family(td, tc->tabular_family);
        pango_layout_set_font_description(layout, td);
        pango_font_description_free(td);
    } else {
        pango_layout_set_font_description(layout, desc);
    }
    if (tabular && tc->tnum_attrs) pango_layout_set_attributes(layout, tc->tnum_attrs);
}

/* Transliterate Unicode 9.0 ARIB STD-B24 broadcast symbols (U+1F19B..U+1F1AC) not present in
   older ARIB fonts (such as [4K]/[8K]/[HDR]/[Hi-Res]) so live Japanese BS4K EPG never renders tofu. */
static const char *normalize_arib_symbols(const char *src, char *buf, size_t buf_sz) {
    static const char *const MAP[18] = {
        "[3D]", "[2nd]", "[2K]", "[4K]", "[8K]", "[5.1]",
        "[7.1]", "[22.2]", "[60P]", "[120P]", "[d]", "[HC]",
        "[HDR]", "[Hi-Res]", "[Lossless]", "[SHV]", "[UHD]", "[VOD]"
    };
    const unsigned char *p = (const unsigned char *)src;
    bool needs = false;
    while (*p) {
        if (p[0] == 0xF0 && p[1] == 0x9F && p[2] == 0x86 && p[3] >= 0x9B && p[3] <= 0xAC) {
            needs = true;
            break;
        }
        p++;
    }
    if (!needs) return src;

    p = (const unsigned char *)src;
    size_t out = 0;
    while (*p && out + 1 < buf_sz) {
        if (p[0] == 0xF0 && p[1] == 0x9F && p[2] == 0x86 && p[3] >= 0x9B && p[3] <= 0xAC) {
            const char *rep = MAP[p[3] - 0x9B];
            size_t rlen = strlen(rep);
            if (out + rlen < buf_sz) {
                memcpy(buf + out, rep, rlen);
                out += rlen;
            }
            p += 4;
        } else {
            buf[out++] = (char)*p++;
        }
    }
    buf[out] = '\0';
    return buf;
}

static PangoLayout *cached_layout(AugmaTextCtx *tc, PangoFontDescription *desc,
                                  const char *text, bool tabular, int width,
                                  int max_lines, AugmaTextAlign align) {
    LayoutKey lookup = { desc, text, width, max_lines, align, tabular };
    PangoLayout *layout = g_hash_table_lookup(tc->layouts, &lookup);
    if (layout) return layout;
    layout = pango_layout_new(tc->pango_ctx);
    apply_layout_font(tc, layout, desc, tabular);
    if (width >= 0) {
        pango_layout_set_width(layout, width);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        if (max_lines > 1) {
            pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
            pango_layout_set_height(layout, -max_lines);
            pango_layout_set_spacing(layout, 4 * PANGO_SCALE);
        } else {
            pango_layout_set_single_paragraph_mode(layout, TRUE);
            pango_layout_set_height(layout, -1);
        }
        pango_layout_set_alignment(layout, align == AUGMA_ALIGN_CENTER ? PANGO_ALIGN_CENTER :
                                   align == AUGMA_ALIGN_RIGHT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    }
    pango_layout_set_text(layout, text, -1);
    if (g_queue_get_length(&tc->layout_order) == 128)
        g_hash_table_remove(tc->layouts, g_queue_pop_head(&tc->layout_order));
    LayoutKey *key = g_new(LayoutKey, 1);
    *key = lookup;
    key->font = desc ? pango_font_description_copy(desc) : NULL;
    key->text = g_strdup(text);
    g_hash_table_insert(tc->layouts, key, layout);
    g_queue_push_tail(&tc->layout_order, key);
    return layout;
}

void augma_text_prewarm_label(AugmaTextCtx *tc, PangoFontDescription *desc,
                              int width, const char *text) {
    PangoLayout *layout = cached_layout(tc, desc, text, false,
                                        width * PANGO_SCALE, 1, AUGMA_ALIGN_LEFT);
    pango_layout_get_pixel_size(layout, NULL, NULL);
}

double augma_text_measure_width(AugmaTextCtx *tc, PangoFontDescription *desc,
                                const char *text, bool tabular) {
    if (!tc || !text || !text[0]) return 0.0;
    char norm[768];
    const char *s = normalize_arib_symbols(text, norm, sizeof(norm));
    PangoLayout *layout = cached_layout(tc, desc, s, tabular, -1, 0, AUGMA_ALIGN_LEFT);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    return (double)w;
}

void augma_text_draw(AugmaTextCtx *tc, cairo_t *cr, PangoFontDescription *desc,
                     AugmaColor color, AugmaRect box,
                     AugmaTextAlign halign, AugmaTextVAlign valign,
                     int max_lines, bool tabular, const char *text) {
    if (!tc || !cr || !text || !text[0] || box.w <= 0 || box.h <= 0) return;
    char norm[768];
    const char *s = normalize_arib_symbols(text, norm, sizeof(norm));

    PangoLayout *layout = cached_layout(tc, desc, s, tabular,
                                        box.w * PANGO_SCALE, max_lines, halign);

    int lw = 0, lh = 0;
    pango_layout_get_pixel_size(layout, &lw, &lh);

    double dy = (double)box.y;
    if (valign == AUGMA_VALIGN_MIDDLE) {
        dy = (double)box.y + ((double)box.h - (double)lh) * 0.5;
    } else if (valign == AUGMA_VALIGN_BOTTOM) {
        dy = (double)box.y + (double)box.h - (double)lh;
    }

    cairo_save(cr);
    cairo_rectangle(cr, box.x, box.y, box.w, box.h);
    cairo_clip(cr);
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
    cairo_move_to(cr, (double)box.x, floor(dy));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);

}

static void wall_to_tm(int64_t wall_ms, struct tm *out) {
    time_t sec = (time_t)(wall_ms / 1000LL);
    localtime_r(&sec, out);
}

void augma_fmt_hhmm(int64_t wall_ms, char out[8]) {
    struct tm tm;
    wall_to_tm(wall_ms, &tm);
    snprintf(out, 8, "%02u:%02u", (unsigned)tm.tm_hour % 24u, (unsigned)tm.tm_min % 60u);
}

void augma_fmt_hhmmss(int64_t wall_ms, char out[12]) {
    struct tm tm;
    wall_to_tm(wall_ms, &tm);
    snprintf(out, 12, "%02u:%02u:%02u",
             (unsigned)tm.tm_hour % 24u, (unsigned)tm.tm_min % 60u, (unsigned)tm.tm_sec % 60u);
}

void augma_fmt_date_dow(int64_t wall_ms, char out[24]) {
    static const char *const DOW[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    struct tm tm;
    wall_to_tm(wall_ms, &tm);
    int w = (tm.tm_wday >= 0 && tm.tm_wday < 7) ? tm.tm_wday : 0;
    snprintf(out, 24, "%04d.%02d.%02d %s",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, DOW[w]);
}

void augma_fmt_mmss(int64_t ms, char out[12]) {
    if (ms < 0) ms = 0;
    int64_t total_s = ms / 1000LL;
    int64_t mins = total_s / 60LL;
    int64_t secs = total_s % 60LL;
    snprintf(out, 12, "%02lld:%02lld", (long long)mins, (long long)secs);
}

bool augma_rect_equal(AugmaRect a, AugmaRect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

AugmaRect augma_rect_union(AugmaRect a, AugmaRect b) {
    if (a.w <= 0 || a.h <= 0) return b;
    if (b.w <= 0 || b.h <= 0) return a;
    int32_t x1 = a.x < b.x ? a.x : b.x;
    int32_t y1 = a.y < b.y ? a.y : b.y;
    int32_t x2 = (a.x + a.w) > (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y2 = (a.y + a.h) > (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return (AugmaRect){ x1, y1, x2 - x1, y2 - y1 };
}
