#include "core/registry.h"
#include <string.h>

/* Forward declarations for platform-registered backends via X-macros. */
#define AUGMA_REGISTER_PLAYER(sym) extern const AugmaPlayerBackendOps sym;
#define AUGMA_REGISTER_DEVICE_MODULE(sym) extern const AugmaDeviceModuleOps sym;
#define AUGMA_REGISTER_SYSTEM(sym) extern const AugmaSystemOps sym;
#include "augma_platforms.inc"
#undef AUGMA_REGISTER_PLAYER
#undef AUGMA_REGISTER_DEVICE_MODULE
#undef AUGMA_REGISTER_SYSTEM

static const AugmaTvBackendOps *const TV_BACKENDS[] = {
#ifdef AUGMA_HAVE_CURL
    &augma_tv_mirakurun,
#endif
#ifdef AUGMA_HAVE_MOCK
    &augma_tv_mock,
#endif
    NULL,
};

static const AugmaPlayerBackendOps *const PLAYER_BACKENDS[] = {
#ifdef AUGMA_HAVE_EXEC_PLAYER
    &augma_player_exec,
#endif
    &augma_player_noop,
#define AUGMA_REGISTER_PLAYER(sym) &sym,
#define AUGMA_REGISTER_DEVICE_MODULE(sym)
#define AUGMA_REGISTER_SYSTEM(sym)
#include "augma_platforms.inc"
#undef AUGMA_REGISTER_PLAYER
#undef AUGMA_REGISTER_DEVICE_MODULE
#undef AUGMA_REGISTER_SYSTEM
    NULL,
};

static const AugmaDeviceModuleOps *const DEVICE_MODULES[] = {
#ifdef AUGMA_HAVE_PCSC
    &augma_devmod_pcsc,
#endif
#ifdef AUGMA_HAVE_PROCINFO
    &augma_devmod_procinfo,
#endif
#ifdef AUGMA_HAVE_OTA
    &augma_devmod_ota,
#endif
#ifdef AUGMA_HAVE_MOCK
    &augma_devmod_mock,
#endif
#define AUGMA_REGISTER_PLAYER(sym)
#define AUGMA_REGISTER_DEVICE_MODULE(sym) &sym,
#define AUGMA_REGISTER_SYSTEM(sym)
#include "augma_platforms.inc"
#undef AUGMA_REGISTER_PLAYER
#undef AUGMA_REGISTER_DEVICE_MODULE
#undef AUGMA_REGISTER_SYSTEM
    NULL,
};

static const AugmaSystemOps *const SYSTEM_BACKENDS[] = {
    &augma_system_posix,
#define AUGMA_REGISTER_PLAYER(sym)
#define AUGMA_REGISTER_DEVICE_MODULE(sym)
#define AUGMA_REGISTER_SYSTEM(sym) &sym,
#include "augma_platforms.inc"
#undef AUGMA_REGISTER_PLAYER
#undef AUGMA_REGISTER_DEVICE_MODULE
#undef AUGMA_REGISTER_SYSTEM
    NULL,
};

const AugmaTvBackendOps *augma_find_tv_backend(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; TV_BACKENDS[i]; i++) {
        if (strcmp(TV_BACKENDS[i]->name, name) == 0) return TV_BACKENDS[i];
    }
    return NULL;
}

const AugmaPlayerBackendOps *augma_find_player_backend(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; PLAYER_BACKENDS[i]; i++) {
        if (strcmp(PLAYER_BACKENDS[i]->name, name) == 0) return PLAYER_BACKENDS[i];
    }
    return NULL;
}

const AugmaDeviceModuleOps *augma_find_device_module(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; DEVICE_MODULES[i]; i++) {
        if (strcmp(DEVICE_MODULES[i]->name, name) == 0) return DEVICE_MODULES[i];
    }
    return NULL;
}

const AugmaSystemOps *augma_find_system_ops(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; SYSTEM_BACKENDS[i]; i++) {
        if (strcmp(SYSTEM_BACKENDS[i]->name, name) == 0) return SYSTEM_BACKENDS[i];
    }
    return NULL;
}
