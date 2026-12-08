#include "server.h"

#include <stdlib.h>
#include <xkbcommon/xkbcommon.h>
#include <wlr/util/log.h>

static void focused_surface_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_server *server =
        wl_container_of(listener, server, focused_surface_destroy);
    wl_list_remove(&server->focused_surface_destroy.link);
    wl_list_init(&server->focused_surface_destroy.link);
    server->focused_surface = NULL;
    augma_focus_update(server);
}

static struct wlr_surface *find_layer_focus_target(
    struct augma_server *server,
    enum zwlr_layer_surface_v1_keyboard_interactivity want_interactivity) {
    static const enum zwlr_layer_shell_v1_layer order[2] = {
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
        ZWLR_LAYER_SHELL_V1_LAYER_TOP,
    };

    for (int i = 0; i < 2; i++) {
        enum zwlr_layer_shell_v1_layer layer = order[i];
        struct augma_output *output;
        wl_list_for_each(output, &server->outputs, link) {
            if (!output->enabled_ok) {
                continue;
            }
            struct augma_layer_surface *ls;
            wl_list_for_each(ls, &output->layers[layer], link) {
                if (!ls->mapped) {
                    continue;
                }
                if (ls->layer_surface->current.keyboard_interactive == want_interactivity) {
                    return ls->layer_surface->surface;
                }
            }
        }
    }
    return NULL;
}

void augma_focus_update(struct augma_server *server) {
    /* Priority (§4.3):
     * 1. Topmost mapped layer surface on OVERLAY then TOP with EXCLUSIVE interactivity
     * 2. Topmost mapped layer surface on OVERLAY then TOP with ON_DEMAND interactivity
     * 3. Most recently mapped xdg toplevel
     * 4. None */
    struct wlr_surface *target = find_layer_focus_target(
        server, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    if (!target) {
        target = find_layer_focus_target(
            server, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
    }
    if (!target) {
        struct augma_toplevel *tl;
        wl_list_for_each(tl, &server->toplevels, link) {
            if (tl->mapped) {
                target = tl->xdg_surface->surface;
                break;
            }
        }
    }

    /* Update activation state on xdg toplevels */
    struct augma_toplevel *tl;
    wl_list_for_each(tl, &server->toplevels, link) {
        if (tl->mapped) {
            augma_wlr_xdg_toplevel_set_activated(
                tl->xdg_surface, tl->xdg_surface->surface == target);
        }
    }

    if (target == server->focused_surface &&
        server->seat->keyboard_state.focused_surface == target) {
        return;
    }

    if (server->focused_surface) {
        wl_list_remove(&server->focused_surface_destroy.link);
        wl_list_init(&server->focused_surface_destroy.link);
        server->focused_surface = NULL;
    }

    if (target) {
        server->focused_surface = target;
        server->focused_surface_destroy.notify = focused_surface_handle_destroy;
        wl_signal_add(&target->events.destroy, &server->focused_surface_destroy);

        struct wlr_keyboard *kb = wlr_seat_get_keyboard(server->seat);
        if (kb) {
            wlr_seat_keyboard_notify_enter(server->seat, target,
                                           kb->keycodes, kb->num_keycodes,
                                           &kb->modifiers);
        } else {
            wlr_seat_keyboard_notify_enter(server->seat, target, NULL, 0, NULL);
        }
    } else {
        wlr_seat_keyboard_clear_focus(server->seat);
    }
}

static bool handle_dev_binding(struct augma_keyboard *kb,
                               const augma_wlr_key_event *event) {
    if (!kb->server->cfg.dev_bindings ||
        event->state != WL_KEYBOARD_KEY_STATE_PRESSED) {
        return false;
    }

    uint32_t mods = wlr_keyboard_get_modifiers(kb->wlr_keyboard);
    if ((mods & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT)) !=
        (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT)) {
        return false;
    }

    if (!kb->wlr_keyboard->xkb_state) {
        return false;
    }

    xkb_keycode_t keycode = event->keycode + 8;
    const xkb_keysym_t *syms = NULL;
    int nsyms = xkb_state_key_get_syms(kb->wlr_keyboard->xkb_state, keycode, &syms);
    for (int i = 0; i < nsyms; i++) {
        if (syms[i] == XKB_KEY_BackSpace || syms[i] == XKB_KEY_Terminate_Server) {
            wlr_log(WLR_INFO, "dev_bindings: Ctrl+Alt+BackSpace terminating compositor");
            wl_display_terminate(kb->server->display);
            return true;
        }
    }
    return false;
}

static void keyboard_handle_key(struct wl_listener *listener, void *data) {
    struct augma_keyboard *kb = wl_container_of(listener, kb, key);
    augma_wlr_key_event *event = data;

    if (handle_dev_binding(kb, event)) {
        return;
    }

    /* Pass raw evdev keycode straight through to the focused Wayland client
     * without translation so high IR keycodes (KEY_EPG=365, KEY_CHANNELUP=402,
     * KEY_INFO=358, etc.) arrive intact at augma-osd. */
    augma_wlr_seat_set_keyboard(kb->server->seat, kb->device);
    wlr_seat_keyboard_notify_key(kb->server->seat, event->time_msec,
                                 event->keycode, event->state);
}

static void keyboard_handle_modifiers(struct wl_listener *listener, void *data) {
    struct augma_keyboard *kb = wl_container_of(listener, kb, modifiers);
    augma_wlr_seat_set_keyboard(kb->server->seat, kb->device);
    wlr_seat_keyboard_notify_modifiers(kb->server->seat,
                                       &kb->wlr_keyboard->modifiers);
}

static void update_seat_capabilities(struct augma_server *server) {
    uint32_t caps = 0;
    if (!wl_list_empty(&server->keyboards)) {
        caps |= WL_SEAT_CAPABILITY_KEYBOARD;
    }
    /* No pointer/touch capabilities in v1 */
    wlr_seat_set_capabilities(server->seat, caps);
}

static void keyboard_handle_destroy(struct wl_listener *listener, void *data) {
    struct augma_keyboard *kb = wl_container_of(listener, kb, destroy);
    struct augma_server *server = kb->server;

    wl_list_remove(&kb->modifiers.link);
    wl_list_remove(&kb->key.link);
    wl_list_remove(&kb->destroy.link);
    wl_list_remove(&kb->link);
    free(kb);

    update_seat_capabilities(server);
}

static void server_handle_new_input(struct wl_listener *listener, void *data) {
    struct augma_server *server = wl_container_of(listener, server, new_input);
    struct wlr_input_device *device = data;

    if (device->type != WLR_INPUT_DEVICE_KEYBOARD) {
        wlr_log(WLR_DEBUG, "input: ignoring non-keyboard device '%s' (type=%d)",
                device->name ? device->name : "unknown", device->type);
        return;
    }

    struct wlr_keyboard *wlr_kb = augma_wlr_keyboard_from_device(device);
    if (!wlr_kb) {
        return;
    }

    struct augma_keyboard *kb = calloc(1, sizeof(*kb));
    if (!kb) {
        return;
    }
    kb->server = server;
    kb->device = device;
    kb->wlr_keyboard = wlr_kb;

    struct xkb_rule_names rules = {
        .rules = server->cfg.xkb.rules[0] ? server->cfg.xkb.rules : NULL,
        .model = server->cfg.xkb.model[0] ? server->cfg.xkb.model : NULL,
        .layout = server->cfg.xkb.layout[0] ? server->cfg.xkb.layout : "us",
        .variant = server->cfg.xkb.variant[0] ? server->cfg.xkb.variant : NULL,
        .options = server->cfg.xkb.options[0] ? server->cfg.xkb.options : NULL,
    };

    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (ctx) {
        struct xkb_keymap *keymap =
            xkb_keymap_new_from_names(ctx, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
        if (!keymap) {
            wlr_log(WLR_ERROR, "input: failed to compile xkb keymap (layout='%s'); falling back",
                    rules.layout ? rules.layout : "");
            keymap = xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
        }
        if (keymap) {
            wlr_keyboard_set_keymap(wlr_kb, keymap);
            xkb_keymap_unref(keymap);
        }
        xkb_context_unref(ctx);
    }

    wlr_keyboard_set_repeat_info(wlr_kb, server->cfg.repeat_rate,
                                 server->cfg.repeat_delay);

    kb->modifiers.notify = keyboard_handle_modifiers;
    wl_signal_add(&wlr_kb->events.modifiers, &kb->modifiers);

    kb->key.notify = keyboard_handle_key;
    wl_signal_add(&wlr_kb->events.key, &kb->key);

    kb->destroy.notify = keyboard_handle_destroy;
    wl_signal_add(&device->events.destroy, &kb->destroy);

    wl_list_insert(&server->keyboards, &kb->link);
    augma_wlr_seat_set_keyboard(server->seat, device);
    update_seat_capabilities(server);
    augma_focus_update(server);

    wlr_log(WLR_INFO, "input: attached keyboard '%s'",
            device->name ? device->name : "unknown");
}

void augma_input_init(struct augma_server *server) {
    server->new_input.notify = server_handle_new_input;
    wl_signal_add(&server->backend->events.new_input, &server->new_input);
}
