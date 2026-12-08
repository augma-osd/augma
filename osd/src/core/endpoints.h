#pragma once

#include "core/config.h"

/* User-edited server list, independent of the profile defaults. */
bool augma_endpoints_load(AugmaConfig *cfg);
bool augma_endpoints_save(const AugmaConfig *cfg);
