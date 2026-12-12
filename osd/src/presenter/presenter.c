#include "presenter/presenter.h"
#include "core/log.h"
#include "core/loop.h"
#include <math.h>
#include <stdlib.h>

struct AugmaPresenter {
    bool has_prev_view;
    AugmaView prev_view;
#ifdef AUGMA_HAVE_CAPTION
    bool caption_had_bounds;
    AugmaRect caption_bounds;
    uint64_t caption_session_id;
    uint64_t caption_revision;
#endif
};

AugmaPresenter *augma_presenter_new(void) {
    return calloc(1, sizeof(AugmaPresenter));
}

void augma_presenter_free(AugmaPresenter *p) {
    free(p);
}

void augma_presenter_reset(AugmaPresenter *p) {
    if (!p) return;
    p->has_prev_view = false;
#ifdef AUGMA_HAVE_CAPTION
    p->caption_had_bounds = false;
#endif
}

static cairo_rectangle_int_t scale_rect_outward(AugmaRect r, double sx, double sy, int max_w, int max_h) {
    int x1 = (int)floor((double)r.x * sx) - 2;
    int y1 = (int)floor((double)r.y * sy) - 2;
    int x2 = (int)ceil((double)(r.x + r.w) * sx) + 2;
    int y2 = (int)ceil((double)(r.y + r.h) * sy) + 2;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > max_w) x2 = max_w;
    if (y2 > max_h) y2 = max_h;
    return (cairo_rectangle_int_t){ x1, y1, x2 > x1 ? (x2 - x1) : 0, y2 > y1 ? (y2 - y1) : 0 };
}

static int64_t compute_next_ms(AugmaApp *app, AugmaTheme *theme, const AugmaView *view) {
    int64_t next_ms = (theme && theme->ops->next_frame_ms) ? theme->ops->next_frame_ms(theme, view) : -1;
#ifdef AUGMA_HAVE_CAPTION
    if (augma_app_caption_active(app)) {
        int64_t caption_ms = augma_app_caption_next_ms(app);
        if (caption_ms >= 0 && (next_ms <= 0 || caption_ms < next_ms)) {
            next_ms = caption_ms > 0 ? caption_ms : 1;
        }
    }
#else
    (void)app;
#endif
    return next_ms;
}

bool augma_presenter_paint_app(AugmaPresenter *p, AugmaApp *app,
                               cairo_surface_t *surface, int width, int height,
                               cairo_region_t **buf_pending,
                               cairo_region_t *other_pending,
                               cairo_region_t **out_dmg,
                               int64_t *out_next_ms) {
    if (out_dmg) *out_dmg = NULL;
    if (out_next_ms) *out_next_ms = -1;
    if (!p || !app || !surface || width <= 0 || height <= 0) return false;

    AugmaTheme *theme = augma_app_theme(app);
    if (!theme) return false;

    AugmaView view;
    augma_app_build_view(app, &view);

    double sx = (double)width / (double)AUGMA_LOGICAL_W;
    double sy = (double)height / (double)AUGMA_LOGICAL_H;

    cairo_region_t *dmg = cairo_region_create();
#ifdef AUGMA_HAVE_CAPTION
    AugmaRect caption_bounds = {0};
    uint64_t caption_session_id = 0, caption_revision = 0;
    bool caption_has_bounds = augma_app_caption_bounds(app, &caption_bounds, &caption_session_id, &caption_revision);
    bool caption_changed = caption_has_bounds != p->caption_had_bounds ||
        (caption_has_bounds && (caption_session_id != p->caption_session_id ||
         caption_revision != p->caption_revision ||
         caption_bounds.x != p->caption_bounds.x || caption_bounds.y != p->caption_bounds.y ||
         caption_bounds.w != p->caption_bounds.w || caption_bounds.h != p->caption_bounds.h));
    if (caption_changed && p->caption_had_bounds) {
        cairo_rectangle_int_t r = scale_rect_outward(p->caption_bounds, sx, sy, width, height);
        if (r.width > 0 && r.height > 0) cairo_region_union_rectangle(dmg, &r);
    }
    if (caption_changed && caption_has_bounds) {
        cairo_rectangle_int_t r = scale_rect_outward(caption_bounds, sx, sy, width, height);
        if (r.width > 0 && r.height > 0) cairo_region_union_rectangle(dmg, &r);
    }
#endif

    AugmaRect rects[16];
    size_t nr = (size_t)-1;
    if (p->has_prev_view && theme->ops->damage) {
        nr = theme->ops->damage(theme, &p->prev_view, &view, rects, 16);
    }
    if (nr == (size_t)-1) {
        if (p->has_prev_view) {
            size_t np = theme->ops->bounds(theme, &p->prev_view, rects, 8);
            for (size_t i = 0; i < np; i++) {
                cairo_rectangle_int_t sr = scale_rect_outward(rects[i], sx, sy, width, height);
                if (sr.width > 0 && sr.height > 0) cairo_region_union_rectangle(dmg, &sr);
            }
        } else {
            cairo_rectangle_int_t full = { 0, 0, width, height };
            cairo_region_union_rectangle(dmg, &full);
        }
        size_t nn = theme->ops->bounds(theme, &view, rects, 8);
        for (size_t i = 0; i < nn; i++) {
            cairo_rectangle_int_t sr = scale_rect_outward(rects[i], sx, sy, width, height);
            if (sr.width > 0 && sr.height > 0) cairo_region_union_rectangle(dmg, &sr);
        }
    } else {
        for (size_t i = 0; i < nr; i++) {
            cairo_rectangle_int_t sr = scale_rect_outward(rects[i], sx, sy, width, height);
            if (sr.width > 0 && sr.height > 0) cairo_region_union_rectangle(dmg, &sr);
        }
    }

    bool pending_empty = (!buf_pending || !*buf_pending || cairo_region_is_empty(*buf_pending));
    if (cairo_region_is_empty(dmg) && pending_empty) {
        cairo_region_destroy(dmg);
        p->prev_view = view;
        p->has_prev_view = true;
#ifdef AUGMA_HAVE_CAPTION
        p->caption_had_bounds = caption_has_bounds;
        if (caption_has_bounds) p->caption_bounds = caption_bounds;
        p->caption_session_id = caption_session_id;
        p->caption_revision = caption_revision;
#endif
        if (out_next_ms) *out_next_ms = compute_next_ms(app, theme, &view);
        return false;
    }

    cairo_region_t *draw_reg = (buf_pending && *buf_pending)
        ? cairo_region_copy(*buf_pending)
        : cairo_region_create();
    cairo_region_union(draw_reg, dmg);

    uint64_t t0 = augma_monotonic_ms();
    cairo_t *cr = cairo_create(surface);
    int n_clip = cairo_region_num_rectangles(draw_reg);
    for (int i = 0; i < n_clip; i++) {
        cairo_rectangle_int_t cr_r;
        cairo_region_get_rectangle(draw_reg, i, &cr_r);
        cairo_rectangle(cr, cr_r.x, cr_r.y, cr_r.width, cr_r.height);
    }
    cairo_clip(cr);

    /* Clear clipped damage to 0x00000000 premultiplied transparent */
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, sx, sy);
#ifdef AUGMA_HAVE_CAPTION
    augma_app_caption_paint(app, cr);
#endif
    theme->ops->paint(theme, cr, &view);
    cairo_destroy(cr);
    cairo_surface_flush(surface);

    uint64_t dt = augma_monotonic_ms() - t0;
    AUGMA_DEBUG("presenter", "screen=%d paint=%llums dmg_rects=%d",
                (int)view.screen, (unsigned long long)dt, cairo_region_num_rectangles(dmg));

    if (buf_pending && *buf_pending) {
        cairo_region_destroy(*buf_pending);
        *buf_pending = cairo_region_create();
    }
    if (other_pending) {
        cairo_region_union(other_pending, dmg);
    }

    cairo_region_destroy(draw_reg);
    if (out_dmg) {
        *out_dmg = dmg;
    } else {
        cairo_region_destroy(dmg);
    }

    p->prev_view = view;
    p->has_prev_view = true;
#ifdef AUGMA_HAVE_CAPTION
    p->caption_had_bounds = caption_has_bounds;
    if (caption_has_bounds) p->caption_bounds = caption_bounds;
    p->caption_session_id = caption_session_id;
    p->caption_revision = caption_revision;
#endif

    if (out_next_ms) *out_next_ms = compute_next_ms(app, theme, &view);
    return true;
}

void augma_presenter_paint_view(AugmaTheme *theme, const AugmaView *view,
                                cairo_surface_t *surface, int width, int height) {
    if (!theme || !view || !surface || width <= 0 || height <= 0) return;
    double sx = (double)width / (double)AUGMA_LOGICAL_W;
    double sy = (double)height / (double)AUGMA_LOGICAL_H;

    cairo_t *cr = cairo_create(surface);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, sx, sy);
    theme->ops->paint(theme, cr, view);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
}
