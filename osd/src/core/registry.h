#pragma once
#include "backend/device/device.h"
#include "backend/player/player.h"
#include "backend/tv/tv.h"
#include "core/system.h"

const AugmaTvBackendOps     *augma_find_tv_backend(const char *name);
const AugmaPlayerBackendOps *augma_find_player_backend(const char *name);
const AugmaDeviceModuleOps  *augma_find_device_module(const char *name);
const AugmaSystemOps        *augma_find_system_ops(const char *name);
