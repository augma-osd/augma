#include "server.h"

#include <stdlib.h>
#include <wlr/util/log.h>

static void arrange_layer_surface(struct augma_layer_surface *ls) {
    if (!ls->output) {
        return;
    }

    int ow = 0, oh = 0;
    wlr_output_effective_resolution(ls->output->wlr_output, &ow, &oh);

    /* Arrange against the full output box (exclusive zones are ignored; no panel) */
    const struct wlr_layer_surface_v1_state *state = &ls->layer_surface->current;
    const uint32_t both_horiz =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    const uint32_t both_vert =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;

    struct wlr_box box = {0};

    if ((state->anchor & both_horiz) == both_horiz) {
        box.x = (int)state->margin.left;
        box.width = ow - (int)state->margin.left - (int)state->margin.right;
    } else {
        box.width = state->desired_width > 0 ? (int)state->desired_width : ow;
        if (state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) {
            box.x = (int)state->margin.left;
        } else if (state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) {
            box.x = ow - box.width - (int)state->margin.right;
        } else {
            box.x = (ow - box.width) / 2;
        }
    }

    if ((state->anchor & both_vert) == both_vert) {
        box.y = (int)state->margin.top;
        box.height = oh - (int)state->margin.top - (int)state->margin.bottom;
    } else {
        box.height = state->desired_height > 0 ? (int)state->desired_height : oh;
        if (state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) {
            box.y = (int)state->margin.top;
        } else if (state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) {
            box.y = oh - box.height - (int)state->margin.bottom;
        } else {
            box.y = (oh - box.height) / 2;
        }
    }

    if (box.width < 1) {
        box.width = 1;
    }
    if (box.height < 1) {
        box.height = 1;
    }

    bool geo_changed = (ls->geo.x != box.x || ls->geo.y != box.y ||
                        ls->geo.width != box.width || ls->geo.height != box.height);
    if (ls->mapped && geo_changed) {
        augma_output_damage_box(ls->output, &ls->geo);
        augma_output_damage_box(ls->output, &box);
    }

    ls->geo = box;

    if (!ls->initial_configured ||
        (int)state->actual_width != box.width ||
        (int)state->actual_height != box.height) {
        ls->initial_configured = true;
        wlr_layer_surface_v1_configure(ls->layer_surface,
                                       (uint32_t)box.width, (uint32_t)box.height);
    }
}

void augma_layers_arrange_output(struct augma_output *output) {
    if (!output) {
        return;
    }
    for (int layer = 0; layer < 4; layer++) {
        struct augma_layer_surface *ls;
        wl_list_for_each(ls, &output->layers[layer], link) {
            arrange_layer_surface(ls);
        }
    }
}

void augma_layers_handle_output_destroy(struct augma_output *output) {
    for (int layer = 0; layer < 4; layer++) {
        struct augma_layer_surface *ls, *tmp;
        wl_list_for_each_safe(ls, tmp, &output->layers[layer], link) {
            ls->output = NULL;
            wlr_layer_surface_v1_destroy(ls->layer_surface);
        }
    }
}

static void layer_handle_commit(struct wl_listener *listener, void *data) {
    struct augma_layer_surface *ls =
        wl_container_of(listener, ls, surface_commit);
    struct wlr_layer_surface_v1 *wlr_ls = ls->layer_surface;

    if (!ls->output) {
        return;
    }

    if (ls->layer != wlr_ls->current.layer &&
        wlr_ls->current.layer <= ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
        wl_list_remove(&ls->link);
        ls->layer = wlr_ls->current.layer;
        wl_list_insert(&ls->output->layers[ls->layer], &ls->link);
        if (ls->mapped) {
            augma_output_damage_box(ls->output, &ls->geo);
        }
        augma_focus_update(ls->server);
    }

    if (wlr_ls->current.committed != 0 || (!ls->mapped && !ls->initial_configured)) {
        arrange_layer_surface(ls);
        augma_focus_update(ls->server);
    }

    if (ls->mapped) {
        augma_output_damage_surface(ls->output, wlr_ls->surface,
                                    ls->geo.x, ls->geo.y, 1.0, false);
    }
}

static void layer_handle_map(struct wl_listener *listener, void *data) {
    struct augma_layer_surface *ls = wl_container_of(listener, ls, map);
    ls->mapped = true;
    if (ls->output) {
        wlr_surface_send_enter(ls->layer_surface->surface, ls->output->wlr_output);
        augma_output_damage_box(ls->output, &ls->geo);
    }
    augma_focus_update(ls->server);
}

static void layer_handle_unmap(struct wl_listener *listener, void *data) {
    struct augma_layer_surface *ls = wl_container_of(listener, ls, unmap);
    ls->mapped = false;
    ls->initial_configured = false;
    if (ls->output) {
        augma_output_damage_box(ls->output, &ls->geo);
    }
    augma_focus_update(ls->server);
}

static void layer_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_layer_surface *ls = wl_container_of(listener, ls, destroy);
    struct augma_server *server = ls->server;

    if (ls->mapped && ls->output) {
        augma_output_damage_box(ls->output, &ls->geo);
    }

    wl_list_remove(&ls->map.link);
    wl_list_remove(&ls->unmap.link);
    wl_list_remove(&ls->destroy.link);
    wl_list_remove(&ls->surface_commit.link);
    wl_list_remove(&ls->link);
    free(ls);

    augma_focus_update(server);
}

static void server_handle_new_layer_surface(struct wl_listener *listener, void *data) {
    struct augma_server *server =
        wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1 *layer_surface = data;

    struct augma_output *output = NULL;
    if (layer_surface->output == NULL) {
        output = augma_output_first_enabled(server);
        if (!output) {
            wlr_log(WLR_ERROR, "layer_shell: no enabled output for new layer surface");
            wlr_layer_surface_v1_destroy(layer_surface);
            return;
        }
        layer_surface->output = output->wlr_output;
    } else {
        output = augma_output_from_wlr(server, layer_surface->output);
        if (!output) {
            wlr_log(WLR_ERROR, "layer_shell: requested output is not active");
            wlr_layer_surface_v1_destroy(layer_surface);
            return;
        }
    }

    struct augma_layer_surface *ls = calloc(1, sizeof(*ls));
    if (!ls) {
        wlr_layer_surface_v1_destroy(layer_surface);
        return;
    }

    ls->server = server;
    ls->output = output;
    ls->layer_surface = layer_surface;
    ls->layer = layer_surface->pending.layer;
    if (ls->layer > ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
        ls->layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    }

    wl_list_insert(&output->layers[ls->layer], &ls->link);

#if WLR_VERSION_MINOR >= 18
    ls->map.notify = layer_handle_map;
    wl_signal_add(&layer_surface->surface->events.map, &ls->map);

    ls->unmap.notify = layer_handle_unmap;
    wl_signal_add(&layer_surface->surface->events.unmap, &ls->unmap);
#else
    ls->map.notify = layer_handle_map;
    wl_signal_add(&layer_surface->events.map, &ls->map);

    ls->unmap.notify = layer_handle_unmap;
    wl_signal_add(&layer_surface->events.unmap, &ls->unmap);
#endif

    ls->destroy.notify = layer_handle_destroy;
    wl_signal_add(&layer_surface->events.destroy, &ls->destroy);

    ls->surface_commit.notify = layer_handle_commit;
    wl_signal_add(&layer_surface->surface->events.commit, &ls->surface_commit);

#if WLR_VERSION_MINOR < 18
    /* wlroots 0.15 announces the surface before its first commit. */
    struct wlr_layer_surface_v1_state old_state = layer_surface->current;
    layer_surface->current = layer_surface->pending;
    arrange_layer_surface(ls);
    layer_surface->current = old_state;
#endif

    wlr_log(WLR_DEBUG, "layer_shell: new surface ns='%s' layer=%u geo=(%d,%d %dx%d)",
            layer_surface->namespace ? layer_surface->namespace : "",
            ls->layer, ls->geo.x, ls->geo.y, ls->geo.width, ls->geo.height);
}

void augma_layers_init(struct augma_server *server) {
    server->new_layer_surface.notify = server_handle_new_layer_surface;
    wl_signal_add(&server->layer_shell->events.new_surface,
                  &server->new_layer_surface);
}
