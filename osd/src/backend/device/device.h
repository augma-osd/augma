#pragma once
#include "core/host.h"
#include "core/settings.h"

struct json_object;

typedef struct AugmaDeviceModule { const struct AugmaDeviceModuleOps *ops; } AugmaDeviceModule;

typedef struct AugmaDeviceModuleOps {
    const char *name;
    AugmaDeviceModule *(*create)(AugmaHost *h, struct json_object *cfg, AugmaError *err);
    void (*destroy)(AugmaDeviceModule *m);
    const AugmaSettingsProvider *(*settings)(AugmaDeviceModule *m);
    size_t (*badges)(AugmaDeviceModule *m, AugmaBadge *out, size_t max);
    size_t (*summary)(AugmaDeviceModule *m, char out[][64], size_t max);
    void (*poll)(AugmaDeviceModule *m);
    void (*standby)(AugmaDeviceModule *m, bool on);
} AugmaDeviceModuleOps;

typedef struct AugmaDevice AugmaDevice;

AugmaDevice *augma_device_create(AugmaHost *h, struct json_object *modules_array, AugmaError *err);
void         augma_device_destroy(AugmaDevice *d);
size_t       augma_device_module_count(AugmaDevice *d);
AugmaDeviceModule *augma_device_module_at(AugmaDevice *d, size_t i);
size_t       augma_device_badges(AugmaDevice *d, AugmaBadge *out, size_t max);
size_t       augma_device_summary(AugmaDevice *d, char out[][64], size_t max);
void         augma_device_poll(AugmaDevice *d);
void         augma_device_standby(AugmaDevice *d, bool on);
const AugmaSettingsProvider *augma_device_fallback_settings(AugmaDevice *d);

extern const AugmaDeviceModuleOps augma_devmod_mock;
#ifdef AUGMA_HAVE_PROCINFO
extern const AugmaDeviceModuleOps augma_devmod_procinfo;
#endif
#ifdef AUGMA_HAVE_PCSC
extern const AugmaDeviceModuleOps augma_devmod_pcsc;
#endif
#ifdef AUGMA_HAVE_OTA
extern const AugmaDeviceModuleOps augma_devmod_ota;
#endif
