#include "core/system.h"
#include <stdlib.h>
#include <systemd/sd-bus.h>
#include <time.h>

AugmaClockSyncStatus augma_systemd_sync_wall_clock(void *ud, int64_t target_unix_sec) {
    (void)ud;
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int ntp_active = 0;

    int r = sd_bus_open_system(&bus);
    if (r >= 0) {
        r = sd_bus_get_property_trivial(
            bus,
            "org.freedesktop.timedate1",
            "/org/freedesktop/timedate1",
            "org.freedesktop.timedate1",
            "NTP",
            &error,
            'b',
            &ntp_active);
    }

    AugmaClockSyncStatus status;
    if (r < 0) {
        status = AUGMA_CLOCK_UNAVAILABLE;
    } else if (ntp_active) {
        status = AUGMA_CLOCK_NTP_ACTIVE;
    } else {
        struct timespec ts = { .tv_sec = (time_t)target_unix_sec, .tv_nsec = 0 };
        time_t now = time(NULL);
        if (llabs((long long)(ts.tv_sec - now)) < 1) {
            status = AUGMA_CLOCK_ALREADY_SYNCED;
        } else if (clock_settime(CLOCK_REALTIME, &ts) == 0) {
            status = AUGMA_CLOCK_SYNCED;
        } else {
            status = AUGMA_CLOCK_PERMISSION_DENIED;
        }
    }

    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return status;
}
