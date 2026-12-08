#ifndef AUGMA_WLR_COMPAT_H
#define AUGMA_WLR_COMPAT_H

#include <stdbool.h>
#include <stdint.h>

#include <wayland-server-core.h>
#include <wlr/version.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>

#if WLR_VERSION_MAJOR != 0 || (WLR_VERSION_MINOR != 15 && WLR_VERSION_MINOR != 16 && WLR_VERSION_MINOR != 18)
#error "augma-compositor supports wlroots 0.15, 0.16, and 0.18"
#endif

#if WLR_VERSION_MINOR >= 16
#include <wlr/types/wlr_subcompositor.h>
typedef struct wlr_keyboard_key_event augma_wlr_key_event;
#else
typedef struct wlr_event_keyboard_key augma_wlr_key_event;
#endif

static inline struct wlr_xdg_shell *
augma_wlr_xdg_shell_create(struct wl_display *display) {
#if WLR_VERSION_MINOR >= 18
    return wlr_xdg_shell_create(display, 3);
#elif WLR_VERSION_MINOR >= 16
    return wlr_xdg_shell_create(display, 2);
#else
    return wlr_xdg_shell_create(display);
#endif
}

static inline void
augma_wlr_create_subcompositor(struct wl_display *display) {
#if WLR_VERSION_MINOR >= 16
    wlr_subcompositor_create(display);
#else
    (void)display;
#endif
}

static inline void
augma_wlr_xdg_toplevel_set_fullscreen(struct wlr_xdg_surface *xdg_surface, bool fullscreen) {
#if WLR_VERSION_MINOR >= 16
    wlr_xdg_toplevel_set_fullscreen(xdg_surface->toplevel, fullscreen);
#else
    wlr_xdg_toplevel_set_fullscreen(xdg_surface, fullscreen);
#endif
}

static inline void
augma_wlr_xdg_toplevel_set_size(struct wlr_xdg_surface *xdg_surface, int32_t width, int32_t height) {
#if WLR_VERSION_MINOR >= 16
    wlr_xdg_toplevel_set_size(xdg_surface->toplevel, width, height);
#else
    wlr_xdg_toplevel_set_size(xdg_surface, (uint32_t)width, (uint32_t)height);
#endif
}

static inline void
augma_wlr_xdg_toplevel_set_activated(struct wlr_xdg_surface *xdg_surface, bool activated) {
#if WLR_VERSION_MINOR >= 16
    wlr_xdg_toplevel_set_activated(xdg_surface->toplevel, activated);
#else
    wlr_xdg_toplevel_set_activated(xdg_surface, activated);
#endif
}

static inline struct wlr_keyboard *
augma_wlr_keyboard_from_device(struct wlr_input_device *device) {
#if WLR_VERSION_MINOR >= 16
    return wlr_keyboard_from_input_device(device);
#else
    return device->keyboard;
#endif
}

static inline void
augma_wlr_seat_set_keyboard(struct wlr_seat *seat, struct wlr_input_device *device) {
#if WLR_VERSION_MINOR >= 16
    wlr_seat_set_keyboard(seat, wlr_keyboard_from_input_device(device));
#else
    wlr_seat_set_keyboard(seat, device);
#endif
}

#endif /* AUGMA_WLR_COMPAT_H */
