#pragma once
#include "core/app.h"
#include "core/config.h"
#include "core/types.h"

typedef struct AugmaFrontend AugmaFrontend;

typedef struct AugmaFrontendOps {
    const char *name;
    AugmaFrontend *(*create)(AugmaApp *app, const AugmaConfig *cfg, AugmaError *err);
    void (*destroy)(AugmaFrontend *f);
} AugmaFrontendOps;

struct AugmaFrontend {
    const AugmaFrontendOps *ops;
};

#ifdef AUGMA_HAVE_WAYLAND
extern const AugmaFrontendOps augma_frontend_wayland;
#endif
