#include "caption/render.h"
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

typedef struct {
    cairo_surface_t *surface;
    int x, y;
} CaptionSurface;

struct AugmaCaptionRender {
    aribcc_context_t *context;
    aribcc_renderer_t *renderer;
    bool trace, visible;
    int64_t shown_pts, shown_duration;
    int64_t *transitions;
    size_t transition_count;
    bool b62_active;
    CaptionSurface *surfaces;
    uint32_t surface_count;
    int bounds_x, bounds_y, bounds_w, bounds_h;
    int64_t cached_pts, cached_cue_pts, cached_duration;
    bool cache_valid;
    uint64_t revision;
};

static void clear_cache(AugmaCaptionRender *r) {
    for (uint32_t i = 0; i < r->surface_count; i++)
        cairo_surface_destroy(r->surfaces[i].surface);
    free(r->surfaces);
    r->surfaces = NULL;
    r->surface_count = 0;
    r->cache_valid = false;
    r->revision++;
}

AugmaCaptionRender *augma_caption_render_new(int width, int height) {
    AugmaCaptionRender *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->trace = getenv("AUGMA_CAPTION_TRACE") != NULL;
    r->context = aribcc_context_alloc();
    if (!r->context) { free(r); return NULL; }
    r->renderer = aribcc_renderer_alloc(r->context);
    if (!r->renderer || !aribcc_renderer_initialize(r->renderer, ARIBCC_CAPTIONTYPE_CAPTION,
            ARIBCC_FONTPROVIDER_TYPE_AUTO, ARIBCC_TEXTRENDERER_TYPE_AUTO) ||
        !aribcc_renderer_set_frame_size(r->renderer, width, height)) {
        augma_caption_render_free(r);
        return NULL;
    }
    static const char *const k_caption_fonts[] = {
        "Rounded M+ 1m for ARIB",
        "Kosugi Maru",
    };
    aribcc_renderer_set_default_font_family(r->renderer, k_caption_fonts, 2, true);
    return r;
}

void augma_caption_render_free(AugmaCaptionRender *r) {
    if (!r) return;
    clear_cache(r);
    if (r->renderer) aribcc_renderer_free(r->renderer);
    free(r->transitions);
    aribcc_context_free(r->context);
    free(r);
}

bool augma_caption_render_resize(AugmaCaptionRender *r, int width, int height) {
    clear_cache(r);
    return aribcc_renderer_set_frame_size(r->renderer, width, height);
}

static void add_transition(AugmaCaptionRender *r, int64_t pts) {
    int64_t *p = realloc(r->transitions, (r->transition_count + 1) * sizeof(*p));
    if (!p) return;
    r->transitions = p; r->transitions[r->transition_count++] = pts;
}
static void add_caption_transitions(AugmaCaptionRender *r, const aribcc_caption_t *c) {
    if (c->pts == ARIBCC_PTS_NOPTS) return;
    add_transition(r, c->pts);
    if (c->wait_duration >= 0 && c->pts <= INT64_MAX - c->wait_duration)
        add_transition(r, c->pts + c->wait_duration);
}
bool augma_caption_render_append_b24(AugmaCaptionRender *r, const aribcc_caption_t *caption) {
    clear_cache(r);
    add_caption_transitions(r, caption);
    return aribcc_renderer_append_caption(r->renderer, caption);
}

bool augma_caption_render_append_b62(AugmaCaptionRender *r, const aribcc_b62_document_result_t *document) {
    clear_cache(r);
    for (uint32_t i = 0; i < document->caption_count; i++)
        add_caption_transitions(r, &document->captions[i]);
    for (size_t i = 0; i < aribcc_b62_document_sidecar_background_image_count(document->sidecar); i++) {
        const aribcc_b62_background_image_view_t *v = aribcc_b62_document_sidecar_background_image_at(document->sidecar, i);
        add_transition(r, v->begin_pts);
        if (v->has_end_pts) add_transition(r, v->end_pts);
    }
    r->b62_active = true;
    return aribcc_renderer_append_b62_document(r->renderer, document);
}

void augma_caption_render_flush(AugmaCaptionRender *r) {
    clear_cache(r);
    if (r->trace && r->visible)
        fprintf(stderr, "CAPTION_TRACE reset cue_ms=%lld\n", (long long)r->shown_pts);
    r->visible = false;
    r->transition_count = 0; r->b62_active = false;
    aribcc_renderer_flush(r->renderer);
}

static bool update_cache(AugmaCaptionRender *r, int64_t pts) {
    if (r->cache_valid && r->cached_pts == pts) return true;
    aribcc_render_status_t status = aribcc_renderer_try_render(r->renderer, pts);
    if (status == ARIBCC_RENDER_STATUS_ERROR) return false;
    if (r->cache_valid && r->surface_count == 0 && status == ARIBCC_RENDER_STATUS_NO_IMAGE) {
        r->cached_pts = pts;
        return true;
    }
    if (r->cache_valid && status == ARIBCC_RENDER_STATUS_GOT_IMAGE_UNCHANGED) {
        r->cached_pts = pts;
        return true;
    }
    aribcc_render_result_t result = {0};
    status = aribcc_renderer_render(r->renderer, pts, &result);
    if (status == ARIBCC_RENDER_STATUS_ERROR) return false;
    if (r->cache_valid && status == ARIBCC_RENDER_STATUS_GOT_IMAGE_UNCHANGED) {
        r->cached_pts = pts;
        r->cached_cue_pts = result.pts;
        r->cached_duration = result.duration;
        aribcc_render_result_cleanup(&result);
        return true;
    }
    clear_cache(r);
    r->bounds_x = 1920; r->bounds_y = 1080;
    int x2 = 0, y2 = 0;
    r->cached_cue_pts = result.pts;
    r->cached_duration = result.duration;
    if (result.image_count) {
        r->surfaces = calloc(result.image_count, sizeof(*r->surfaces));
        if (!r->surfaces) { aribcc_render_result_cleanup(&result); return false; }
    }
    for (uint32_t i = 0; i < result.image_count; i++) {
        const aribcc_image_t *im = &result.images[i];
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, im->width, im->height);
        if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(surface);
            aribcc_render_result_cleanup(&result);
            clear_cache(r);
            return false;
        }
        r->surfaces[i] = (CaptionSurface){ surface, im->dst_x, im->dst_y };
        r->surface_count++;
        unsigned char *data = cairo_image_surface_get_data(surface);
        int stride = cairo_image_surface_get_stride(surface);
        for (int y = 0; y < im->height; y++) {
            const uint8_t *src = im->bitmap + y * im->stride;
            uint32_t *dst = (uint32_t *)(data + y * stride);
            for (int x = 0; x < im->width; x++, src += 4) {
                unsigned a = src[3];
                dst[x] = (a << 24) | (((src[0] * a + 127) / 255) << 16) |
                         (((src[1] * a + 127) / 255) << 8) | ((src[2] * a + 127) / 255);
            }
        }
        cairo_surface_mark_dirty(surface);
        if (im->dst_x < r->bounds_x) r->bounds_x = im->dst_x;
        if (im->dst_y < r->bounds_y) r->bounds_y = im->dst_y;
        if (im->dst_x + im->width > x2) x2 = im->dst_x + im->width;
        if (im->dst_y + im->height > y2) y2 = im->dst_y + im->height;
    }
    r->bounds_w = x2 > r->bounds_x ? x2 - r->bounds_x : 0;
    r->bounds_h = y2 > r->bounds_y ? y2 - r->bounds_y : 0;
    r->cached_pts = pts;
    r->cache_valid = true;
    aribcc_render_result_cleanup(&result);
    return true;
}

int64_t augma_caption_render_next_ms(AugmaCaptionRender *r, int64_t pts) {
    int64_t next = INT64_MAX;
    size_t n = 0;
    for (size_t i = 0; i < r->transition_count; i++) {
        int64_t t = r->transitions[i];
        if (t > pts) { r->transitions[n++] = t; if (t < next) next = t; }
    }
    r->transition_count = n;
    if (r->b62_active) {
        if (update_cache(r, pts) && r->surface_count && next > pts + 100)
            next = pts + 100;
    }
    return next == INT64_MAX ? -1 : next - pts;
}

bool augma_caption_render_bounds(AugmaCaptionRender *r, int64_t pts, int *x, int *y, int *w, int *h,
                                 uint64_t *revision) {
    if (!update_cache(r, pts)) return false;
    *x = r->bounds_x; *y = r->bounds_y; *w = r->bounds_w; *h = r->bounds_h;
    *revision = r->revision;
    return true;
}

bool augma_caption_render_paint(AugmaCaptionRender *r, cairo_t *cr, int64_t pts) {
    if (!update_cache(r, pts)) return false;
    if (r->trace) {
        bool visible = r->surface_count != 0;
        if ((visible && (!r->visible || r->cached_cue_pts != r->shown_pts)) || (!visible && r->visible)) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            fprintf(stderr, "CAPTION_TRACE %s master_ms=%lld cue_ms=%lld duration_ms=%lld monotonic_ms=%lld images=%u\n",
                visible ? "show" : "clear", (long long)pts,
                (long long)(visible ? r->cached_cue_pts : r->shown_pts),
                (long long)(visible ? r->cached_duration : r->shown_duration),
                (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000, r->surface_count);
            r->visible = visible;
            if (visible) { r->shown_pts = r->cached_cue_pts; r->shown_duration = r->cached_duration; }
        }
    }
    for (uint32_t i = 0; i < r->surface_count; i++) {
        cairo_set_source_surface(cr, r->surfaces[i].surface, r->surfaces[i].x, r->surfaces[i].y);
        cairo_paint(cr);
    }
    return true;
}
