#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/errors.h"
#include "util/json_util.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[2];
    AugmaSettingOption options[3];
    char mode_path[256];
    char short_path[256];
    int mode_fd, short_fd, mode_watch, short_watch;
    int mode, short_state;
} Antenna;

extern const AugmaDeviceModuleOps augma_devmod_xcode6_antenna;

static int read_value(int fd) {
    char text[16];
    ssize_t n = pread(fd, text, sizeof(text) - 1, 0);
    if (n <= 0) return -1;
    text[n] = 0;
    int value;
    return sscanf(text, "%d", &value) == 1 ? value : -1;
}

static void update_mode(Antenna *a) {
    int value = read_value(a->mode_fd);
    if (value != a->mode) {
        a->mode = value;
        a->host->emit(a->host, AUGMA_EV_STATUS_CHANGED, NULL);
    }
}

static void update_short(Antenna *a) {
    int value = read_value(a->short_fd);
    if (value == a->short_state) return;
    a->short_state = value;
    if (value == 1) {
        AugmaError err;
        augma_error_info(&err, "ANTENNA_SHORT", _("device.antenna.short_detected"),
                         _("device.antenna.power_fault"),
                         _("device.antenna.check_connection"));
        a->host->emit(a->host, AUGMA_EV_DEVICE_WARNING, &err);
    }
    a->host->emit(a->host, AUGMA_EV_STATUS_CHANGED, NULL);
}

static void mode_event(void *ud, int fd, uint32_t events) {
    (void)fd; (void)events;
    update_mode(ud);
}
static void short_event(void *ud, int fd, uint32_t events) {
    (void)fd; (void)events;
    update_short(ud);
}

static size_t antenna_count(void *self) { (void)self; return 2; }
static const AugmaSettingDesc *antenna_describe(void *self, size_t index) {
    Antenna *a = self;
    return index < 2 ? &a->descs[index] : NULL;
}
static bool antenna_get(void *self, const char *id, AugmaSettingValue *out) {
    Antenna *a = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "xcode6.antenna.power") == 0) {
        out->i = -1;
        for (int i = 0; i < 3; i++) {
            if (a->mode >= 0 && atoi(a->options[i].id) == a->mode) out->i = i;
        }
        if (out->i < 0) augma_strlcpy(out->text, _("device.antenna.unconfirmed"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "xcode6.antenna.short") == 0) {
        augma_strlcpy(out->text, a->short_state < 0 ? _("device.antenna.unconfirmed") :
                      a->short_state ? _("device.antenna.short_circuit") : _("device.antenna.normal"), sizeof(out->text));
        out->style = a->short_state > 0 ? AUGMA_BADGE_ERR : AUGMA_BADGE_NEUTRAL;
        return true;
    }
    return false;
}
static void antenna_set(void *self, const char *id, const AugmaSettingValue *v,
                        AugmaSettingResultCb cb, void *ud) {
    Antenna *a = self;
    if (strcmp(id, "xcode6.antenna.power") != 0 || v->i < 0 || v->i >= 3) {
        if (cb) cb(ud, id, false, NULL, _("device.antenna.change_failed"));
        return;
    }
    int fd = open(a->mode_path, O_WRONLY | O_CLOEXEC);
    char value[4];
    int len = snprintf(value, sizeof(value), "%s\n", a->options[v->i].id);
    int error = 0;
    if (fd < 0) error = errno;
    else {
        if (write(fd, value, len) != len) error = errno;
        if (close(fd) != 0 && !error) error = errno;
    }
    if (error) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_DEVICE_APPLY, "%s", strerror(error));
        if (cb) cb(ud, id, false, &err, NULL);
        return;
    }
    if (cb) cb(ud, id, true, NULL, _("device.antenna.change_requested"));
}

static AugmaDeviceModule *antenna_create(AugmaHost *host, struct json_object *cfg, AugmaError *err) {
    Antenna *a = calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->base.ops = &augma_devmod_xcode6_antenna;
    a->host = host;
    a->mode = a->short_state = -1;
    augma_strlcpy(a->mode_path, augma_json_get_str(cfg, "mode_path", ""), sizeof(a->mode_path));
    augma_strlcpy(a->short_path, augma_json_get_str(cfg, "short_path", ""), sizeof(a->short_path));
    a->mode_fd = open(a->mode_path, O_RDONLY | O_CLOEXEC);
    a->short_fd = open(a->short_path, O_RDONLY | O_CLOEXEC);
    if (a->mode_fd < 0 || a->short_fd < 0) {
        if (err) augma_error_set(err, AUGMA_ERR_CONFIG, "antenna sysfs: %s", strerror(errno));
        if (a->mode_fd >= 0) close(a->mode_fd);
        if (a->short_fd >= 0) close(a->short_fd);
        free(a);
        return NULL;
    }
    struct json_object *options = augma_json_get_arr(cfg, "options");
    for (size_t i = 0; i < 3; i++) {
        struct json_object *option = json_object_array_get_idx(options, i);
        augma_strlcpy(a->options[i].id, augma_json_get_str(option, "id", ""), sizeof(a->options[i].id));
        augma_strlcpy(a->options[i].label, augma_json_get_str(option, "label", ""), sizeof(a->options[i].label));
    }
    a->descs[0] = (AugmaSettingDesc){ .id = "xcode6.antenna.power", .label = NI_("device.antenna.short_detected01"),
        .hint = NI_("device.antenna.short_detected02"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ENUM, .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 40, .options = a->options, .n_options = 3 };
    a->descs[1] = (AugmaSettingDesc){ .id = "xcode6.antenna.short", .label = NI_("device.antenna.short_detected03"),
        .hint = NI_("device.antenna.short_detected04"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO, .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 41 };
    a->provider = (AugmaSettingsProvider){ .name = "xcode6-antenna", .self = a,
        .count = antenna_count, .describe = antenna_describe, .get = antenna_get, .set = antenna_set };
    a->mode_watch = augma_loop_add_fd(host->loop, a->mode_fd, AUGMA_IO_PRI, mode_event, a);
    a->short_watch = augma_loop_add_fd(host->loop, a->short_fd, AUGMA_IO_PRI, short_event, a);
    return &a->base;
}
static void antenna_destroy(AugmaDeviceModule *module) {
    Antenna *a = (Antenna *)module;
    if (a->mode_watch > 0) augma_loop_remove_fd(a->host->loop, a->mode_watch);
    if (a->short_watch > 0) augma_loop_remove_fd(a->host->loop, a->short_watch);
    close(a->mode_fd);
    close(a->short_fd);
    free(a);
}
static const AugmaSettingsProvider *antenna_settings(AugmaDeviceModule *module) {
    return &((Antenna *)module)->provider;
}
static void antenna_poll(AugmaDeviceModule *module) {
    Antenna *a = (Antenna *)module;
    update_mode(a);
    update_short(a);
}
const AugmaDeviceModuleOps augma_devmod_xcode6_antenna = {
    .name = "xcode6-antenna", .create = antenna_create, .destroy = antenna_destroy,
    .settings = antenna_settings, .poll = antenna_poll,
};
