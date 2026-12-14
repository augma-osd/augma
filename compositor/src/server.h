#ifndef AUGMA_COMP_SERVER_H
#define AUGMA_COMP_SERVER_H

#include "config.h"
#include "wlr_compat.h"

#include <stdbool.h>
#include <stdint.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#if WLR_VERSION_MINOR >= 18
#include <wlr/types/wlr_damage_ring.h>
#else
#include <wlr/types/wlr_output_damage.h>
#endif
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_seat.h>
#if WLR_VERSION_MINOR < 18
#include <wlr/types/wlr_surface.h>
#endif
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/box.h>

struct augma_server {
    struct augma_comp_config cfg;

    struct wl_display *display;
    struct wl_event_loop *event_loop;

    struct wlr_backend *backend;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_compositor *compositor;
    struct wlr_output_layout *output_layout;
    struct wlr_xdg_shell *xdg_shell;
    struct wlr_layer_shell_v1 *layer_shell;
    struct wlr_seat *seat;

    struct wl_list outputs;    /* struct augma_output.link */
    struct wl_list toplevels;  /* struct augma_toplevel.link (MRU at head) */
    struct wl_list keyboards;  /* struct augma_keyboard.link */

    struct wl_listener new_output;
    struct wl_listener new_input;
    struct wl_listener new_xdg_surface;
#if WLR_VERSION_MINOR >= 18
    struct wl_listener new_xdg_toplevel;
    struct wl_listener new_xdg_popup;
#endif
    struct wl_listener new_layer_surface;

    struct wl_event_source *sigint_src;
    struct wl_event_source *sigterm_src;
    struct wl_event_source *startup_timer;

    struct wlr_surface *focused_surface;
    struct wl_listener focused_surface_destroy;

    bool any_output_enabled;
    bool shutting_down;
    int exit_code;
};

struct augma_output {
    struct wl_list link;
    struct augma_server *server;
    struct wlr_output *wlr_output;
#if WLR_VERSION_MINOR >= 18
    struct wlr_damage_ring damage_ring;
    struct wl_listener frame;
#else
    struct wlr_output_damage *damage;
    struct wl_listener damage_frame;
    struct wl_listener damage_destroy;
#endif

    /* Indexed by enum zwlr_layer_shell_v1_layer (0..3) */
    struct wl_list layers[4];

    struct wl_listener mode;
    struct wl_listener destroy;

    bool enabled_ok;
    bool format_verified;
    bool shutdown_cleared;
};

struct augma_layer_surface {
    struct wl_list link;
    struct augma_server *server;
    struct augma_output *output;
    struct wlr_layer_surface_v1 *layer_surface;
    enum zwlr_layer_shell_v1_layer layer;

    struct wlr_box geo;
    bool mapped;
    bool initial_configured;

    struct wl_listener map;
    struct wl_listener unmap;
    struct wl_listener destroy;
    struct wl_listener surface_commit;
};

struct augma_toplevel {
    struct wl_list link;
    struct augma_server *server;
    struct wlr_xdg_surface *xdg_surface;

    struct wlr_box geo;
    double content_scale;
    bool mapped;
    bool initial_configured;

    struct wl_listener map;
    struct wl_listener unmap;
    struct wl_listener destroy;
    struct wl_listener surface_commit;
};

struct augma_keyboard {
    struct wl_list link;
    struct augma_server *server;
    struct wlr_input_device *device;
    struct wlr_keyboard *wlr_keyboard;

    struct wl_listener modifiers;
    struct wl_listener key;
    struct wl_listener destroy;
};

/* output.c */
void augma_output_init(struct augma_server *server);
void augma_output_damage_surface(struct augma_output *output,
                                 struct wlr_surface *surface,
                                 double ox, double oy, double content_scale, bool whole);
void augma_output_damage_box(struct augma_output *output,
                             const struct wlr_box *logical_box);
void augma_output_damage_whole(struct augma_output *output);
void augma_output_clear_all_transparent(struct augma_server *server);
struct augma_output *augma_output_first_enabled(struct augma_server *server);
struct augma_output *augma_output_from_wlr(struct augma_server *server,
                                           struct wlr_output *wlr_output);

/* layers.c */
void augma_layers_init(struct augma_server *server);
void augma_layers_arrange_output(struct augma_output *output);
void augma_layers_handle_output_destroy(struct augma_output *output);

/* xdg.c */
void augma_xdg_init(struct augma_server *server);
void augma_xdg_reconfigure_all(struct augma_server *server);

/* input.c */
void augma_input_init(struct augma_server *server);
void augma_focus_update(struct augma_server *server);

#endif /* AUGMA_COMP_SERVER_H */
