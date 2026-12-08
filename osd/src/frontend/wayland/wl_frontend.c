#include "frontend/frontend.h"
#include "core/config.h"
#include "core/log.h"
#include "core/loop.h"
#include "input/keymap.h"
#include "presenter/presenter.h"
#include "wl/shm.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    AugmaFrontend base;
    AugmaApp *app;
    AugmaLoop *loop;
    AugmaPresenter *presenter;
    int wl_fd_id;

    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct wl_keyboard *keyboard;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct xdg_wm_base *xdg_wm_base;

    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct xdg_surface *xdg_surface;
    struct xdg_toplevel *xdg_toplevel;
    struct wl_callback *frame_cb;

    bool configured;
    bool shift_held;
    int width;
    int height;
    AugmaShmBuffer bufs[2];
    int next_buf;

    bool dirty;
    uint64_t last_paint_ms;
    int anim_timer_id;
    int repaint_timer_id;

    /* Client-side repeat state */
    AugmaAction repeat_action;
    int repeat_timer_id;
} AugmaWlFrontend;

static void schedule_repaint(AugmaWlFrontend *c);
static void wl_frontend_destroy(AugmaFrontend *f);

static void stop_repeat(AugmaWlFrontend *c) {
    if (c->repeat_timer_id > 0 && c->loop) {
        augma_loop_cancel_timer(c->loop, c->repeat_timer_id);
        c->repeat_timer_id = 0;
    }
    c->repeat_action = ACT_NONE;
}

static void on_repeat_timer(void *ud) {
    AugmaWlFrontend *c = ud;
    c->repeat_timer_id = 0;
    if (c->repeat_action == ACT_NONE) return;
    augma_app_handle_action(c->app, c->repeat_action, true);
    uint32_t rate = augma_keymap_repeat_rate_hz(augma_app_keymap(c->app));
    uint32_t interval = rate > 0 ? (1000U / rate) : 83U;
    c->repeat_timer_id = augma_loop_add_timer(c->loop, interval, false, on_repeat_timer, c);
}

/* --- wl_keyboard listener (raw evdev keymap FIRST, no xkbcommon needed) --- */
static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format, int32_t fd, uint32_t size) {
    (void)data; (void)kb; (void)format; (void)size;
    if (fd >= 0) close(fd);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surf, struct wl_array *keys) {
    (void)data; (void)kb; (void)serial; (void)surf; (void)keys;
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *surf) {
    (void)kb; (void)serial; (void)surf;
    stop_repeat(data);
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
    (void)kb; (void)serial; (void)time;
    AugmaWlFrontend *c = data;
    AugmaKeymap *km = augma_app_keymap(c->app);
    AugmaAction a = augma_keymap_lookup(km, key);
    AUGMA_DEBUG("wl-input", "evdev=%u state=%u -> %s", key, state, augma_action_name(a));

    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        stop_repeat(c);
        if (augma_app_handle_text_key(c->app, key, c->shift_held)) {
            return;
        }
        if (a != ACT_NONE) {
            augma_app_handle_action(c->app, a, false);
            if (augma_keymap_should_repeat(km, a)) {
                c->repeat_action = a;
                uint32_t delay = augma_keymap_repeat_delay_ms(km);
                c->repeat_timer_id = augma_loop_add_timer(c->loop, delay, false, on_repeat_timer, c);
            }
        }
    } else if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (c->repeat_action == a) stop_repeat(c);
    }
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t dep, uint32_t lat, uint32_t loc, uint32_t grp) {
    (void)kb; (void)serial; (void)lat; (void)loc; (void)grp;
    AugmaWlFrontend *c = data;
    if (c) c->shift_held = (dep & 1u) != 0;
}

static void kb_repeat_info(void *data, struct wl_keyboard *kb, int32_t rate, int32_t delay) {
    (void)data; (void)kb; (void)rate; (void)delay;
}

static const struct wl_keyboard_listener KB_LISTENER = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat_info,
};

/* --- wl_seat listener --- */
static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
    AugmaWlFrontend *c = data;
    bool has_kb = (caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
    if (has_kb && !c->keyboard) {
        c->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(c->keyboard, &KB_LISTENER, c);
    } else if (!has_kb && c->keyboard) {
        stop_repeat(c);
        wl_keyboard_destroy(c->keyboard);
        c->keyboard = NULL;
    }
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
    (void)data; (void)seat; (void)name;
}

static const struct wl_seat_listener SEAT_LISTENER = {
    .capabilities = seat_capabilities,
    .name = seat_name,
};

/* --- xdg_wm_base / layer_shell listeners --- */
static void xdg_wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(wm, serial);
}

static const struct xdg_wm_base_listener XDG_WM_LISTENER = {
    .ping = xdg_wm_ping,
};

static void reallocate_buffers(AugmaWlFrontend *c, int w, int h) {
    if (w <= 0) w = AUGMA_LOGICAL_W;
    if (h <= 0) h = AUGMA_LOGICAL_H;
    if (c->width == w && c->height == h && c->bufs[0].wl_buf) return;

    augma_shm_buffer_fini(&c->bufs[0]);
    augma_shm_buffer_fini(&c->bufs[1]);
    c->width = w;
    c->height = h;
    augma_shm_buffer_init(&c->bufs[0], c->shm, w, h);
    augma_shm_buffer_init(&c->bufs[1], c->shm, w, h);
    augma_presenter_reset(c->presenter);

    char info[128];
    snprintf(info, sizeof(info), "Wayland SHM ARGB8888 • %dx%d", w, h);
    augma_app_set_renderer_info(c->app, info);
}

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t w, uint32_t h) {
    AugmaWlFrontend *c = data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    reallocate_buffers(c, (int)w, (int)h);
    c->configured = true;
    c->dirty = true;
    schedule_repaint(c);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
    (void)ls;
    AugmaWlFrontend *c = data;
    AUGMA_WARN("wl", "layer surface closed by compositor");
    augma_loop_quit(c->loop);
}

static const struct zwlr_layer_surface_v1_listener LAYER_LISTENER = {
    .configure = layer_configure,
    .closed = layer_closed,
};

static void xdg_surface_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
    AugmaWlFrontend *c = data;
    xdg_surface_ack_configure(xs, serial);
    reallocate_buffers(c, c->width > 0 ? c->width : AUGMA_LOGICAL_W,
                          c->height > 0 ? c->height : AUGMA_LOGICAL_H);
    c->configured = true;
    c->dirty = true;
    schedule_repaint(c);
}

static const struct xdg_surface_listener XDG_SURFACE_LISTENER = {
    .configure = xdg_surface_configure,
};

static void xdg_toplevel_configure(void *data, struct xdg_toplevel *tl,
                                   int32_t w, int32_t h, struct wl_array *states) {
    (void)tl; (void)states;
    AugmaWlFrontend *c = data;
    if (w > 0 && h > 0) {
        c->width = w;
        c->height = h;
    }
}

static void xdg_toplevel_close(void *data, struct xdg_toplevel *tl) {
    (void)tl;
    AugmaWlFrontend *c = data;
    augma_loop_quit(c->loop);
}

static const struct xdg_toplevel_listener XDG_TOPLEVEL_LISTENER = {
    .configure = xdg_toplevel_configure,
    .close = xdg_toplevel_close,
};

/* --- wl_registry --- */
static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
    AugmaWlFrontend *c = data;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        c->compositor = wl_registry_bind(reg, name, &wl_compositor_interface, version < 4 ? version : 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        c->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        c->seat = wl_registry_bind(reg, name, &wl_seat_interface, version < 7 ? version : 7);
        wl_seat_add_listener(c->seat, &SEAT_LISTENER, c);
    } else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
        c->layer_shell = wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, version < 4 ? version : 4);
    } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
        c->xdg_wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, version < 2 ? version : 2);
        xdg_wm_base_add_listener(c->xdg_wm_base, &XDG_WM_LISTENER, c);
    }
}

static void reg_remove(void *data, struct wl_registry *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener REG_LISTENER = {
    .global = reg_global,
    .global_remove = reg_remove,
};

/* --- Paint & frame scheduling --- */
static void on_frame_done(void *data, struct wl_callback *cb, uint32_t time) {
    (void)time;
    AugmaWlFrontend *c = data;
    wl_callback_destroy(cb);
    c->frame_cb = NULL;
    if (c->dirty) schedule_repaint(c);
}

static const struct wl_callback_listener FRAME_LISTENER = {
    .done = on_frame_done,
};

static void on_anim_timer(void *ud) {
    AugmaWlFrontend *c = ud;
    c->anim_timer_id = 0;
    c->dirty = true;
    schedule_repaint(c);
}

static void on_repaint_timer(void *ud) {
    AugmaWlFrontend *c = ud;
    c->repaint_timer_id = 0;
    schedule_repaint(c);
}

static void arm_anim_timer(AugmaWlFrontend *c, int64_t next_ms) {
    if (c->anim_timer_id > 0) {
        augma_loop_cancel_timer(c->loop, c->anim_timer_id);
        c->anim_timer_id = 0;
    }
    if (next_ms > 0) {
        c->anim_timer_id = augma_loop_add_timer(c->loop, (uint32_t)next_ms, false, on_anim_timer, c);
    }
}

static void paint_now(AugmaWlFrontend *c) {
    if (!c->configured || !c->surface || c->frame_cb) return;

    int bi = -1;
    if (!c->bufs[c->next_buf].busy) bi = c->next_buf;
    else if (!c->bufs[1 - c->next_buf].busy) bi = 1 - c->next_buf;
    if (bi < 0) return;

    AugmaShmBuffer *buf = &c->bufs[bi];
    AugmaShmBuffer *other = &c->bufs[1 - bi];

    cairo_region_t *dmg = NULL;
    int64_t next_ms = -1;
    bool painted = augma_presenter_paint_app(
        c->presenter, c->app, buf->cairo_surf, c->width, c->height,
        &buf->pending, other->pending, &dmg, &next_ms);

    c->dirty = false;
    if (!painted) {
        arm_anim_timer(c, next_ms);
        return;
    }

    wl_surface_attach(c->surface, buf->wl_buf, 0, 0);
    if (dmg) {
        int n_dmg = cairo_region_num_rectangles(dmg);
        uint32_t surf_ver = wl_surface_get_version(c->surface);
        for (int i = 0; i < n_dmg; i++) {
            cairo_rectangle_int_t dr;
            cairo_region_get_rectangle(dmg, i, &dr);
            if (surf_ver >= WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION) {
                wl_surface_damage_buffer(c->surface, dr.x, dr.y, dr.width, dr.height);
            } else {
                wl_surface_damage(c->surface, dr.x, dr.y, dr.width, dr.height);
            }
        }
        cairo_region_destroy(dmg);
    }

    c->frame_cb = wl_surface_frame(c->surface);
    wl_callback_add_listener(c->frame_cb, &FRAME_LISTENER, c);
    buf->busy = true;
    c->next_buf = 1 - bi;
    wl_surface_commit(c->surface);
    wl_display_flush(c->display);

    c->last_paint_ms = augma_monotonic_ms();
    arm_anim_timer(c, next_ms);
}

static void schedule_repaint(AugmaWlFrontend *c) {
    if (!c || !c->configured) return;
    if (c->frame_cb) return;
    int32_t max_fps = augma_app_config(c->app)->max_fps;
    uint64_t min_interval = (max_fps > 0) ? (uint64_t)(1000 / max_fps) : 33;
    uint64_t now = augma_monotonic_ms();
    if (c->last_paint_ms > 0 && now - c->last_paint_ms < min_interval) {
        if (c->repaint_timer_id <= 0) {
            uint32_t wait = (uint32_t)(min_interval - (now - c->last_paint_ms));
            c->repaint_timer_id = augma_loop_add_timer(c->loop, wait ? wait : 1, false, on_repaint_timer, c);
        }
        return;
    }
    paint_now(c);
}

static void on_app_dirty(void *ud) {
    AugmaWlFrontend *c = ud;
    c->dirty = true;
    schedule_repaint(c);
}

static void on_wl_fd(void *ud, int fd, uint32_t revents) {
    (void)fd;
    AugmaWlFrontend *c = ud;
    if (revents & AUGMA_IO_ERR) {
        AUGMA_ERR("wl", "Wayland display disconnected");
        augma_loop_quit(c->loop);
        return;
    }
    if (wl_display_dispatch(c->display) < 0) {
        AUGMA_ERR("wl", "wl_display_dispatch failed: %s", strerror(errno));
        augma_loop_quit(c->loop);
        return;
    }
    wl_display_flush(c->display);
}

static AugmaFrontend *wl_frontend_create(AugmaApp *app, const AugmaConfig *cfg, AugmaError *err) {
    if (!cfg) cfg = augma_app_config(app);
    const char *env_disp = getenv("WAYLAND_DISPLAY");
    const char *sock = (env_disp && env_disp[0]) ? env_disp : cfg->wl_socket;

    struct wl_display *dpy = NULL;
    for (int attempt = 0; attempt < 300; attempt++) {
        dpy = wl_display_connect(sock);
        if (dpy) break;
        if (attempt == 0) AUGMA_INFO("wl", "waiting for Wayland socket '%s'...", sock ? sock : "(default)");
        usleep(50000);
    }
    if (!dpy) {
        AUGMA_ERR("wl", "could not connect to Wayland display '%s' after 15s", sock ? sock : "(default)");
        if (err) augma_error_set(err, AUGMA_ERR_CONFIG, "Wayland connect failed: %s", sock ? sock : "(default)");
        return NULL;
    }

    AugmaWlFrontend *c = calloc(1, sizeof(*c));
    if (!c) { wl_display_disconnect(dpy); return NULL; }
    c->base.ops = &augma_frontend_wayland;
    c->app = app;
    c->loop = augma_app_loop(app);
    c->presenter = augma_presenter_new();
    c->display = dpy;

    c->registry = wl_display_get_registry(dpy);
    wl_registry_add_listener(c->registry, &REG_LISTENER, c);
    wl_display_roundtrip(dpy);
    wl_display_roundtrip(dpy);

    if (!c->compositor || !c->shm) {
        AUGMA_ERR("wl", "compositor missing wl_compositor or wl_shm");
        wl_frontend_destroy(&c->base);
        return NULL;
    }

    c->surface = wl_compositor_create_surface(c->compositor);
    struct wl_region *empty_in = wl_compositor_create_region(c->compositor);
    wl_surface_set_input_region(c->surface, empty_in);
    wl_region_destroy(empty_in);

    bool prefer_xdg = (strcmp(cfg->osd_surface, "xdg") == 0);
    if (!prefer_xdg && c->layer_shell) {
        c->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
            c->layer_shell, c->surface, NULL,
            ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "augma-osd");
        zwlr_layer_surface_v1_set_anchor(c->layer_surface,
            ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(c->layer_surface, 0, 0);
        zwlr_layer_surface_v1_set_exclusive_zone(c->layer_surface, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            c->layer_surface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
        zwlr_layer_surface_v1_add_listener(c->layer_surface, &LAYER_LISTENER, c);
    } else if (c->xdg_wm_base) {
        c->xdg_surface = xdg_wm_base_get_xdg_surface(c->xdg_wm_base, c->surface);
        xdg_surface_add_listener(c->xdg_surface, &XDG_SURFACE_LISTENER, c);
        c->xdg_toplevel = xdg_surface_get_toplevel(c->xdg_surface);
        xdg_toplevel_add_listener(c->xdg_toplevel, &XDG_TOPLEVEL_LISTENER, c);
        xdg_toplevel_set_title(c->xdg_toplevel, "Augma OSD");
        xdg_toplevel_set_fullscreen(c->xdg_toplevel, NULL);
    } else {
        AUGMA_ERR("wl", "compositor exposes neither wlr-layer-shell nor xdg-shell");
        wl_frontend_destroy(&c->base);
        return NULL;
    }

    wl_surface_commit(c->surface);
    wl_display_roundtrip(dpy);

    int wl_fd = wl_display_get_fd(dpy);
    c->wl_fd_id = augma_loop_add_fd(c->loop, wl_fd, AUGMA_IO_IN | AUGMA_IO_ERR, on_wl_fd, c);
    augma_app_set_dirty_cb(app, on_app_dirty, c);
    return &c->base;
}

static void wl_frontend_destroy(AugmaFrontend *f) {
    AugmaWlFrontend *c = (AugmaWlFrontend *)f;
    if (!c) return;
    stop_repeat(c);
    if (c->anim_timer_id > 0 && c->loop) {
        augma_loop_cancel_timer(c->loop, c->anim_timer_id);
        c->anim_timer_id = 0;
    }
    if (c->repaint_timer_id > 0 && c->loop)
        augma_loop_cancel_timer(c->loop, c->repaint_timer_id);
    if (c->wl_fd_id > 0 && c->loop) {
        augma_loop_remove_fd(c->loop, c->wl_fd_id);
        c->wl_fd_id = 0;
    }
    if (c->app) augma_app_set_dirty_cb(c->app, NULL, NULL);
    if (c->frame_cb) wl_callback_destroy(c->frame_cb);
    augma_shm_buffer_fini(&c->bufs[0]);
    augma_shm_buffer_fini(&c->bufs[1]);
    if (c->layer_surface) zwlr_layer_surface_v1_destroy(c->layer_surface);
    if (c->xdg_toplevel) xdg_toplevel_destroy(c->xdg_toplevel);
    if (c->xdg_surface) xdg_surface_destroy(c->xdg_surface);
    if (c->surface) wl_surface_destroy(c->surface);
    if (c->keyboard) wl_keyboard_destroy(c->keyboard);
    if (c->seat) wl_seat_destroy(c->seat);
    if (c->layer_shell) zwlr_layer_shell_v1_destroy(c->layer_shell);
    if (c->xdg_wm_base) xdg_wm_base_destroy(c->xdg_wm_base);
    if (c->shm) wl_shm_destroy(c->shm);
    if (c->compositor) wl_compositor_destroy(c->compositor);
    if (c->registry) wl_registry_destroy(c->registry);
    if (c->display) wl_display_disconnect(c->display);
    augma_presenter_free(c->presenter);
    free(c);
}

const AugmaFrontendOps augma_frontend_wayland = {
    .name = "wayland",
    .create = wl_frontend_create,
    .destroy = wl_frontend_destroy,
};
