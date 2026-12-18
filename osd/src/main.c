#include "augma-build-config.h"
#include "core/app.h"
#include "core/config.h"
#include "core/log.h"
#include "core/loop.h"
#include "frontend/frontend.h"
#include "preview/preview.h"
#include <signal.h>
#include <libintl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [--config PATH] [--render-preview DIR] [--preview-time ISO8601] [--mirakurun URL] [--verbose]\n",
        prog);
}

static const AugmaFrontendOps *const FRONTENDS[] = {
#ifdef AUGMA_HAVE_WAYLAND
    &augma_frontend_wayland,
#endif
    NULL,
};

static const AugmaFrontendOps *find_frontend(const char *name) {
    if (!name || !name[0]) return FRONTENDS[0];
    for (size_t i = 0; FRONTENDS[i]; i++) {
        if (strcmp(FRONTENDS[i]->name, name) == 0) return FRONTENDS[i];
    }
    return NULL;
}

static void on_term_signal(void *ud) {
    AugmaLoop *loop = ud;
    AUGMA_INFO("main", "received termination signal, shutting down");
    augma_loop_quit(loop);
}

int main(int argc, char **argv) {
    const char *config_path = NULL;
    const char *preview_dir = NULL;
    const char *preview_time = NULL;
    const char *mirakurun_url = NULL;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--render-preview") == 0 && i + 1 < argc) {
            preview_dir = argv[++i];
        } else if (strcmp(argv[i], "--preview-time") == 0 && i + 1 < argc) {
            preview_time = argv[++i];
        } else if (strcmp(argv[i], "--mirakurun") == 0 && i + 1 < argc) {
            mirakurun_url = argv[++i];
        } else if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    augma_log_set_verbose(verbose);
    signal(SIGPIPE, SIG_IGN);
    const char *all_locale = getenv("LC_ALL");
    if (all_locale && all_locale[0]) {
        char *saved_locale = strdup(all_locale);
        const char *categories[] = { "LC_CTYPE", "LC_NUMERIC", "LC_TIME", "LC_COLLATE", "LC_MONETARY" };
        for (size_t i = 0; i < sizeof(categories) / sizeof(categories[0]); i++)
            setenv(categories[i], saved_locale, 1);
        unsetenv("LC_ALL");
        free(saved_locale);
    }
    setenv("LC_MESSAGES", "ja_JP.UTF-8", 1);
    setenv("LANGUAGE", "ja", 1);
    setlocale(LC_MESSAGES, "ja_JP.UTF-8");
    bindtextdomain("augma", preview_dir ? AUGMA_BUILD_LOCALEDIR : AUGMA_LOCALEDIR);
    bind_textdomain_codeset("augma", "UTF-8");

    AugmaConfig cfg;
    if (preview_dir) {
        augma_config_load(&cfg, config_path, config_path ? NULL : "preview");
        if (!preview_time && !mirakurun_url) preview_time = "2026-12-01T20:36:00+09:00";
        int rc = augma_render_preview(&cfg, preview_dir, preview_time, mirakurun_url);
        augma_config_free(&cfg);
        return rc;
    }

    const AugmaFrontendOps *fops = find_frontend(NULL);
    if (!fops) {
        fprintf(stderr, "augma-osd was built without an interactive frontend (use --render-preview DIR)\n");
        return 1;
    }

    char resolved_cfg[512];
    if (!config_path) {
        augma_resolve_default_config_path(resolved_cfg, sizeof(resolved_cfg));
        config_path = resolved_cfg;
    }
    augma_config_load(&cfg, config_path, NULL);
    AugmaApp *app = augma_app_new(&cfg, false);
    if (!app) {
        AUGMA_ERR("main", "failed to initialize augma-osd app");
        augma_config_free(&cfg);
        return 1;
    }

    AugmaLoop *loop = augma_app_loop(app);
    augma_loop_on_signal(loop, SIGINT, on_term_signal, loop);
    augma_loop_on_signal(loop, SIGTERM, on_term_signal, loop);

    AugmaError err = {0};
    AugmaFrontend *fe = fops->create(app, &cfg, &err);
    if (!fe) {
        AUGMA_ERR("main", "failed to start '%s' frontend", fops->name);
        augma_app_free(app);
        augma_config_free(&cfg);
        return 1;
    }

    augma_app_start(app);
    int rc = augma_loop_run(loop);

    fe->ops->destroy(fe);
    augma_app_free(app);
    augma_config_free(&cfg);
    return rc;
}
