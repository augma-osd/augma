#include "backend/device/device.h"
#include "core/errors.h"
#include "util/json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[4];
    char manifest_url[256];
    char status_cmd[256];
    char check_cmd[256];
    char apply_cmd[256];
    char current_status[96];
} OtaDev;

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
        augma_strlcpy(o->current_status, buf, sizeof(o->current_status));
    } else {
        augma_strlcpy(o->current_status, "OTA ステータス未取得", sizeof(o->current_status));
    }
}

static size_t ota_count(void *self) {
    (void)self;
    return 4;
}

static const AugmaSettingDesc *ota_describe(void *self, size_t idx) {
    OtaDev *o = self;
    return idx < 4 ? &o->descs[idx] : NULL;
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
        augma_strlcpy(out->text, "確認 / CHECK", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.apply") == 0) {
        augma_strlcpy(out->text, "更新 / UPDATE", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "ota.factory_reset") == 0) {
        augma_strlcpy(out->text, o->host->root_overlayfs ? "初期化 / RESET" : "利用不可", sizeof(out->text));
        return true;
    }
    return false;
}

static void ota_set(void *self, const char *id, const AugmaSettingValue *v,
                    AugmaSettingResultCb cb, void *ud) {
    (void)self;
    (void)v;
    if (cb) cb(ud, id, false, NULL, "読み取り専用項目です");
}

static void ota_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    OtaDev *o = self;
    char msg[96] = {0};
    if (strcmp(id, "ota.check") == 0) {
        bool ok = run_ota_cmd(o, o->check_cmd, msg, sizeof(msg));
        if (!ok) {
            AugmaError e;
            augma_error_info(&e, "ERR_OTA_CHECK",
                             "更新確認に失敗しました",
                             msg[0] ? msg : "ネットワークまたは manifest URL を確認してください", "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        refresh_ota(o);
        if (o->host && o->host->emit) o->host->emit(o->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, msg[0] ? msg : "最新の状態です");
        return;
    }
    if (strcmp(id, "ota.apply") == 0) {
        bool ok = run_ota_cmd(o, o->apply_cmd, msg, sizeof(msg));
        if (!ok) {
            AugmaError e;
            augma_error_info(&e, "ERR_OTA_APPLY",
                             "システム更新に失敗しました",
                             msg[0] ? msg : "ダウンロード・検証または書き込みに失敗しました", "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        refresh_ota(o);
        if (o->host && o->host->emit) o->host->emit(o->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (cb) cb(ud, id, true, NULL, msg[0] ? msg : "更新を適用しました（再起動してください）");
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
                             "初期化に失敗しました",
                             "初期化フラグを書き込めませんでした", "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        fputs("1\n", f);
        fclose(f);
        sync();
        if (cb) cb(ud, id, true, NULL, "初期化を実行します。再起動中...");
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
        .label = "ファームウェア情報",
        .hint = "現在の起動スロットとバージョン",
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 20,
    };
    o->descs[1] = (AugmaSettingDesc){
        .id = "ota.check",
        .label = "更新を確認",
        .hint = "最新ファームウェアの有無を確認",
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .order = 21,
    };
    o->descs[2] = (AugmaSettingDesc){
        .id = "ota.apply",
        .label = "更新を実行",
        .hint = "待機スロットへ書き込み再起動して適用",
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER,
        .order = 22,
    };
    o->descs[3] = (AugmaSettingDesc){
        .id = "ota.factory_reset",
        .label = "出荷時設定にリセット",
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER | (h->root_overlayfs ? 0 : AUGMA_SETTING_F_READONLY),
        .order = 90,
    };
    snprintf(o->descs[3].hint, sizeof(o->descs[3].hint), "%s",
             h->root_overlayfs ? "設定・チャンネル・overlayデータを消去して再起動" : "OverlayFS 起動時のみ利用できます");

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

static void ota_destroy(AugmaDeviceModule *m) { free(m); }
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
};
