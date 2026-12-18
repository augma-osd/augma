#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/errors.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[5];
    char manifest_url[256];
    char status_cmd[256];
    char check_cmd[256];
    char apply_cmd[256];
    char current_status[96];
    char update_status[256];
    char update_error[64];
    char pending_line[512];
    size_t pending_len;
    AugmaActionState update_state;
    int update_fd, update_watch;
    pid_t update_pid;
    AugmaSettingResultCb update_cb;
    void *update_ud;
    bool daily_enabled;
    bool background_pending;
    bool update_ready;
} OtaDev;

typedef struct {
    OtaDev *ota;
    AugmaSettingResultCb cb;
    void *ud;
    bool background, enabled, ok;
    char output[256];
} OtaControl;

static bool run_ota_cmd(const OtaDev *o, const char *cmd, char *out, size_t out_sz);

static const char *ota_text(const OtaDev *o, const char *ja, const char *en) {
    return o->host->locale && strncmp(o->host->locale, "en", 2) == 0 ? en : ja;
}

static void ota_record(OtaDev *o, const char *line) {
    int pct;
    char version[96];
    if (strcmp(line, "OTA_READY") == 0) {
        o->update_ready = true;
        augma_strlcpy(o->update_status, ota_text(o, _("device.ota.install_wait_restart"), "Update installed. Waiting for restart."), sizeof(o->update_status));
    } else if (sscanf(line, "OTA_DOWNLOAD %d", &pct) == 1) {
        snprintf(o->update_status, sizeof(o->update_status), ota_text(o, _("device.ota.downloading"), "Downloading %d%%"), pct);
    } else if (sscanf(line, "OTA_WRITE %d", &pct) == 1) {
        snprintf(o->update_status, sizeof(o->update_status), ota_text(o, _("device.ota.writing"), "Installing %d%%"), pct);
    } else if (strcmp(line, "OTA_VERIFY_MANIFEST") == 0) {
        augma_strlcpy(o->update_status, ota_text(o, _("device.ota.verifying_signature"), "Verifying signature"), sizeof(o->update_status));
    } else if (strcmp(line, "OTA_VERIFY_IMAGE") == 0) {
        augma_strlcpy(o->update_status, ota_text(o, _("device.ota.verifying_data"), "Verifying update"), sizeof(o->update_status));
    } else if (sscanf(line, "OTA_LATEST %95s", version) == 1) {
        snprintf(o->update_status, sizeof(o->update_status), ota_text(o, _("device.ota.up_to_date"), "Already up to date (%s)"), version);
    } else if (strncmp(line, "ERR_OTA_", 8) == 0) {
        AugmaError e;
        augma_strlcpy(o->update_error, line, sizeof(o->update_error));
        augma_error_set(&e, line, NULL);
        augma_strlcpy(o->update_status, e.why, sizeof(o->update_status));
    }
}

static void ota_control_run(void *data) {
    OtaControl *j = data;
    const char *cmd = j->background ?
        "systemctl set-property --runtime augma-ota-update.scope CPUQuota=50% && "
        "test -f /sys/fs/cgroup/system.slice/augma-ota-update.scope/cpu.max || "
        "{ echo ERR_OTA_CONTROL; exit 1; }" :
        (j->enabled ? "systemctl enable --now augma-ota-daily.timer" :
                      "systemctl disable --now augma-ota-daily.timer");
    j->ok = run_ota_cmd(j->ota, cmd, j->output, sizeof(j->output));
}

static void ota_control_done(void *data) {
    OtaControl *j = data;
    OtaDev *o = j->ota;
    const char *id = j->background ? "ota.background" : "ota.auto_check";
    if (j->background) {
        o->background_pending = false;
        if (o->update_state != AUGMA_ACTION_PENDING) j->ok = true;
    }
    else if (j->ok) o->daily_enabled = j->enabled;
    if (j->cb) {
        AugmaError e;
        if (!j->ok) augma_error_set(&e, "ERR_OTA_CONTROL", NULL);
        j->cb(j->ud, id, j->ok, j->ok ? NULL : &e,
              j->ok ? (j->background ? ota_text(o, _("device.ota.background_updating"), "Updating in background") : ota_text(o, _("device.ota.settings_saved"), "Setting saved")) : e.why);
    }
    free(j);
}

static void ota_update_fd(void *ud, int fd, uint32_t events) {
    (void)events;
    OtaDev *o = ud;
    char buf[512];
    ssize_t n = read(fd, buf, sizeof(buf));
    if (n > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n' || buf[i] == '\r') {
                if (o->pending_len) {
                    o->pending_line[o->pending_len] = 0;
                    ota_record(o, o->pending_line);
                    o->pending_len = 0;
                    if (o->host->emit) o->host->emit(o->host, AUGMA_EV_STATUS_CHANGED, NULL);
                }
            } else if (o->pending_len + 1 < sizeof(o->pending_line)) {
                o->pending_line[o->pending_len++] = buf[i];
            }
        }
        return;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    augma_loop_remove_fd(o->host->loop, o->update_watch);
    close(o->update_fd);
    o->update_watch = 0;
    o->update_fd = -1;
    int st = 0;
    bool ok = waitpid(o->update_pid, &st, 0) == o->update_pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    o->update_pid = 0;
    o->update_state = ok ? AUGMA_ACTION_DONE : AUGMA_ACTION_FAILED;
    if (o->host->emit) o->host->emit(o->host, AUGMA_EV_STATUS_CHANGED, NULL);
    if (o->update_cb) {
        AugmaError e;
        if (!ok) augma_error_set(&e, o->update_error[0] ? o->update_error : "ERR_OTA_INTERNAL", NULL);
        o->update_cb(o->update_ud, ok && o->update_ready ? "ota.ready" : "ota.apply",
                     ok, ok ? NULL : &e, o->update_status);
    }
}

static bool ota_start_update(OtaDev *o, AugmaSettingResultCb cb, void *ud) {
    int pfd[2];
    if (pipe(pfd) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return false; }
    if (!pid) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        if (o->manifest_url[0]) setenv("AUGMA_OTA_MANIFEST", o->manifest_url, 1);
        execl("/usr/bin/systemd-run", "systemd-run", "--scope", "--quiet",
              "--unit=augma-ota-update", "/bin/sh", "-c", o->apply_cmd, (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    fcntl(pfd[0], F_SETFL, fcntl(pfd[0], F_GETFL) | O_NONBLOCK);
    o->update_fd = pfd[0];
    o->update_pid = pid;
    o->update_cb = cb;
    o->update_ud = ud;
    o->update_state = AUGMA_ACTION_PENDING;
    o->update_ready = false;
    o->update_error[0] = '\0';
    augma_strlcpy(o->update_status, ota_text(o, _("device.ota.checking"), "Checking for updates..."), sizeof(o->update_status));
    o->update_watch = augma_loop_add_fd(o->host->loop, pfd[0], AUGMA_IO_IN, ota_update_fd, o);
    return true;
}

static void trim_line(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

static bool run_ota_cmd(const OtaDev *o, const char *cmd, char *out, size_t out_sz) {
    if (out && out_sz) out[0] = '\0';
    if (!cmd || !cmd[0]) return false;

    int pfd[2];
    if (pipe(pfd) != 0) return false;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        if (o->manifest_url[0]) {
            setenv("AUGMA_OTA_MANIFEST", o->manifest_url, 1);
        }
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);

    if (out && out_sz > 1) {
        size_t pos = 0;
        ssize_t r;
        while (pos + 1 < out_sz && (r = read(pfd[0], out + pos, out_sz - 1 - pos)) > 0) {
            pos += (size_t)r;
        }
        out[pos] = '\0';
        char *nl = strchr(out, '\n');
        if (nl) *nl = '\0';
        trim_line(out);
    }
    close(pfd[0]);

    int st = 0;
    return waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static void refresh_ota(OtaDev *o) {
    char buf[96] = {0};
    if (run_ota_cmd(o, o->status_cmd, buf, sizeof(buf)) && buf[0]) {
        char slot[16], state[16], version[48];
        if (sscanf(buf, "OTA_STATUS %15s %15s %47s", slot, state, version) == 3) {
            const char *suffix = strcmp(state, "trial") == 0 ? ota_text(o, _("device.ota.install_wait_restart0"), " (trial)") :
                strcmp(state, "ready") == 0 ? ota_text(o, _("device.ota.install_wait_restart1"), " (restart pending)") : "";
            snprintf(o->current_status, sizeof(o->current_status), "Slot %s%s • %s", slot, suffix, version);
        }
    } else {
        augma_strlcpy(o->current_status, _("device.ota.install_wait_restart2"), sizeof(o->current_status));
    }
}

static size_t ota_count(void *self) {
    (void)self;
    return 5;
}

static const AugmaSettingDesc *ota_describe(void *self, size_t idx) {
    OtaDev *o = self;
    return idx < 5 ? &o->descs[idx] : NULL;
}

static bool ota_get(void *self, const char *id, AugmaSettingValue *out) {
    OtaDev *o = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "ota.current") == 0) {
        augma_strlcpy(out->text, o->current_status, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.check") == 0) {
        augma_strlcpy(out->text, _("device.ota.install_wait_restart3"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.apply") == 0) {
        out->action_state = o->update_state == AUGMA_ACTION_PENDING ? AUGMA_ACTION_PENDING : AUGMA_ACTION_IDLE;
        augma_strlcpy(out->text, _("device.ota.install_wait_restart4"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.progress") == 0) {
        out->action_state = o->update_state;
        out->i = o->update_ready;
        augma_strlcpy(out->text, o->update_status, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.auto_check") == 0) {
        out->i = o->daily_enabled;
        return true;
    }
    if (strcmp(id, "ota.factory_reset") == 0) {
        augma_strlcpy(out->text, o->host->root_overlayfs ? _("device.ota.install_wait_restart5") : _("device.ota.install_wait_restart6"), sizeof(out->text));
        return true;
    }
    return false;
}

static void ota_set(void *self, const char *id, const AugmaSettingValue *v,
                    AugmaSettingResultCb cb, void *ud) {
    OtaDev *o = self;
    if (strcmp(id, "ota.auto_check") == 0) {
        OtaControl *j = calloc(1, sizeof(*j));
        j->ota = o; j->cb = cb; j->ud = ud; j->enabled = v->i != 0;
        augma_worker_submit(o->host->worker, ota_control_run, ota_control_done, j);
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("device.ota.install_wait_restart7"));
}

static void ota_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    OtaDev *o = self;
    char msg[96] = {0};
    if (strcmp(id, "ota.background") == 0) {
        if (o->background_pending || o->update_state != AUGMA_ACTION_PENDING) return;
        o->background_pending = true;
        OtaControl *j = calloc(1, sizeof(*j));
        j->ota = o; j->cb = cb; j->ud = ud; j->background = true;
        augma_worker_submit(o->host->worker, ota_control_run, ota_control_done, j);
        return;
    }
    if (strcmp(id, "ota.check") == 0) {
        bool ok = run_ota_cmd(o, o->check_cmd, msg, sizeof(msg));
        if (!ok) {
            AugmaError e;
            augma_error_set(&e, strncmp(msg, "ERR_OTA_", 8) == 0 ? msg : "ERR_OTA_INTERNAL", NULL);
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        refresh_ota(o);
        if (o->host && o->host->emit) o->host->emit(o->host, AUGMA_EV_STATUS_CHANGED, NULL);
        char current[48], remote[48], display[160];
        if (sscanf(msg, "OTA_AVAILABLE %47s %47s", current, remote) == 2)
            snprintf(display, sizeof(display), ota_text(o, _("device.ota.install_wait_restart8"), "Update available: %s → %s"), current, remote);
        else
            snprintf(display, sizeof(display), "%s", ota_text(o, _("device.ota.install_wait_restart9"), "Your system is up to date"));
        if (cb) cb(ud, id, true, NULL, display);
        return;
    }
    if (strcmp(id, "ota.apply") == 0) {
        if (o->update_state == AUGMA_ACTION_PENDING) return;
        if (!ota_start_update(o, cb, ud)) {
            AugmaError e;
            augma_error_info(&e, "ERR_OTA_APPLY",
                             _("device.ota.downloading0"),
                             _("device.ota.downloading1"), _("device.ota.downloading2"));
            o->update_state = AUGMA_ACTION_FAILED;
            augma_strlcpy(o->update_status, e.why, sizeof(o->update_status));
            if (cb) cb(ud, id, false, &e, e.why);
        }
        return;
    }
    if (strcmp(id, "ota.factory_reset") == 0) {
        const char *flag_path = (access("/mnt/xcode-data", W_OK) == 0)
            ? "/mnt/xcode-data/.factory-reset"
            : "/boot/ota/factory-reset";
        FILE *f = fopen(flag_path, "w");
        if (!f) {
            AugmaError e;
            augma_error_info(&e, "ERR_FACTORY_RESET",
                             _("device.ota.downloading3"),
                             _("device.ota.downloading4"), "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        fputs("1\n", f);
        fclose(f);
        sync();
        if (cb) cb(ud, id, true, NULL, _("device.ota.downloading5"));
        pid_t pid = fork();
        if (pid == 0) {
            execl("/bin/systemctl", "systemctl", "reboot", (char *)NULL);
            _exit(127);
        }
        return;
    }
}

static void ota_refresh(void *self) {
    refresh_ota((OtaDev *)self);
}

static AugmaDeviceModule *ota_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)err;
    OtaDev *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->base.ops = &augma_devmod_ota;
    o->host = h;
    o->daily_enabled = access("/etc/systemd/system/timers.target.wants/augma-ota-daily.timer", F_OK) == 0;

    augma_strlcpy(o->manifest_url,
                  augma_json_get_str(cfg, "manifest_url", ""),
                  sizeof(o->manifest_url));
    augma_strlcpy(o->status_cmd,
                  augma_json_get_str(cfg, "status_cmd", "augma-ota status"),
                  sizeof(o->status_cmd));
    augma_strlcpy(o->check_cmd,
                  augma_json_get_str(cfg, "check_cmd", "augma-ota check"),
                  sizeof(o->check_cmd));
    augma_strlcpy(o->apply_cmd,
                  augma_json_get_str(cfg, "apply_cmd", "augma-ota apply"),
                  sizeof(o->apply_cmd));

    o->descs[0] = (AugmaSettingDesc){
        .id = "ota.current",
        .label = NI_("device.ota.install_wait_restart01"),
        .hint = NI_("device.ota.install_wait_restart02"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 20,
    };
    o->descs[1] = (AugmaSettingDesc){
        .id = "ota.check",
        .label = NI_("device.ota.install_wait_restart03"),
        .hint = NI_("device.ota.install_wait_restart04"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .order = 21,
    };
    o->descs[2] = (AugmaSettingDesc){
        .id = "ota.apply",
        .label = NI_("device.ota.install_wait_restart05"),
        .hint = NI_("device.ota.install_wait_restart06"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER,
        .order = 22,
    };
    o->descs[3] = (AugmaSettingDesc){
        .id = "ota.auto_check",
        .label = NI_("device.ota.install_wait_restart07"),
        .hint = NI_("device.ota.install_wait_restart08"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_TOGGLE,
        .order = 23,
    };
    o->descs[4] = (AugmaSettingDesc){
        .id = "ota.factory_reset",
        .label = NI_("device.ota.install_wait_restart09"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER | (h->root_overlayfs ? 0 : AUGMA_SETTING_F_READONLY),
        .order = 90,
    };
    snprintf(o->descs[4].hint, sizeof(o->descs[4].hint), "%s",
             h->root_overlayfs ? _("device.ota.downloading6") : _("device.ota.downloading7"));

    o->provider = (AugmaSettingsProvider){
        .name = "ota",
        .self = o,
        .count = ota_count,
        .describe = ota_describe,
        .get = ota_get,
        .set = ota_set,
        .invoke = ota_invoke,
        .refresh = ota_refresh,
    };
    refresh_ota(o);
    return &o->base;
}

static void ota_destroy(AugmaDeviceModule *m) {
    OtaDev *o = (OtaDev *)m;
    if (o->update_watch) augma_loop_remove_fd(o->host->loop, o->update_watch);
    if (o->update_pid > 0) close(o->update_fd);
    free(o);
}
static void ota_poll(AugmaDeviceModule *m) {
    OtaDev *o = (OtaDev *)m;
    if (access("/run/augma/ota-daily-available", F_OK) == 0) {
        unlink("/run/augma/ota-daily-available");
        if (o->host->emit) o->host->emit(o->host, AUGMA_EV_OTA_AVAILABLE, NULL);
    }
}
static const AugmaSettingsProvider *ota_settings(AugmaDeviceModule *m) {
    return &((OtaDev *)m)->provider;
}
static size_t ota_summary(AugmaDeviceModule *m, char out[][64], size_t max) {
    (void)m; (void)out; (void)max;
    return 0;
}

const AugmaDeviceModuleOps augma_devmod_ota = {
    .name = "ota",
    .create = ota_create,
    .destroy = ota_destroy,
    .settings = ota_settings,
    .summary = ota_summary,
    .poll = ota_poll,
};
