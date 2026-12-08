#include "core/system.h"
#include "core/config.h"

static bool posix_get_startup_standby(void *ud, const char *state_dir, bool state_fallback) {
    (void)ud;
    (void)state_dir;
    return state_fallback;
}

static bool posix_set_startup_standby(void *ud, const char *state_dir, bool standby) {
    (void)ud;
    if (!state_dir || !state_dir[0]) return true;
    AugmaPersistedState st;
    augma_state_load(state_dir, &st);
    st.startup_standby = standby;
    return augma_state_save(state_dir, &st);
}

static AugmaClockSyncStatus posix_sync_wall_clock(void *ud, int64_t target_unix_sec) {
#ifdef AUGMA_HAVE_SYSTEMD
    return augma_systemd_sync_wall_clock(ud, target_unix_sec);
#else
    (void)ud;
    (void)target_unix_sec;
    return AUGMA_CLOCK_UNSUPPORTED;
#endif
}

const AugmaSystemOps augma_system_posix = {
    .name = "posix",
    .get_startup_standby = posix_get_startup_standby,
    .set_startup_standby = posix_set_startup_standby,
    .sync_wall_clock = posix_sync_wall_clock,
};
