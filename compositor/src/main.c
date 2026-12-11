#include "augma-build-config.h"
#include "config.h"
#include "server.h"

#include <errno.h>
#include <getopt.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wlr/util/log.h>

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  -c, --config PATH        Config JSON path (default: %s)\n"
            "  -s, --socket NAME        Wayland socket name (default: wayland-augma)\n"
            "  -m, --mode WxH@R|pref    Output mode (e.g. 1920x1080@60 or preferred)\n"
            "  -v, --verbose            Enable debug logging\n"
            "  -h, --help               Show this help\n",
            prog, AUGMA_DEFAULT_CONFIG);
}

static int handle_signal(int sig, void *data) {
    struct augma_server *server = data;
    wlr_log(WLR_INFO, "augma-compositor: received signal %d, shutting down", sig);
    wl_display_terminate(server->display);
    return 0;
}

static int handle_startup_timeout(void *data) {
    struct augma_server *server = data;
    if (!server->any_output_enabled) {
        wlr_log(WLR_ERROR,
                "augma-compositor: no output could be enabled within 10s; exiting");
        server->exit_code = 1;
        wl_display_terminate(server->display);
    }
    return 0;
}

static bool has_evdev_devices(void) {
    glob_t g;
    int rc = glob("/dev/input/event*", 0, NULL, &g);
    bool found = (rc == 0 && g.gl_pathc > 0);
    globfree(&g);
    return found;
}

static void set_env_if_unset(const char *name, const char *value) {
    if (!value || !value[0]) {
        return;
    }
    if (setenv(name, value, 0) != 0) {
        wlr_log(WLR_ERROR, "augma-compositor: setenv(%s) failed: %s",
                name, strerror(errno));
    }
}

int main(int argc, char *argv[]) {
    const char *config_path = NULL;
    char default_config_path[512];
    const char *cli_socket = NULL;
    const char *cli_mode = NULL;
    bool cli_verbose = false;

    static const struct option long_opts[] = {
        { "config",  required_argument, NULL, 'c' },
        { "socket",  required_argument, NULL, 's' },
        { "mode",    required_argument, NULL, 'm' },
        { "verbose", no_argument,       NULL, 'v' },
        { "help",    no_argument,       NULL, 'h' },
        { NULL,      0,                 NULL, 0   },
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "c:s:m:vh", long_opts, NULL)) != -1) {
        switch (opt) {
        case 'c':
            config_path = optarg;
            break;
        case 's':
            cli_socket = optarg;
            break;
        case 'm':
            cli_mode = optarg;
            break;
        case 'v':
            cli_verbose = true;
            break;
        case 'h':
            print_usage(argv[0]);
            return 0;
        default:
            print_usage(argv[0]);
            return 1;
        }
    }

    /* Initialize logging early so config loader warnings are visible */
    wlr_log_init(cli_verbose ? WLR_DEBUG : WLR_INFO, NULL);

    struct augma_server server;
    memset(&server, 0, sizeof(server));
    wl_list_init(&server.outputs);
    wl_list_init(&server.toplevels);
    wl_list_init(&server.keyboards);
    wl_list_init(&server.focused_surface_destroy.link);

    if (!config_path) {
        augma_comp_resolve_default_config_path(default_config_path, sizeof(default_config_path));
        config_path = default_config_path;
    }

    augma_comp_config_init_defaults(&server.cfg);
    augma_comp_config_load_file(&server.cfg, config_path);

    if (cli_socket && cli_socket[0]) {
        snprintf(server.cfg.socket, sizeof(server.cfg.socket), "%s", cli_socket);
    }
    if (cli_mode && cli_mode[0]) {
        snprintf(server.cfg.output_mode, sizeof(server.cfg.output_mode), "%s", cli_mode);
    }
    if (cli_verbose) {
        server.cfg.verbose = true;
        wlr_log_init(WLR_DEBUG, NULL);
    }

    wlr_log(WLR_INFO, "augma-compositor %s starting (wlroots %d.%d.%d, renderer=%s, mode=%s, socket=%s)",
            AUGMA_VERSION, WLR_VERSION_MAJOR, WLR_VERSION_MINOR, WLR_VERSION_MICRO,
            server.cfg.renderer, server.cfg.output_mode, server.cfg.socket);

    /* User-provided environment variables always take precedence (overwrite=0).
     * Note: in wlroots 0.15.1, WLR_LIBINPUT_NO_DEVICES=1 short-circuits the
     * initial libinput_dispatch() during backend_start, delaying DEVICE_ADDED
     * until the first keypress. Only set it when no /dev/input/event* exists. */
    set_env_if_unset("WLR_RENDERER", server.cfg.renderer);
    set_env_if_unset("WLR_DRM_DEVICES", server.cfg.drm_devices);
#if WLR_VERSION_MINOR >= 18
    set_env_if_unset("WLR_LIBINPUT_NO_DEVICES", "1");
#else
    if (!has_evdev_devices()) {
        set_env_if_unset("WLR_LIBINPUT_NO_DEVICES", "1");
    }
#endif
    set_env_if_unset("LIBSEAT_BACKEND", server.cfg.libseat_backend);

    signal(SIGPIPE, SIG_IGN);

    server.display = wl_display_create();
    if (!server.display) {
        wlr_log(WLR_ERROR, "augma-compositor: wl_display_create failed");
        return 1;
    }
    server.event_loop = wl_display_get_event_loop(server.display);

#if WLR_VERSION_MINOR >= 18
    server.backend = wlr_backend_autocreate(server.event_loop, NULL);
#else
    server.backend = wlr_backend_autocreate(server.display);
#endif
    if (!server.backend) {
        wlr_log(WLR_ERROR, "augma-compositor: wlr_backend_autocreate failed");
        wl_display_destroy(server.display);
        return 1;
    }

    server.renderer = wlr_renderer_autocreate(server.backend);
    if (!server.renderer) {
        wlr_log(WLR_ERROR, "augma-compositor: wlr_renderer_autocreate failed");
        wlr_backend_destroy(server.backend);
        wl_display_destroy(server.display);
        return 1;
    }
    wlr_renderer_init_wl_display(server.renderer, server.display);

    server.allocator = wlr_allocator_autocreate(server.backend, server.renderer);
    if (!server.allocator) {
        wlr_log(WLR_ERROR, "augma-compositor: wlr_allocator_autocreate failed");
        wlr_renderer_destroy(server.renderer);
        wlr_backend_destroy(server.backend);
        wl_display_destroy(server.display);
        return 1;
    }

#if WLR_VERSION_MINOR >= 18
    server.compositor = wlr_compositor_create(server.display, 5, server.renderer);
    augma_wlr_create_subcompositor(server.display);
    wlr_data_device_manager_create(server.display);

    server.output_layout = wlr_output_layout_create(server.display);
    server.xdg_shell = augma_wlr_xdg_shell_create(server.display);
    server.layer_shell = wlr_layer_shell_v1_create(server.display, 4);
#else
    server.compositor = wlr_compositor_create(server.display, server.renderer);
    augma_wlr_create_subcompositor(server.display);
    wlr_data_device_manager_create(server.display);

    server.output_layout = wlr_output_layout_create();
    server.xdg_shell = augma_wlr_xdg_shell_create(server.display);
    server.layer_shell = wlr_layer_shell_v1_create(server.display);
#endif
    server.seat = wlr_seat_create(server.display, "seat0");

    if (!server.compositor || !server.output_layout || !server.xdg_shell ||
        !server.layer_shell || !server.seat) {
        wlr_log(WLR_ERROR, "augma-compositor: failed to initialize Wayland globals");
        wlr_backend_destroy(server.backend);
        wlr_allocator_destroy(server.allocator);
        wlr_renderer_destroy(server.renderer);
        if (server.output_layout) {
            wlr_output_layout_destroy(server.output_layout);
        }
        wl_display_destroy(server.display);
        return 1;
    }

    augma_output_init(&server);
    augma_layers_init(&server);
    augma_xdg_init(&server);
    augma_input_init(&server);

    const char *socket = NULL;
    if (server.cfg.socket[0]) {
        if (wl_display_add_socket(server.display, server.cfg.socket) != 0) {
            wlr_log(WLR_ERROR, "augma-compositor: failed to bind Wayland socket '%s': %s",
                    server.cfg.socket, strerror(errno));
            server.exit_code = 1;
            goto cleanup;
        }
        socket = server.cfg.socket;
    } else {
        socket = wl_display_add_socket_auto(server.display);
        if (!socket) {
            wlr_log(WLR_ERROR, "augma-compositor: failed to bind auto Wayland socket");
            server.exit_code = 1;
            goto cleanup;
        }
    }
    setenv("WAYLAND_DISPLAY", socket, 1);

    server.sigint_src = wl_event_loop_add_signal(server.event_loop, SIGINT,
                                                 handle_signal, &server);
    server.sigterm_src = wl_event_loop_add_signal(server.event_loop, SIGTERM,
                                                  handle_signal, &server);
    server.startup_timer = wl_event_loop_add_timer(server.event_loop,
                                                   handle_startup_timeout, &server);
    if (server.startup_timer) {
        wl_event_source_timer_update(server.startup_timer, 10000);
    }

    if (!wlr_backend_start(server.backend)) {
        wlr_log(WLR_ERROR, "augma-compositor: wlr_backend_start failed");
        server.exit_code = 1;
        goto cleanup;
    }

    wlr_log(WLR_INFO, "augma-compositor: running on WAYLAND_DISPLAY=%s", socket);
    wl_display_run(server.display);

cleanup:
    if (server.sigint_src) {
        wl_event_source_remove(server.sigint_src);
    }
    if (server.sigterm_src) {
        wl_event_source_remove(server.sigterm_src);
    }
    if (server.startup_timer) {
        wl_event_source_remove(server.startup_timer);
    }

    wl_display_destroy_clients(server.display);

    /* Commit one final all-transparent frame on every enabled output so no
     * stale OSD pixels remain over underlying live video after exit. */
    augma_output_clear_all_transparent(&server);

    if (server.focused_surface) {
        wl_list_remove(&server.focused_surface_destroy.link);
        server.focused_surface = NULL;
    }
    wl_list_remove(&server.new_output.link);
    wl_list_remove(&server.new_input.link);
#if WLR_VERSION_MINOR >= 18
    wl_list_remove(&server.new_xdg_toplevel.link);
    wl_list_remove(&server.new_xdg_popup.link);
#else
    wl_list_remove(&server.new_xdg_surface.link);
#endif
    wl_list_remove(&server.new_layer_surface.link);

    wlr_backend_destroy(server.backend);
    wlr_allocator_destroy(server.allocator);
    wlr_renderer_destroy(server.renderer);
    wlr_output_layout_destroy(server.output_layout);
    wl_display_destroy(server.display);

    return server.exit_code;
}
