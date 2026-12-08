/* Lightweight wlr-layer-shell ARGB8888 test client for augma-compositor acceptance testing.
 * Maps a full-screen overlay surface that is transparent everywhere except a translucent
 * bottom banner rectangle, requests exclusive keyboard focus, and prints raw evdev keycodes.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

struct test_client {
    struct wl_display *display;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct wl_keyboard *keyboard;
    struct zwlr_layer_shell_v1 *layer_shell;

    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct wl_buffer *buffer;
    uint32_t *pixels;
    size_t shm_size;
    int width;
    int height;
    bool configured;
    bool running;
};

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static int create_shm_file(size_t size) {
    char name[64];
    snprintf(name, sizeof(name), "/augma-test-layer-%d", (int)getpid());
    int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        return -1;
    }
    shm_unlink(name);
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void draw_banner(struct test_client *c, uint32_t banner_color) {
    if (!c->pixels || c->width <= 0 || c->height <= 0) {
        return;
    }
    /* Transparent everywhere (0x00000000 premultiplied) */
    memset(c->pixels, 0, c->shm_size);

    /* Translucent bottom banner strip (bottom 18% of output, 6% side margins) */
    int x0 = c->width * 6 / 100;
    int x1 = c->width - x0;
    int y0 = c->height * 78 / 100;
    int y1 = c->height * 94 / 100;

    for (int y = y0; y < y1; y++) {
        uint32_t *row = c->pixels + (size_t)y * (size_t)c->width;
        for (int x = x0; x < x1; x++) {
            /* Cyan 2px border around translucent dark glass interior */
            if (x < x0 + 2 || x >= x1 - 2 || y < y0 + 2 || y >= y1 - 2) {
                row[x] = 0xff38bdf8u;
            } else {
                row[x] = banner_color;
            }
        }
    }

    wl_surface_attach(c->surface, c->buffer, 0, 0);
    wl_surface_damage_buffer(c->surface, x0, y0, x1 - x0, y1 - y0);
    wl_surface_commit(c->surface);
}

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t fmt, int fd, uint32_t sz) {
    (void)data; (void)kb; (void)fmt; (void)sz;
    close(fd);
}
static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *s, struct wl_array *keys) {
    (void)data; (void)kb; (void)serial; (void)s; (void)keys;
    fprintf(stdout, "augma-test-layer: keyboard enter\n");
    fflush(stdout);
}
static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *s) {
    (void)data; (void)kb; (void)serial; (void)s;
}
static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
    struct test_client *c = data;
    (void)kb; (void)serial;
    fprintf(stdout, "augma-test-layer: key evdev=%u state=%u time=%u\n", key, state, time);
    fflush(stdout);
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        /* Toggle translucent tint on keypress to exercise partial banner damage */
        static bool alt = false;
        alt = !alt;
        /* Premultiplied ARGB8888: ~88% alpha dark blue vs ~88% amber-tinted dark */
        draw_banner(c, alt ? 0xe0182438u : 0xe00a101cu);
    }
}
static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
    (void)data; (void)kb; (void)serial; (void)dep; (void)lat; (void)lock; (void)grp;
}
static void kb_repeat(void *data, struct wl_keyboard *kb, int32_t rate, int32_t delay) {
    (void)data; (void)kb; (void)rate; (void)delay;
}

static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat,
};

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
    struct test_client *c = data;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !c->keyboard) {
        c->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(c->keyboard, &kb_listener, c);
    }
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {
    (void)data; (void)seat; (void)name;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name,
};

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t width, uint32_t height) {
    struct test_client *c = data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);

    int w = width > 0 ? (int)width : 1920;
    int h = height > 0 ? (int)height : 1080;
    if (c->buffer && c->width == w && c->height == h) {
        return;
    }

    if (c->buffer) {
        wl_buffer_destroy(c->buffer);
        munmap(c->pixels, c->shm_size);
        c->buffer = NULL;
        c->pixels = NULL;
    }

    int stride = w * 4;
    size_t size = (size_t)stride * (size_t)h;
    int fd = create_shm_file(size);
    if (fd < 0) {
        fprintf(stderr, "augma-test-layer: shm_open failed: %s\n", strerror(errno));
        c->running = false;
        return;
    }

    c->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (c->pixels == MAP_FAILED) {
        close(fd);
        c->pixels = NULL;
        c->running = false;
        return;
    }
    c->shm_size = size;
    c->width = w;
    c->height = h;

    struct wl_shm_pool *pool = wl_shm_create_pool(c->shm, fd, (int32_t)size);
    c->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    c->configured = true;
    fprintf(stdout, "augma-test-layer: configured %dx%d ARGB8888\n", w, h);
    fflush(stdout);
    draw_banner(c, 0xe00a101cu);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
    struct test_client *c = data;
    (void)ls;
    c->running = false;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed,
};

static void registry_global(void *data, struct wl_registry *reg, uint32_t id,
                            const char *iface, uint32_t version) {
    struct test_client *c = data;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        c->compositor = wl_registry_bind(reg, id, &wl_compositor_interface, 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        c->shm = wl_registry_bind(reg, id, &wl_shm_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        uint32_t v = version < 5 ? version : 5;
        c->seat = wl_registry_bind(reg, id, &wl_seat_interface, v);
        wl_seat_add_listener(c->seat, &seat_listener, c);
    } else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
        uint32_t v = version < 4 ? version : 4;
        c->layer_shell = wl_registry_bind(reg, id, &zwlr_layer_shell_v1_interface, v);
    }
}
static void registry_remove(void *data, struct wl_registry *reg, uint32_t id) {
    (void)data; (void)reg; (void)id;
}
static const struct wl_registry_listener reg_listener = {
    .global = registry_global,
    .global_remove = registry_remove,
};

int main(void) {
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    struct test_client c;
    memset(&c, 0, sizeof(c));
    c.running = true;

    c.display = wl_display_connect(NULL);
    if (!c.display) {
        fprintf(stderr, "augma-test-layer: failed to connect to Wayland display\n");
        return 1;
    }

    struct wl_registry *reg = wl_display_get_registry(c.display);
    wl_registry_add_listener(reg, &reg_listener, &c);
    wl_display_roundtrip(c.display);

    if (!c.compositor || !c.shm || !c.layer_shell) {
        fprintf(stderr, "augma-test-layer: missing required globals (compositor/shm/layer_shell)\n");
        wl_display_disconnect(c.display);
        return 1;
    }

    c.surface = wl_compositor_create_surface(c.compositor);
    c.layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        c.layer_shell, c.surface, NULL,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "augma-test");
    zwlr_layer_surface_v1_set_anchor(
        c.layer_surface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(c.layer_surface, -1);
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        c.layer_surface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    zwlr_layer_surface_v1_add_listener(c.layer_surface, &layer_listener, &c);
    wl_surface_commit(c.surface);

    while (c.running && !g_stop) {
        if (wl_display_dispatch(c.display) < 0) {
            break;
        }
    }

    if (c.buffer) {
        wl_buffer_destroy(c.buffer);
        munmap(c.pixels, c.shm_size);
    }
    if (c.layer_surface) {
        zwlr_layer_surface_v1_destroy(c.layer_surface);
    }
    if (c.surface) {
        wl_surface_destroy(c.surface);
    }
    if (c.keyboard) {
        wl_keyboard_destroy(c.keyboard);
    }
    if (c.seat) {
        wl_seat_destroy(c.seat);
    }
    wl_registry_destroy(reg);
    wl_display_disconnect(c.display);
    return 0;
}
