#pragma once
#include "core/settings.h"
#include "core/system.h"
#include "plugin/overlay.h"

typedef struct AugmaClockService AugmaClockService;

AugmaClockService *augma_clock_service_new(const char *state_dir, const AugmaSystemOps *sys);
void augma_clock_service_release(void *service);
const AugmaStreamTap *augma_clock_service_tap(AugmaClockService *service);
void augma_clock_service_sample(AugmaClockService *service, int64_t unix_seconds);
const AugmaSettingsProvider *augma_clock_service_settings(AugmaClockService *service);
