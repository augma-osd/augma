#include "core/system.h"
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static bool xcode6_get_startup_standby(void *ud, const char *state_dir, bool state_fallback) {
    (void)ud;
    (void)state_dir;
    (void)state_fallback;
    bool standby = true;
    FILE *f = popen("fw_printenv -n augma_startup_mode", "r");
    char mode[16] = {0};
    if (f) {
        if (fgets(mode, sizeof(mode), f)) {
            standby = strncmp(mode, "normal", 6) != 0;
        }
        pclose(f);
    }
    return standby;
}

static bool xcode6_set_startup_standby(void *ud, const char *state_dir, bool standby) {
    (void)ud;
    (void)state_dir;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        execlp("fw_setenv", "fw_setenv", "augma_startup_mode",
               standby ? "standby" : "normal", (char *)NULL);
        _exit(127);
    }
    int status = 0;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static AugmaClockSyncStatus xcode6_sync_wall_clock(void *ud, int64_t target_unix_sec) {
    return augma_system_posix.sync_wall_clock(ud, target_unix_sec);
}

const AugmaSystemOps augma_system_xcode6 = {
    .name = "xcode6",
    .get_startup_standby = xcode6_get_startup_standby,
    .set_startup_standby = xcode6_set_startup_standby,
    .sync_wall_clock = xcode6_sync_wall_clock,
};
