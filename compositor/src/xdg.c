#include "server.h"

#include <stdlib.h>
#include <string.h>
#include <wlr/util/log.h>

static void configure_toplevel(struct augma_toplevel *tl) {
    struct augma_output *output = augma_output_first_enabled(tl->server);
    if (!output) {
        return;
    }

    int ow = 0, oh = 0;
    wlr_output_effective_resolution(output->wlr_output, &ow, &oh);
    tl->geo.x = 0;
    tl->geo.y = 0;
    tl->geo.width = ow;
    tl->geo.height = oh;
    tl->content_scale = 1.0;
#if WLR_VERSION_MINOR >= 18
    const char *app_id = tl->xdg_surface->toplevel->app_id;
    if (ow == 1920 && oh == 1080 && app_id && strcmp(app_id, "moe.augma.bml") == 0) {
        tl->content_scale = 2.0;
    }
#endif

    tl->initial_configured = true;
    augma_wlr_xdg_toplevel_set_fullscreen(tl->xdg_surface, true);
    augma_wlr_xdg_toplevel_set_size(tl->xdg_surface,
                                   (int)(ow / tl->content_scale),
                                   (int)(oh / tl->content_scale));
}

void augma_xdg_reconfigure_all(struct augma_server *server) {
    struct augma_toplevel *tl;
    wl_list_for_each(tl, &server->toplevels, link) {
        configure_toplevel(tl);
    }
}

static void damage_toplevel_all_outputs(struct augma_toplevel *tl, bool whole) {
    struct wlr_box geo = {0};
    wlr_xdg_surface_get_geometry(tl->xdg_surface, &geo);
    double ox = tl->geo.x - geo.x * tl->content_scale;
    double oy = tl->geo.y - geo.y * tl->content_scale;

    struct augma_output *output;
    wl_list_for_each(output, &tl->server->outputs, link) {
        if (!output->enabled_ok) {
            continue;
        }
        if (whole) {
            augma_output_damage_whole(output);
        } else {
            augma_output_damage_surface(output, tl->xdg_surface->surface,
                                        ox, oy, tl->content_scale, false);
        }
    }
}

static void toplevel_handle_commit(struct wl_listener *listener, void *data) {
    struct augma_toplevel *tl = wl_container_of(listener, tl, surface_commit);
    if (tl->mapped) {
        damage_toplevel_all_outputs(tl, false);
    } else if (!tl->initial_configured) {
        configure_toplevel(tl);
    }
}

static void toplevel_handle_map(struct wl_listener *listener, void *data) {
    struct augma_toplevel *tl = wl_container_of(listener, tl, map);
    tl->mapped = true;

    /* Move most recently mapped toplevel to head of stack */
    wl_list_remove(&tl->link);
    wl_list_insert(&tl->server->toplevels, &tl->link);

    struct augma_output *output;
    wl_list_for_each(output, &tl->server->outputs, link) {
        if (output->enabled_ok) {
            wlr_surface_send_enter(tl->xdg_surface->surface, output->wlr_output);
        }
    }

    damage_toplevel_all_outputs(tl, true);
    augma_focus_update(tl->server);
}

static void toplevel_handle_unmap(struct wl_listener *listener, void *data) {
    struct augma_toplevel *tl = wl_container_of(listener, tl, unmap);
    tl->mapped = false;
    damage_toplevel_all_outputs(tl, true);
    augma_focus_update(tl->server);
}

static void toplevel_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_toplevel *tl = wl_container_of(listener, tl, destroy);
    struct augma_server *server = tl->server;

    if (tl->mapped) {
        damage_toplevel_all_outputs(tl, true);
    }

    wl_list_remove(&tl->map.link);
    wl_list_remove(&tl->unmap.link);
    wl_list_remove(&tl->destroy.link);
    wl_list_remove(&tl->surface_commit.link);
    wl_list_remove(&tl->link);
    free(tl);

    augma_focus_update(server);
}

struct augma_xdg_popup {
    struct augma_server *server;
    struct wlr_xdg_surface *xdg_surface;
    struct wl_listener commit;
    struct wl_listener destroy;
};

static void popup_handle_commit(struct wl_listener *listener, void *data) {
    struct augma_xdg_popup *p = wl_container_of(listener, p, commit);
#if WLR_VERSION_MINOR >= 18
    if (p->xdg_surface->initial_commit) {
        wlr_xdg_surface_schedule_configure(p->xdg_surface);
    }
#endif
    struct augma_output *output;
    wl_list_for_each(output, &p->server->outputs, link) {
        if (output->enabled_ok) {
            augma_output_damage_whole(output);
        }
    }
}

static void popup_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_xdg_popup *p = wl_container_of(listener, p, destroy);
    struct augma_output *output;
    wl_list_for_each(output, &p->server->outputs, link) {
        if (output->enabled_ok) {
            augma_output_damage_whole(output);
        }
    }
    wl_list_remove(&p->commit.link);
    wl_list_remove(&p->destroy.link);
    free(p);
}

static void setup_xdg_surface(struct augma_server *server, struct wlr_xdg_surface *xdg_surface) {
    if (xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP) {
        struct augma_xdg_popup *p = calloc(1, sizeof(*p));
        if (!p) {
            return;
        }
        p->server = server;
        p->xdg_surface = xdg_surface;
        p->commit.notify = popup_handle_commit;
        wl_signal_add(&xdg_surface->surface->events.commit, &p->commit);
        p->destroy.notify = popup_handle_destroy;
        wl_signal_add(&xdg_surface->events.destroy, &p->destroy);
        return;
    }

    if (xdg_surface->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL) {
        return;
    }

    struct augma_toplevel *tl = calloc(1, sizeof(*tl));
    if (!tl) {
        return;
    }
    tl->server = server;
    tl->xdg_surface = xdg_surface;
    wl_list_insert(&server->toplevels, &tl->link);

#if WLR_VERSION_MINOR >= 18
    tl->map.notify = toplevel_handle_map;
    wl_signal_add(&xdg_surface->surface->events.map, &tl->map);

    tl->unmap.notify = toplevel_handle_unmap;
    wl_signal_add(&xdg_surface->surface->events.unmap, &tl->unmap);
#else
    tl->map.notify = toplevel_handle_map;
    wl_signal_add(&xdg_surface->events.map, &tl->map);

    tl->unmap.notify = toplevel_handle_unmap;
    wl_signal_add(&xdg_surface->events.unmap, &tl->unmap);
#endif

    tl->destroy.notify = toplevel_handle_destroy;
    wl_signal_add(&xdg_surface->events.destroy, &tl->destroy);

    tl->surface_commit.notify = toplevel_handle_commit;
    wl_signal_add(&xdg_surface->surface->events.commit, &tl->surface_commit);

#if WLR_VERSION_MINOR < 18
    configure_toplevel(tl);
#endif
    wlr_log(WLR_DEBUG, "xdg_shell: new toplevel configured fullscreen (%dx%d)",
            tl->geo.width, tl->geo.height);
}

#if WLR_VERSION_MINOR >= 18
static void server_handle_new_xdg_toplevel(struct wl_listener *listener, void *data) {
    struct augma_server *server = wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel *toplevel = data;
    setup_xdg_surface(server, toplevel->base);
}

static void server_handle_new_xdg_popup(struct wl_listener *listener, void *data) {
    struct augma_server *server = wl_container_of(listener, server, new_xdg_popup);
    struct wlr_xdg_popup *popup = data;
    setup_xdg_surface(server, popup->base);
}
#else
static void server_handle_new_xdg_surface(struct wl_listener *listener, void *data) {
    struct augma_server *server = wl_container_of(listener, server, new_xdg_surface);
    setup_xdg_surface(server, data);
}
#endif

void augma_xdg_init(struct augma_server *server) {
#if WLR_VERSION_MINOR >= 18
    server->new_xdg_toplevel.notify = server_handle_new_xdg_toplevel;
    wl_signal_add(&server->xdg_shell->events.new_toplevel, &server->new_xdg_toplevel);
    server->new_xdg_popup.notify = server_handle_new_xdg_popup;
    wl_signal_add(&server->xdg_shell->events.new_popup, &server->new_xdg_popup);
#else
    server->new_xdg_surface.notify = server_handle_new_xdg_surface;
    wl_signal_add(&server->xdg_shell->events.new_surface,
                  &server->new_xdg_surface);
#endif
}
