#include "server.h"

#include <drm_fourcc.h>
#include <limits.h>
#include <math.h>
#include <pixman.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <wlr/types/wlr_matrix.h>
#if WLR_VERSION_MINOR >= 18
#include <wlr/render/pass.h>
#include <wlr/util/transform.h>
#endif
#include <wlr/util/log.h>
#include <wlr/util/region.h>

#if WLR_VERSION_MINOR < 18
static void scissor_output(struct wlr_output *wlr_output,
                           struct wlr_renderer *renderer,
                           const struct wlr_box *rect) {
    struct wlr_box box = *rect;
    int ow = 0, oh = 0;
    wlr_output_transformed_resolution(wlr_output, &ow, &oh);
    enum wl_output_transform transform =
        wlr_output_transform_invert(wlr_output->transform);
    wlr_box_transform(&box, &box, transform, ow, oh);
    wlr_renderer_scissor(renderer, &box);
}
#endif

struct render_surface_ctx {
    struct augma_output *output;
#if WLR_VERSION_MINOR >= 18
    struct wlr_render_pass *pass;
#else
    struct wlr_renderer *renderer;
#endif
    pixman_region32_t *damage;
    double ox;
    double oy;
    double content_scale;
};

static void render_surface_iterator(struct wlr_surface *surface,
                                    int sx, int sy, void *user_data) {
    struct render_surface_ctx *ctx = user_data;
    struct wlr_output *wlr_output = ctx->output->wlr_output;
    struct wlr_texture *texture = wlr_surface_get_texture(surface);
    if (!texture) {
        return;
    }

    double scale = wlr_output->scale;
    struct wlr_box box = {
        .x = (int)llround((ctx->ox + sx * ctx->content_scale) * scale),
        .y = (int)llround((ctx->oy + sy * ctx->content_scale) * scale),
        .width = (int)llround(surface->current.width * ctx->content_scale * scale),
        .height = (int)llround(surface->current.height * ctx->content_scale * scale),
    };
    if (box.width <= 0 || box.height <= 0) {
        return;
    }

    pixman_region32_t surf_damage;
    pixman_region32_init(&surf_damage);
    pixman_region32_intersect_rect(&surf_damage, ctx->damage,
                                   box.x, box.y, box.width, box.height);
    if (!pixman_region32_not_empty(&surf_damage)) {
        pixman_region32_fini(&surf_damage);
        return;
    }

#if WLR_VERSION_MINOR >= 18
    wlr_render_pass_add_texture(ctx->pass, &(struct wlr_render_texture_options){
        .texture = texture,
        .dst_box = box,
        .clip = &surf_damage,
        .transform = surface->current.transform,
        .filter_mode = ctx->content_scale == 2.0 ? WLR_SCALE_FILTER_NEAREST : WLR_SCALE_FILTER_BILINEAR,
    });
#else
    float matrix[9];
    enum wl_output_transform transform =
        wlr_output_transform_invert(surface->current.transform);
    wlr_matrix_project_box(matrix, &box, transform, 0.0f,
                           wlr_output->transform_matrix);

    int nrects = 0;
    pixman_box32_t *rects = pixman_region32_rectangles(&surf_damage, &nrects);
    for (int i = 0; i < nrects; i++) {
        struct wlr_box clip = {
            .x = rects[i].x1,
            .y = rects[i].y1,
            .width = rects[i].x2 - rects[i].x1,
            .height = rects[i].y2 - rects[i].y1,
        };
        scissor_output(wlr_output, ctx->renderer, &clip);
        wlr_render_texture_with_matrix(ctx->renderer, texture, matrix, 1.0f);
    }
#endif

    pixman_region32_fini(&surf_damage);
}

static void render_layer(struct augma_output *output,
                         enum zwlr_layer_shell_v1_layer layer,
#if WLR_VERSION_MINOR >= 18
                         struct wlr_render_pass *pass,
#endif
                         pixman_region32_t *damage) {
    /* TODO(v2): subtract wlr_output_layout output origin for multi-output setups */
    struct augma_layer_surface *ls;
    wl_list_for_each(ls, &output->layers[layer], link) {
        if (!ls->mapped) {
            continue;
        }
        struct render_surface_ctx ctx = {
            .output = output,
#if WLR_VERSION_MINOR >= 18
            .pass = pass,
#else
            .renderer = output->server->renderer,
#endif
            .damage = damage,
            .ox = ls->geo.x,
            .oy = ls->geo.y,
            .content_scale = 1.0,
        };
        wlr_layer_surface_v1_for_each_surface(ls->layer_surface,
                                              render_surface_iterator, &ctx);
    }
}

static void render_toplevels(struct augma_output *output,
#if WLR_VERSION_MINOR >= 18
                             struct wlr_render_pass *pass,
#endif
                             pixman_region32_t *damage) {
    /* TODO(v2): subtract wlr_output_layout output origin for multi-output setups */
    struct augma_toplevel *tl;
    /* Head is most-recently-mapped (topmost), so iterate reverse for painter's order */
    wl_list_for_each_reverse(tl, &output->server->toplevels, link) {
        if (!tl->mapped) {
            continue;
        }
        struct wlr_box geo = {0};
        wlr_xdg_surface_get_geometry(tl->xdg_surface, &geo);
        struct render_surface_ctx ctx = {
            .output = output,
#if WLR_VERSION_MINOR >= 18
            .pass = pass,
#else
            .renderer = output->server->renderer,
#endif
            .damage = damage,
            .ox = tl->geo.x - geo.x * tl->content_scale,
            .oy = tl->geo.y - geo.y * tl->content_scale,
            .content_scale = tl->content_scale,
        };
        wlr_xdg_surface_for_each_surface(tl->xdg_surface,
                                         render_surface_iterator, &ctx);
    }
}

static void frame_done_iterator(struct wlr_surface *surface,
                                int sx, int sy, void *user_data) {
    const struct timespec *now = user_data;
    wlr_surface_send_frame_done(surface, now);
}

static void send_frame_done_all(struct augma_output *output,
                                const struct timespec *now) {
    for (int layer = 0; layer < 4; layer++) {
        struct augma_layer_surface *ls;
        wl_list_for_each(ls, &output->layers[layer], link) {
            if (!ls->mapped) {
                continue;
            }
            wlr_layer_surface_v1_for_each_surface(ls->layer_surface,
                                                  frame_done_iterator, (void *)now);
        }
    }

    struct augma_toplevel *tl;
    wl_list_for_each(tl, &output->server->toplevels, link) {
        if (!tl->mapped) {
            continue;
        }
        wlr_xdg_surface_for_each_surface(tl->xdg_surface,
                                         frame_done_iterator, (void *)now);
    }
}

#if WLR_VERSION_MINOR >= 18
static void output_handle_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct augma_output *output = wl_container_of(listener, output, frame);
    struct augma_server *server = output->server;
    struct wlr_output *wlr_output = output->wlr_output;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    struct wlr_output_state state;
    wlr_output_state_init(&state);

    int buffer_age = 0;
    struct wlr_render_pass *pass = wlr_output_begin_render_pass(wlr_output, &state, &buffer_age, NULL);
    if (!pass) {
        wlr_output_state_finish(&state);
        if (!output->format_verified &&
            wlr_output->render_format == DRM_FORMAT_ARGB8888) {
            wlr_log(WLR_ERROR,
                    "ERROR augma-compositor: output %s rejected ARGB8888 (video would be hidden)",
                    wlr_output->name);
            struct wlr_output_state fallback_state;
            wlr_output_state_init(&fallback_state);
            if (server->cfg.allow_opaque_fallback) {
                wlr_output_state_set_render_format(&fallback_state, DRM_FORMAT_XRGB8888);
                wlr_output_commit_state(wlr_output, &fallback_state);
                wlr_damage_ring_add_whole(&output->damage_ring);
            } else {
                output->enabled_ok = false;
                wlr_output_state_set_enabled(&fallback_state, false);
                wlr_output_commit_state(wlr_output, &fallback_state);
            }
            wlr_output_state_finish(&fallback_state);
        }
        return;
    }

    pixman_region32_t damage;
    pixman_region32_init(&damage);
    wlr_damage_ring_get_buffer_damage(&output->damage_ring, buffer_age, &damage);

    if (!pixman_region32_not_empty(&damage)) {
        wlr_render_pass_submit(pass);
        wlr_output_state_finish(&state);
        goto frame_done;
    }

    int ow = 0, oh = 0;
    wlr_output_transformed_resolution(wlr_output, &ow, &oh);

    int nrects = 0;
    pixman_box32_t *rects = pixman_region32_rectangles(&damage, &nrects);
    for (int i = 0; i < nrects; i++) {
        struct wlr_box box = {
            .x = rects[i].x1,
            .y = rects[i].y1,
            .width = rects[i].x2 - rects[i].x1,
            .height = rects[i].y2 - rects[i].y1,
        };
        wlr_render_pass_add_rect(pass, &(struct wlr_render_rect_options){
            .box = box,
            .color = { 0.0f, 0.0f, 0.0f, 0.0f },
            .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
        });
    }

    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, pass, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, pass, &damage);
    render_toplevels(output, pass, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_TOP, pass, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, pass, &damage);

    wlr_render_pass_submit(pass);

    pixman_region32_t frame_damage;
    pixman_region32_init(&frame_damage);
    enum wl_output_transform transform =
        wlr_output_transform_invert(wlr_output->transform);
    wlr_region_transform(&frame_damage, &damage, transform, ow, oh);
    wlr_output_state_set_damage(&state, &frame_damage);
    pixman_region32_fini(&frame_damage);

    if (!wlr_output_commit_state(wlr_output, &state)) {
        wlr_log(WLR_ERROR, "output %s: wlr_output_commit_state failed", wlr_output->name);
    } else {
        output->format_verified = true;
        wlr_damage_ring_rotate(&output->damage_ring);
        if (server->shutting_down) {
            output->shutdown_cleared = true;
        }
    }
    wlr_output_state_finish(&state);

frame_done:
    pixman_region32_fini(&damage);
    send_frame_done_all(output, &now);
}
#else
static void output_handle_damage_frame(struct wl_listener *listener, void *data) {
    struct augma_output *output = wl_container_of(listener, output, damage_frame);
    struct augma_server *server = output->server;
    struct wlr_output *wlr_output = output->wlr_output;
    struct wlr_renderer *renderer = server->renderer;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    bool needs_frame = false;
    pixman_region32_t damage;
    pixman_region32_init(&damage);

    if (!wlr_output_damage_attach_render(output->damage, &needs_frame, &damage)) {
        pixman_region32_fini(&damage);
        if (!output->format_verified &&
            wlr_output->render_format == DRM_FORMAT_ARGB8888) {
            wlr_log(WLR_ERROR,
                    "ERROR augma-compositor: output %s rejected ARGB8888 (video would be hidden)",
                    wlr_output->name);
            if (server->cfg.allow_opaque_fallback) {
                wlr_log(WLR_INFO,
                        "output %s: allow_opaque_fallback=true, retrying with XRGB8888",
                        wlr_output->name);
                wlr_output_set_render_format(wlr_output, DRM_FORMAT_XRGB8888);
                wlr_output_commit(wlr_output);
                wlr_output_damage_add_whole(output->damage);
            } else {
                output->enabled_ok = false;
                wlr_output_enable(wlr_output, false);
                wlr_output_commit(wlr_output);
            }
        }
        return;
    }

    if (!needs_frame) {
        wlr_output_rollback(wlr_output);
        goto frame_done;
    }

    int ow = 0, oh = 0;
    wlr_output_transformed_resolution(wlr_output, &ow, &oh);

    wlr_renderer_begin(renderer, wlr_output->width, wlr_output->height);

    /* Clear ONLY damaged regions to fully transparent {0, 0, 0, 0}.
     * Pixman clear uses PIXMAN_OP_SRC so damaged pixels become 0x00000000
     * premultiplied, keeping the underlying video plane visible. */
    static const float clear_color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    int nrects = 0;
    pixman_box32_t *rects = pixman_region32_rectangles(&damage, &nrects);
    if (server->cfg.verbose && nrects > 0) {
        for (int i = 0; i < nrects; i++) {
            wlr_log(WLR_DEBUG, "output %s: damage[%d] = (%d,%d %dx%d)",
                    wlr_output->name, i,
                    rects[i].x1, rects[i].y1,
                    rects[i].x2 - rects[i].x1, rects[i].y2 - rects[i].y1);
        }
    }
    for (int i = 0; i < nrects; i++) {
        struct wlr_box box = {
            .x = rects[i].x1,
            .y = rects[i].y1,
            .width = rects[i].x2 - rects[i].x1,
            .height = rects[i].y2 - rects[i].y1,
        };
        scissor_output(wlr_output, renderer, &box);
        wlr_renderer_clear(renderer, clear_color);
    }

    /* Render surfaces strictly in z-order: BACKGROUND, BOTTOM, xdg, TOP, OVERLAY */
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, &damage);
    render_toplevels(output, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_TOP, &damage);
    render_layer(output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, &damage);

    wlr_renderer_scissor(renderer, NULL);
    wlr_renderer_end(renderer);

    /* Pass damage clips to DRM FB_DAMAGE_CLIPS in buffer-local coordinates */
    pixman_region32_t frame_damage;
    pixman_region32_init(&frame_damage);
    enum wl_output_transform transform =
        wlr_output_transform_invert(wlr_output->transform);
    wlr_region_transform(&frame_damage, &damage, transform, ow, oh);
    wlr_output_set_damage(wlr_output, &frame_damage);
    pixman_region32_fini(&frame_damage);

    if (!wlr_output_commit(wlr_output)) {
        struct wlr_output_mode *pref = wlr_output_preferred_mode(wlr_output);
        if (output->format_verified && pref && pref != wlr_output->current_mode) {
            wlr_log(WLR_INFO,
                    "output %s: HDMI mode changed; re-modesetting to preferred %dx%d@%d",
                    wlr_output->name, pref->width, pref->height, pref->refresh);
            wlr_output_set_mode(wlr_output, pref);
            wlr_output_set_render_format(wlr_output, DRM_FORMAT_ARGB8888);
            wlr_output_enable(wlr_output, true);
            wlr_output_damage_add_whole(output->damage);
            goto frame_done;
        }
        wlr_log(WLR_ERROR, "output %s: wlr_output_commit failed", wlr_output->name);
        if (!output->format_verified &&
            wlr_output->render_format == DRM_FORMAT_ARGB8888) {
            wlr_log(WLR_ERROR,
                    "ERROR augma-compositor: output %s rejected ARGB8888 (video would be hidden)",
                    wlr_output->name);
            if (server->cfg.allow_opaque_fallback) {
                wlr_output_set_render_format(wlr_output, DRM_FORMAT_XRGB8888);
                wlr_output_commit(wlr_output);
                wlr_output_damage_add_whole(output->damage);
            } else {
                output->enabled_ok = false;
                wlr_output_enable(wlr_output, false);
                wlr_output_commit(wlr_output);
            }
        }
    } else {
        output->format_verified = true;
        if (server->shutting_down) {
            output->shutdown_cleared = true;
        }
    }

frame_done:
    pixman_region32_fini(&damage);
    send_frame_done_all(output, &now);
}

static void output_handle_damage_destroy(struct wl_listener *listener, void *data) {
    struct augma_output *output = wl_container_of(listener, output, damage_destroy);
    wl_list_remove(&output->damage_frame.link);
    wl_list_remove(&output->damage_destroy.link);
    output->damage = NULL;
}
#endif

static void output_handle_mode(struct wl_listener *listener, void *data) {
    struct augma_output *output = wl_container_of(listener, output, mode);
#if WLR_VERSION_MINOR >= 18
    const struct wlr_output_event_commit *event = data;
    const uint32_t layout_flags = WLR_OUTPUT_STATE_MODE |
                                  WLR_OUTPUT_STATE_SCALE |
                                  WLR_OUTPUT_STATE_TRANSFORM |
                                  WLR_OUTPUT_STATE_ENABLED;
    if (!event || !event->state || !(event->state->committed & layout_flags)) {
        return;
    }
    int ow = 0, oh = 0;
    wlr_output_transformed_resolution(output->wlr_output, &ow, &oh);
    wlr_damage_ring_set_bounds(&output->damage_ring, ow, oh);
#else
    (void)data;
#endif
    augma_layers_arrange_output(output);
    augma_xdg_reconfigure_all(output->server);
    augma_output_damage_whole(output);
}

static void output_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_output *output = wl_container_of(listener, output, destroy);
    struct augma_server *server = output->server;

    augma_layers_handle_output_destroy(output);

#if WLR_VERSION_MINOR >= 18
    wl_list_remove(&output->frame.link);
    wlr_damage_ring_finish(&output->damage_ring);
#else
    if (output->damage) {
        wl_list_remove(&output->damage_frame.link);
        wl_list_remove(&output->damage_destroy.link);
        output->damage = NULL;
    }
#endif
    wl_list_remove(&output->mode.link);
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->link);

    wlr_output_layout_remove(server->output_layout, output->wlr_output);
    free(output);
    augma_focus_update(server);
}

static struct wlr_output_mode *pick_mode(struct wlr_output *wlr_output,
                                         const char *mode_str) {
    int req_w = 0, req_h = 0, req_mhz = 0;
    bool preferred = false;
    bool specific = augma_comp_parse_mode(mode_str, &req_w, &req_h, &req_mhz, &preferred);

    if (specific && !wl_list_empty(&wlr_output->modes)) {
        struct wlr_output_mode *best = NULL;
        int best_diff = INT_MAX;
        struct wlr_output_mode *m;
        wl_list_for_each(m, &wlr_output->modes, link) {
            if (m->width != req_w || m->height != req_h) {
                continue;
            }
            if (req_mhz > 0) {
                int diff = abs(m->refresh - req_mhz);
                if (diff <= 1000 && diff < best_diff) {
                    best = m;
                    best_diff = diff;
                }
            } else {
                if (!best || m->refresh > best->refresh) {
                    best = m;
                }
            }
        }
        if (best) {
            return best;
        }
        wlr_log(WLR_ERROR,
                "output %s: requested mode '%s' not found; falling back to preferred",
                wlr_output->name, mode_str);
    }

    struct wlr_output_mode *pref = wlr_output_preferred_mode(wlr_output);
    if (pref) {
        return pref;
    }
    if (!wl_list_empty(&wlr_output->modes)) {
        return wl_container_of(wlr_output->modes.next, pref, link);
    }
    return NULL;
}

static void apply_output_mode(struct wlr_output *wlr_output,
#if WLR_VERSION_MINOR >= 18
                              struct wlr_output_state *state,
#endif
                              const char *mode_str,
                              int *out_w, int *out_h) {
    if (!wl_list_empty(&wlr_output->modes)) {
        struct wlr_output_mode *mode = pick_mode(wlr_output, mode_str);
        if (mode) {
#if WLR_VERSION_MINOR >= 18
            wlr_output_state_set_mode(state, mode);
#else
            wlr_output_set_mode(wlr_output, mode);
#endif
            *out_w = mode->width;
            *out_h = mode->height;
            return;
        }
    } else {
        int req_w = 0, req_h = 0, req_mhz = 0;
        bool preferred = false;
        if (augma_comp_parse_mode(mode_str, &req_w, &req_h, &req_mhz, &preferred)) {
#if WLR_VERSION_MINOR >= 18
            wlr_output_state_set_custom_mode(state, req_w, req_h,
                                             req_mhz > 0 ? req_mhz : 60000);
#else
            wlr_output_set_custom_mode(wlr_output, req_w, req_h,
                                       req_mhz > 0 ? req_mhz : 60000);
#endif
            *out_w = req_w;
            *out_h = req_h;
            return;
        }
        if (wlr_output->width == 0 || wlr_output->height == 0) {
#if WLR_VERSION_MINOR >= 18
            wlr_output_state_set_custom_mode(state, 1920, 1080, 60000);
#else
            wlr_output_set_custom_mode(wlr_output, 1920, 1080, 60000);
#endif
            *out_w = 1920;
            *out_h = 1080;
            return;
        }
    }
    *out_w = wlr_output->width;
    *out_h = wlr_output->height;
}

static bool commit_initial_mode(struct augma_server *server,
                                struct wlr_output *wlr_output,
                                uint32_t render_format) {
    int init_w = 0, init_h = 0;
#if WLR_VERSION_MINOR >= 18
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    apply_output_mode(wlr_output, &state, server->cfg.output_mode, &init_w, &init_h);
    wlr_output_state_set_render_format(&state, render_format);
    wlr_output_state_set_enabled(&state, true);
    bool ok = wlr_output_commit_state(wlr_output, &state);
    wlr_output_state_finish(&state);
    return ok;
#else
    apply_output_mode(wlr_output, server->cfg.output_mode, &init_w, &init_h);
    wlr_output_set_render_format(wlr_output, render_format);
    wlr_output_enable(wlr_output, true);
    return wlr_output_commit(wlr_output);
#endif
}

static void server_handle_new_output(struct wl_listener *listener, void *data) {
    struct augma_server *server = wl_container_of(listener, server, new_output);
    struct wlr_output *wlr_output = data;

    if (!wlr_output_init_render(wlr_output, server->allocator, server->renderer)) {
        wlr_log(WLR_ERROR, "output %s: wlr_output_init_render failed", wlr_output->name);
        return;
    }

    bool committed = commit_initial_mode(server, wlr_output,
                                         server->cfg.render_format);
    if (!committed && server->cfg.render_format == DRM_FORMAT_ARGB8888) {
        wlr_log(WLR_ERROR,
                "ERROR augma-compositor: output %s rejected ARGB8888 (video would be hidden)",
                wlr_output->name);
        if (server->cfg.allow_opaque_fallback) {
            wlr_log(WLR_INFO,
                    "output %s: allow_opaque_fallback=true, retrying with XRGB8888",
                    wlr_output->name);
            committed = commit_initial_mode(server, wlr_output,
                                            DRM_FORMAT_XRGB8888);
        } else {
#if WLR_VERSION_MINOR >= 18
            struct wlr_output_state s;
            wlr_output_state_init(&s);
            wlr_output_state_set_enabled(&s, false);
            wlr_output_commit_state(wlr_output, &s);
            wlr_output_state_finish(&s);
#else
            wlr_output_enable(wlr_output, false);
            wlr_output_commit(wlr_output);
#endif
            return;
        }
    }

    if (!committed) {
        wlr_log(WLR_ERROR, "output %s: initial commit failed; disabling output",
                wlr_output->name);
#if WLR_VERSION_MINOR >= 18
        struct wlr_output_state s;
        wlr_output_state_init(&s);
        wlr_output_state_set_enabled(&s, false);
        wlr_output_commit_state(wlr_output, &s);
        wlr_output_state_finish(&s);
#else
        wlr_output_enable(wlr_output, false);
        wlr_output_commit(wlr_output);
#endif
        return;
    }

    struct augma_output *output = calloc(1, sizeof(*output));
    if (!output) {
        return;
    }
    output->server = server;
    output->wlr_output = wlr_output;
    output->enabled_ok = true;
    for (int i = 0; i < 4; i++) {
        wl_list_init(&output->layers[i]);
    }

#if WLR_VERSION_MINOR >= 18
    output->mode.notify = output_handle_mode;
    wl_signal_add(&wlr_output->events.commit, &output->mode);

    output->destroy.notify = output_handle_destroy;
    wl_signal_add(&wlr_output->events.destroy, &output->destroy);

    wlr_damage_ring_init(&output->damage_ring);
    int ow = 0, oh = 0;
    wlr_output_transformed_resolution(wlr_output, &ow, &oh);
    wlr_damage_ring_set_bounds(&output->damage_ring, ow, oh);

    output->frame.notify = output_handle_frame;
    wl_signal_add(&wlr_output->events.frame, &output->frame);
#else
    output->mode.notify = output_handle_mode;
    wl_signal_add(&wlr_output->events.mode, &output->mode);

    output->destroy.notify = output_handle_destroy;
    wl_signal_add(&wlr_output->events.destroy, &output->destroy);

    output->damage = wlr_output_damage_create(wlr_output);
    if (!output->damage) {
        wlr_log(WLR_ERROR, "output %s: wlr_output_damage_create failed", wlr_output->name);
        wl_list_remove(&output->mode.link);
        wl_list_remove(&output->destroy.link);
        free(output);
        return;
    }

    output->damage_frame.notify = output_handle_damage_frame;
    wl_signal_add(&output->damage->events.frame, &output->damage_frame);

    output->damage_destroy.notify = output_handle_damage_destroy;
    wl_signal_add(&output->damage->events.destroy, &output->damage_destroy);
#endif

    wl_list_insert(&server->outputs, &output->link);
    wlr_output_layout_add_auto(server->output_layout, wlr_output);

    if (!server->any_output_enabled) {
        server->any_output_enabled = true;
        if (server->startup_timer) {
            wl_event_source_timer_update(server->startup_timer, 0);
        }
    }

    /* Force the first transparent frame so the scanout plane comes up clear */
    augma_output_damage_whole(output);
    wlr_log(WLR_INFO, "output %s enabled (%dx%d, format=0x%08x)",
            wlr_output->name, wlr_output->width, wlr_output->height,
            wlr_output->render_format);
}

void augma_output_init(struct augma_server *server) {
    server->new_output.notify = server_handle_new_output;
    wl_signal_add(&server->backend->events.new_output, &server->new_output);
}

struct damage_surface_ctx {
    struct augma_output *output;
    double ox;
    double oy;
    double content_scale;
    bool whole;
};

static void damage_surface_iterator(struct wlr_surface *surface,
                                    int sx, int sy, void *user_data) {
    struct damage_surface_ctx *ctx = user_data;
    struct augma_output *output = ctx->output;
    if (!output) {
        return;
    }
#if WLR_VERSION_MINOR < 18
    if (!output->damage) {
        return;
    }
#endif

    double scale = output->wlr_output->scale;
    if (ctx->whole) {
        struct wlr_box box = {
            .x = (int)llround((ctx->ox + sx * ctx->content_scale) * scale),
            .y = (int)llround((ctx->oy + sy * ctx->content_scale) * scale),
            .width = (int)llround(surface->current.width * ctx->content_scale * scale),
            .height = (int)llround(surface->current.height * ctx->content_scale * scale),
        };
        if (box.width > 0 && box.height > 0) {
#if WLR_VERSION_MINOR >= 18
            wlr_damage_ring_add_box(&output->damage_ring, &box);
#else
            wlr_output_damage_add_box(output->damage, &box);
#endif
        }
    } else {
        pixman_region32_t damage;
        pixman_region32_init(&damage);
        wlr_surface_get_effective_damage(surface, &damage);
        if (pixman_region32_not_empty(&damage)) {
            wlr_region_scale(&damage, &damage, (float)(scale * ctx->content_scale));
            pixman_region32_translate(&damage,
                                      (int)llround((ctx->ox + sx * ctx->content_scale) * scale),
                                      (int)llround((ctx->oy + sy * ctx->content_scale) * scale));
#if WLR_VERSION_MINOR >= 18
            wlr_damage_ring_add(&output->damage_ring, &damage);
#else
            wlr_output_damage_add(output->damage, &damage);
#endif
        }
        pixman_region32_fini(&damage);
    }

    if (!wl_list_empty(&surface->current.frame_callback_list)) {
        wlr_output_schedule_frame(output->wlr_output);
    }
}

void augma_output_damage_surface(struct augma_output *output,
                                 struct wlr_surface *surface,
                                 double ox, double oy, double content_scale, bool whole) {
    if (!output || !surface) {
        return;
    }
#if WLR_VERSION_MINOR < 18
    if (!output->damage) {
        return;
    }
#endif
    struct damage_surface_ctx ctx = {
        .output = output,
        .ox = ox,
        .oy = oy,
        .content_scale = content_scale,
        .whole = whole,
    };
    wlr_surface_for_each_surface(surface, damage_surface_iterator, &ctx);
#if WLR_VERSION_MINOR >= 18
    wlr_output_schedule_frame(output->wlr_output);
#endif
}

void augma_output_damage_box(struct augma_output *output,
                             const struct wlr_box *logical_box) {
    if (!output || !logical_box) {
        return;
    }
#if WLR_VERSION_MINOR < 18
    if (!output->damage) {
        return;
    }
#endif
    if (logical_box->width <= 0 || logical_box->height <= 0) {
        return;
    }
    double scale = output->wlr_output->scale;
    struct wlr_box box = {
        .x = (int)llround(logical_box->x * scale),
        .y = (int)llround(logical_box->y * scale),
        .width = (int)llround(logical_box->width * scale),
        .height = (int)llround(logical_box->height * scale),
    };
#if WLR_VERSION_MINOR >= 18
    wlr_damage_ring_add_box(&output->damage_ring, &box);
    wlr_output_schedule_frame(output->wlr_output);
#else
    wlr_output_damage_add_box(output->damage, &box);
#endif
}

void augma_output_damage_whole(struct augma_output *output) {
    if (!output) {
        return;
    }
#if WLR_VERSION_MINOR >= 18
    wlr_damage_ring_add_whole(&output->damage_ring);
    wlr_output_schedule_frame(output->wlr_output);
#else
    if (!output->damage) {
        return;
    }
    wlr_output_damage_add_whole(output->damage);
#endif
}

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static bool all_outputs_shutdown_cleared(struct augma_server *server) {
    struct augma_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->enabled_ok && output->wlr_output->enabled &&
            !output->shutdown_cleared) {
            return false;
        }
    }
    return true;
}

void augma_output_clear_all_transparent(struct augma_server *server) {
    server->shutting_down = true;

    /* 1. Prefer committing the final transparent frame via the normal event loop
     *    damage handler so any in-flight DRM page-flip finishes cleanly without EBUSY. */
    struct augma_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output->shutdown_cleared = false;
        if (output->enabled_ok && output->wlr_output->enabled) {
            augma_output_damage_whole(output);
        }
    }

    uint64_t deadline = monotonic_ms() + 250u;
    while (!all_outputs_shutdown_cleared(server) && monotonic_ms() < deadline) {
        if (wl_event_loop_dispatch(server->event_loop, 16) < 0) {
            break;
        }
    }

    /* 2. Direct commit fallback for any output that did not fire a frame within 250 ms */
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->enabled_ok || !output->wlr_output->enabled) {
            continue;
        }
        if (output->shutdown_cleared) {
            wlr_log(WLR_INFO, "shutdown: output %s cleared to transparent",
                    output->wlr_output->name);
            continue;
        }
        struct wlr_output *wlr_output = output->wlr_output;
#if WLR_VERSION_MINOR >= 18
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        struct wlr_render_pass *pass = wlr_output_begin_render_pass(wlr_output, &state, NULL, NULL);
        if (!pass) {
            wlr_output_state_finish(&state);
            wlr_log(WLR_ERROR, "shutdown: output %s fallback begin_render_pass failed",
                    wlr_output->name);
            continue;
        }
        wlr_render_pass_add_rect(pass, &(struct wlr_render_rect_options){
            .box = { 0, 0, wlr_output->width, wlr_output->height },
            .color = { 0.0f, 0.0f, 0.0f, 0.0f },
            .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
        });
        wlr_render_pass_submit(pass);
        pixman_region32_t full;
        pixman_region32_init_rect(&full, 0, 0, wlr_output->width, wlr_output->height);
        wlr_output_state_set_damage(&state, &full);
        pixman_region32_fini(&full);
        if (!wlr_output_commit_state(wlr_output, &state)) {
            wlr_log(WLR_ERROR, "shutdown: output %s fallback transparent commit failed",
                    wlr_output->name);
        } else {
            output->shutdown_cleared = true;
            wlr_log(WLR_INFO, "shutdown: output %s cleared to transparent (fallback)",
                    wlr_output->name);
        }
        wlr_output_state_finish(&state);
#else
        static const float clear_color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (!wlr_output_attach_render(wlr_output, NULL)) {
            wlr_log(WLR_ERROR, "shutdown: output %s fallback attach_render failed",
                    wlr_output->name);
            continue;
        }
        wlr_renderer_begin(server->renderer, wlr_output->width, wlr_output->height);
        wlr_renderer_clear(server->renderer, clear_color);
        wlr_renderer_end(server->renderer);

        pixman_region32_t full;
        pixman_region32_init_rect(&full, 0, 0, wlr_output->width, wlr_output->height);
        wlr_output_set_damage(wlr_output, &full);
        pixman_region32_fini(&full);

        if (!wlr_output_commit(wlr_output)) {
            wlr_log(WLR_ERROR, "shutdown: output %s fallback transparent commit failed",
                    wlr_output->name);
        } else {
            output->shutdown_cleared = true;
            wlr_log(WLR_INFO, "shutdown: output %s cleared to transparent (fallback)",
                    wlr_output->name);
        }
#endif
    }
}

struct augma_output *augma_output_first_enabled(struct augma_server *server) {
    struct augma_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->enabled_ok && output->wlr_output->enabled) {
            return output;
        }
    }
    return NULL;
}

struct augma_output *augma_output_from_wlr(struct augma_server *server,
                                           struct wlr_output *wlr_output) {
    struct augma_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->wlr_output == wlr_output) {
            return output;
        }
    }
    return NULL;
}
