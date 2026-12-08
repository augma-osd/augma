#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    AUGMA_CLOCK_SYNCED = 0,
    AUGMA_CLOCK_ALREADY_SYNCED,
    AUGMA_CLOCK_NTP_ACTIVE,
    AUGMA_CLOCK_UNAVAILABLE,
    AUGMA_CLOCK_PERMISSION_DENIED,
    AUGMA_CLOCK_UNSUPPORTED,
} AugmaClockSyncStatus;

typedef struct AugmaSystemOps {
    const char *name;
    bool (*get_startup_standby)(void *ud, const char *state_dir, bool state_fallback);
    bool (*set_startup_standby)(void *ud, const char *state_dir, bool standby);
    AugmaClockSyncStatus (*sync_wall_clock)(void *ud, int64_t target_unix_sec);
} AugmaSystemOps;

extern const AugmaSystemOps augma_system_posix;

#ifdef AUGMA_HAVE_SYSTEMD
AugmaClockSyncStatus augma_systemd_sync_wall_clock(void *ud, int64_t target_unix_sec);
#endif
