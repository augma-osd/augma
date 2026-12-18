#include "core/i18n.h"
#include "core/tuner_hotplug.h"
#include "core/log.h"
#include "core/types.h"
#include <ctype.h>
#include <stdio.h>
#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <json-c/json.h>
#include <limits.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/frontend.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MIRAKC_TUNERS_PATH "/var/lib/augma/mirakc/tuners.yml"
#define MIRAKC_CHANNELS_PATH "/var/lib/augma/mirakc/channels.yml"
#define UDEV_RULES_PATH "/etc/udev/rules.d/99-augma-tuners.rules"
#define MAX_DISCOVERED_TUNERS 16

typedef struct {
    char name[64];
    char model[64];
    char device[48];
    char presence_device[96];
    char types[32];
    char command[192];
    char match_token[96];
    int adapter_idx;
    bool decoded;
} DiscoveredTuner;

static bool is_local_endpoint(const char *ep) {
    if (!ep || !ep[0]) return true;
    if (strcmp(ep, "local") == 0) return true;
    if (strncmp(ep, "unix://", 7) == 0) return true;
    if (strstr(ep, "127.0.0.1") != NULL) return true;
    if (strstr(ep, "localhost") != NULL) return true;
    return false;
}

static void sanitize_token(const char *in, char *out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 1 < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '-' || c == '_') {
            out[j++] = (char)c;
        } else if (c == ' ' || c == '/') {
            if (j > 0 && out[j - 1] != '-') out[j++] = '-';
        }
    }
    while (j > 0 && out[j - 1] == '-') j--;
    out[j] = '\0';
}

static void read_dvb_driver_name(int adapter, char *out, size_t cap) {
    char path[160];
    snprintf(path, sizeof(path), "/sys/class/dvb/dvb%d.frontend0/device/uevent", adapter);
    FILE *f = fopen(path, "r");
    out[0] = '\0';
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "DRIVER=", 7) == 0) {
            char *nl = strpbrk(line + 7, "\r\n");
            if (nl) *nl = '\0';
            sanitize_token(line + 7, out, cap);
            break;
        }
    }
    fclose(f);
}

static void read_dvb_usb_product(int adapter, char *out, size_t cap) {
    static const char *const fmts[] = {
        "/sys/class/dvb/dvb%d.frontend0/device/../product",
        "/sys/class/dvb/dvb%d.frontend0/device/../../product",
    };
    out[0] = '\0';
    for (size_t i = 0; i < 2; i++) {
        char path[128];
        snprintf(path, sizeof(path), fmts[i], adapter);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (fgets(out, (int)cap, f)) {
            size_t len = strlen(out);
            while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ')) {
                out[--len] = '\0';
            }
        }
        fclose(f);
        if (out[0]) return;
    }
}

static void existing_tuner_name(int adapter, char *out, size_t cap) {
    DIR *dir = opendir("/dev/dvb/by-augma");
    if (!dir) return;
    char devpath[96], actual[PATH_MAX];
    snprintf(devpath, sizeof(devpath), "/dev/dvb/adapter%d/frontend0", adapter);
    if (!realpath(devpath, actual)) { closedir(dir); return; }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[PATH_MAX], resolved[PATH_MAX];
        snprintf(path, sizeof(path), "/dev/dvb/by-augma/%s/dvb%d.frontend0", ent->d_name, adapter);
        if (realpath(path, resolved) && strcmp(actual, resolved) == 0) {
            augma_strlcpy(out, ent->d_name, cap);
            break;
        }
    }
    closedir(dir);
}

static void detect_dvb_types(int fd, fe_type_t fallback_type, char *out, size_t cap) {
    bool has_gr = false, has_bs = false;
    struct dtv_property prop = { .cmd = DTV_ENUM_DELSYS };
    struct dtv_properties props = { .num = 1, .props = &prop };
    if (ioctl(fd, FE_GET_PROPERTY, &props) == 0 && prop.u.buffer.len > 0) {
        for (uint32_t i = 0; i < prop.u.buffer.len && i < 32; i++) {
            uint32_t sys = prop.u.buffer.data[i];
            if (sys == SYS_ISDBT || sys == SYS_DVBT || sys == SYS_DVBT2)
                has_gr = true;
            else if (sys == SYS_ISDBS)
                has_bs = true;
        }
    }
    if (!has_gr && !has_bs) {
        if (fallback_type == FE_QPSK) has_bs = true;
        else has_gr = true;
    }
    if (has_gr && has_bs) snprintf(out, cap, "GR, BS, CS");
    else if (has_bs) snprintf(out, cap, "BS, CS");
    else snprintf(out, cap, "GR");
}

static size_t scan_hardware_tuners(DiscoveredTuner *out, size_t max_out) {
    size_t count = 0;

    /* 1. Scan /sys/class/dvb/dvb*.frontend0 */
    DIR *d = opendir("/sys/class/dvb");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && count < max_out) {
            int adapter = -1;
            size_t nlen = strlen(ent->d_name);
            if (nlen < 11 || strcmp(ent->d_name + nlen - 10, ".frontend0") != 0)
                continue;
            if (sscanf(ent->d_name, "dvb%d.frontend0", &adapter) != 1 || adapter < 0)
                continue;
            char devpath[96];
            snprintf(devpath, sizeof(devpath), "/dev/dvb/adapter%d/frontend0", adapter);
            int fd = open(devpath, O_RDONLY | O_NONBLOCK);
            if (fd < 0) continue;

            struct dvb_frontend_info fe_info;
            memset(&fe_info, 0, sizeof(fe_info));
            int rc = ioctl(fd, FE_GET_INFO, &fe_info);
            if (rc != 0) {
                close(fd);
                continue;
            }
            /* Built-in XCode6 demod is already configured as XCode6-SAT-0 */
            if (strstr(fe_info.name, "SC1501A") != NULL) {
                close(fd);
                continue;
            }

            char drv[32];
            read_dvb_driver_name(adapter, drv, sizeof(drv));
            if (!drv[0]) sanitize_token(fe_info.name, drv, sizeof(drv));
            if (!drv[0]) augma_strlcpy(drv, "dvb", sizeof(drv));

            char prod[64];
            read_dvb_usb_product(adapter, prod, sizeof(prod));

            DiscoveredTuner *t = &out[count++];
            memset(t, 0, sizeof(*t));
            snprintf(t->name, sizeof(t->name), "%s-adapter%d", drv, adapter);
            existing_tuner_name(adapter, t->name, sizeof(t->name));
            augma_strlcpy(t->model, fe_info.name[0] ? fe_info.name : (prod[0] ? prod : "DVB Tuner"),
                          sizeof(t->model));
            snprintf(t->device, sizeof(t->device), "/dev/dvb/adapter%d", adapter);
            augma_strlcpy(t->presence_device, devpath, sizeof(t->presence_device));
            t->adapter_idx = adapter;
            detect_dvb_types(fd, fe_info.type, t->types, sizeof(t->types));
            snprintf(t->command, sizeof(t->command),
                     "/usr/bin/recisdb tune --no-decode -i /dev/dvb/adapter%d/frontend0 -c {{{channel}}} -",
                     adapter);
            snprintf(t->match_token, sizeof(t->match_token), "adapter%d/frontend0", adapter);
            t->decoded = false;
            close(fd);
        }
        closedir(d);
    }

    /* 2. Scan px4_drv / chrdev tuners in /dev */
    DIR *devd = opendir("/dev");
    if (devd) {
        struct dirent *ent;
        while ((ent = readdir(devd)) != NULL && count < max_out) {
            const char *n = ent->d_name;
            int idx = -1;
            const char *types = NULL;
            if (sscanf(n, "px4video%d", &idx) == 1 && idx >= 0) {
                types = (idx % 4 < 2) ? "BS, CS" : "GR";
            } else if (sscanf(n, "isdb2056video%d", &idx) == 1 && idx >= 0) {
                types = "GR";
            } else if (sscanf(n, "isdb6014video%d", &idx) == 1 && idx >= 0) {
                types = "GR";
            } else if ((sscanf(n, "pxmlt5video%d", &idx) == 1 ||
                        sscanf(n, "pxmlt8video%d", &idx) == 1) && idx >= 0) {
                types = "GR, BS, CS";
            }
            if (!types) continue;

            DiscoveredTuner *t = &out[count++];
            memset(t, 0, sizeof(*t));
            augma_strlcpy(t->name, n, sizeof(t->name));
            augma_strlcpy(t->model, n, sizeof(t->model));
            snprintf(t->device, sizeof(t->device), "/dev/%.40s", t->name);
            augma_strlcpy(t->presence_device, t->device, sizeof(t->presence_device));
            t->adapter_idx = -1;
            augma_strlcpy(t->types, types, sizeof(t->types));
            snprintf(t->command, sizeof(t->command),
                     "/usr/bin/recisdb tune --no-decode -i /dev/%s -c {{{channel}}} -", t->name);
            snprintf(t->match_token, sizeof(t->match_token), "/dev/%s", t->name);
            t->decoded = false;
        }
        closedir(devd);
    }

    return count;
}

static char *read_whole_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || sz > 4 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

static size_t find_tuners_insert_offset(const char *cfg, size_t len) {
    const char *p = cfg;
    const char *tuners_hdr = NULL;
    while (*p) {
        const char *line_end = strchr(p, '\n');
        size_t line_len = line_end ? (size_t)(line_end - p) : strlen(p);
        if (line_len >= 7 && strncmp(p, "tuners:", 7) == 0) {
            tuners_hdr = line_end ? line_end + 1 : p + line_len;
            break;
        }
        if (!line_end) break;
        p = line_end + 1;
    }
    if (!tuners_hdr) return len;

    p = tuners_hdr;
    const char *last_pos = tuners_hdr;
    while (*p) {
        const char *line_end = strchr(p, '\n');
        size_t line_len = line_end ? (size_t)(line_end - p) : strlen(p);
        if (line_len > 0 && p[0] != ' ' && p[0] != '\t' && p[0] != '#' && p[0] != '\r') {
            return (size_t)(p - cfg);
        }
        last_pos = line_end ? line_end + 1 : p + line_len;
        if (!line_end) break;
        p = line_end + 1;
    }
    return (size_t)(last_pos - cfg);
}

static void trigger_mirakc_restart(bool wait) {
    pid_t pid = fork();
    if (pid == 0) {
        if (wait) execl("/bin/systemctl", "systemctl", "restart", "mirakc", (char *)NULL);
        else execl("/bin/systemctl", "systemctl", "restart", "--no-block", "mirakc", (char *)NULL);
        _exit(127);
    }
    if (wait && pid > 0) (void)waitpid(pid, NULL, 0);
}

bool augma_tuner_config_upsert(const char *kind, const char *name,
                               const char *value, const char *types,
                               char *error, size_t error_size) {
    int errors[2];
    if (pipe(errors) != 0) {
        snprintf(error, error_size, "%s", strerror(errno));
        return false;
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(errors[0]);
        dup2(errors[1], STDERR_FILENO);
        close(errors[1]);
        execl("/usr/lib/augma/mirakc-edit", "mirakc-edit", kind, name, value, types, (char *)NULL);
        dprintf(STDERR_FILENO, "mirakc-edit: %s\n", strerror(errno));
        _exit(127);
    }
    close(errors[1]);
    FILE *output = fdopen(errors[0], "r");
    if (output) {
        char line[256];
        while (fgets(line, sizeof(line), output)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (line[0]) augma_strlcpy(error, line, error_size);
        }
        fclose(output);
    } else close(errors[0]);
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        if (!error[0]) snprintf(error, error_size, "mirakc-edit: %s", strerror(errno));
        return false;
    }
    trigger_mirakc_restart(false);
    return true;
}

static void reload_udev_dvb(void) {
    pid_t pid = fork();
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c",
              "udevadm control --reload-rules >/dev/null 2>&1; "
              "udevadm trigger --subsystem-match=dvb --action=change --settle >/dev/null 2>&1",
              (char *)NULL);
        _exit(127);
    }
    if (pid > 0) (void)waitpid(pid, NULL, 0);
}

static void read_sysfs_trim(const char *path, char *out, size_t cap) {
    out[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(out, (int)cap, f)) {
        size_t len = strlen(out);
        while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ')) {
            out[--len] = '\0';
        }
    }
    fclose(f);
}

static bool read_dvb_usb_match(int adapter, char *vid, size_t vid_sz,
                               char *pid, size_t pid_sz,
                               char *serial, size_t ser_sz,
                               char *port, size_t port_sz) {
    char p[160];
    snprintf(p, sizeof(p), "/sys/class/dvb/dvb%d.frontend0/device/../idVendor", adapter);
    read_sysfs_trim(p, vid, vid_sz);
    snprintf(p, sizeof(p), "/sys/class/dvb/dvb%d.frontend0/device/../idProduct", adapter);
    read_sysfs_trim(p, pid, pid_sz);
    snprintf(p, sizeof(p), "/sys/class/dvb/dvb%d.frontend0/device/../serial", adapter);
    read_sysfs_trim(p, serial, ser_sz);

    port[0] = '\0';
    snprintf(p, sizeof(p), "/sys/class/dvb/dvb%d.frontend0/device/..", adapter);
    char resolved[PATH_MAX];
    if (realpath(p, resolved)) {
        const char *slash = strrchr(resolved, '/');
        if (slash && slash[1]) augma_strlcpy(port, slash + 1, port_sz);
    }
    return vid[0] && pid[0];
}

static bool is_tuner_pinned_udev(const char *name) {
    if (!name || !name[0]) return false;
    size_t len = 0;
    char *rules = read_whole_file(UDEV_RULES_PATH, &len);
    if (!rules) return false;
    char marker[96];
    snprintf(marker, sizeof(marker), "# augma-tuner: %s\n", name);
    bool pinned = (strstr(rules, marker) != NULL);
    free(rules);
    return pinned;
}

static bool add_udev_pin_rule(int adapter, const char *name, bool reload_now) {
    if (adapter < 0 || !name || !name[0]) return false;
    if (is_tuner_pinned_udev(name)) {
        size_t len = 0;
        char *rules = read_whole_file(UDEV_RULES_PATH, &len);
        if (!rules) return false;
        char marker[96], stable[160];
        snprintf(marker, sizeof(marker), "# augma-tuner: %s\n", name);
        snprintf(stable, sizeof(stable), ", SYMLINK+=\"dvb/by-augma/%s/$env{DVB_DEVICE_TYPE}$env{DVB_DEVICE_NUM}\"", name);
        char *hit = strstr(rules, marker);
        char *line = hit ? hit + strlen(marker) : NULL;
        char *end = line ? strchr(line, '\n') : NULL;
        char *already = line ? strstr(line, stable) : NULL;
        if (!end || (already && already < end)) { free(rules); return false; }
        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%s.tmp.%d", UDEV_RULES_PATH, (int)getpid());
        FILE *f = fopen(tmp, "wb");
        if (!f) { free(rules); return false; }
        size_t prefix = (size_t)(end - rules);
        bool ok = fwrite(rules, 1, prefix, f) == prefix &&
                  fputs(stable, f) >= 0 && fwrite(end, 1, len - prefix, f) == len - prefix;
        if (fclose(f) != 0) ok = false;
        free(rules);
        if (!ok || rename(tmp, UDEV_RULES_PATH) != 0) { unlink(tmp); return false; }
        if (reload_now) reload_udev_dvb();
        return true;
    }

    char vid[16], pid[16], serial[64], port[64];
    if (!read_dvb_usb_match(adapter, vid, sizeof(vid), pid, sizeof(pid),
                            serial, sizeof(serial), port, sizeof(port))) {
        return false;
    }

    FILE *f = fopen(UDEV_RULES_PATH, "a");
    if (!f) return false;
    if (serial[0]) {
        fprintf(f,
                "# augma-tuner: %s\n"
                "SUBSYSTEM==\"dvb\", ATTRS{idVendor}==\"%s\", ATTRS{idProduct}==\"%s\", "
                "ATTRS{serial}==\"%s\", SYMLINK+=\"dvb/by-augma/%s/%%k\", "
                "SYMLINK+=\"dvb/by-augma/%s/$env{DVB_DEVICE_TYPE}$env{DVB_DEVICE_NUM}\"\n",
                name, vid, pid, serial, name, name);
    } else if (port[0]) {
        fprintf(f,
                "# augma-tuner: %s\n"
                "SUBSYSTEM==\"dvb\", ATTRS{idVendor}==\"%s\", ATTRS{idProduct}==\"%s\", "
                "KERNELS==\"%s\", SYMLINK+=\"dvb/by-augma/%s/%%k\", "
                "SYMLINK+=\"dvb/by-augma/%s/$env{DVB_DEVICE_TYPE}$env{DVB_DEVICE_NUM}\"\n",
                name, vid, pid, port, name, name);
    } else {
        fprintf(f,
                "# augma-tuner: %s\n"
                "SUBSYSTEM==\"dvb\", ATTRS{idVendor}==\"%s\", ATTRS{idProduct}==\"%s\", "
                "SYMLINK+=\"dvb/by-augma/%s/%%k\", "
                "SYMLINK+=\"dvb/by-augma/%s/$env{DVB_DEVICE_TYPE}$env{DVB_DEVICE_NUM}\"\n",
                name, vid, pid, name, name);
    }
    fclose(f);
    if (reload_now) reload_udev_dvb();
    AUGMA_INFO("tuner", "pinned udev rule for %s (vid=%s pid=%s)", name, vid, pid);
    return true;
}

static bool migrate_generated_tuners(char **config, size_t *config_len) {
    const char *input = *config;
    size_t tuners_end = find_tuners_insert_offset(input, *config_len);
    char *updated = NULL;
    size_t updated_len = 0;
    FILE *out = open_memstream(&updated, &updated_len);
    if (!out) return false;
    bool changed = false;
    const char *p = input;
    const char *limit = input + tuners_end;
    while (p < limit) {
        char name[64];
        if (sscanf(p, "  - name: %63[^\n]", name) != 1 ||
            strncmp(p, "  - name: ", 10) != 0) {
            const char *nl = memchr(p, '\n', (size_t)(limit - p));
            size_t n = nl ? (size_t)(nl + 1 - p) : (size_t)(limit - p);
            fwrite(p, 1, n, out);
            p += n;
            continue;
        }
        const char *next = strstr(p + 1, "\n  - name:");
        const char *end = next && next < limit ? next + 1 : limit;
        const char *cmd = strstr(p, "    command: /usr/bin/recisdb tune --no-decode -i /dev/dvb/adapter");
        int adapter = -1, matched = 0;
        if (!is_tuner_pinned_udev(name) || !cmd || cmd >= end ||
            sscanf(cmd, "    command: /usr/bin/recisdb tune --no-decode -i /dev/dvb/adapter%d/frontend0 -c {{{channel}}} -%n",
                   &adapter, &matched) != 1 || adapter < 0 || cmd + matched >= end || cmd[matched] != '\n') {
            fwrite(p, 1, (size_t)(end - p), out);
            p = end;
            continue;
        }
        char old_device[96];
        snprintf(old_device, sizeof(old_device), "    device: /dev/dvb/adapter%d/frontend0\n", adapter);
        const char *device = strstr(p, "    device: ");
        if (device && device < end && strncmp(device, old_device, strlen(old_device)) != 0) {
            fwrite(p, 1, (size_t)(end - p), out);
            p = end;
            continue;
        }
        const char *line = p;
        while (line < end) {
            const char *nl = memchr(line, '\n', (size_t)(end - line));
            const char *after = nl ? nl + 1 : end;
            if (line == device) {
                fprintf(out, "    device: /dev/dvb/by-augma/%s/frontend0\n", name);
            } else if (line == cmd) {
                if (!device || device >= end)
                    fprintf(out, "    device: /dev/dvb/by-augma/%s/frontend0\n", name);
                fprintf(out, "    command: /usr/bin/recisdb tune --no-decode -i /dev/dvb/by-augma/%s/frontend0 -c {{{channel}}} -\n", name);
            } else {
                fwrite(line, 1, (size_t)(after - line), out);
            }
            line = after;
        }
        changed = true;
        p = end;
    }
    fwrite(limit, 1, *config_len - tuners_end, out);
    fclose(out);
    if (!changed) { free(updated); return false; }
    free(*config);
    *config = updated;
    *config_len = updated_len;
    return true;
}

int augma_tuner_hotplug_sync(const char *tv_endpoint,
                             char *added_summary,
                             size_t added_summary_cap) {
    if (added_summary && added_summary_cap > 0) added_summary[0] = '\0';
    if (!is_local_endpoint(tv_endpoint)) return 0;
    if (access(MIRAKC_TUNERS_PATH, R_OK | W_OK) != 0) return 0;

    DiscoveredTuner found[MAX_DISCOVERED_TUNERS];
    size_t n_found = scan_hardware_tuners(found, MAX_DISCOVERED_TUNERS);

    bool pinned_any = false;
    for (size_t i = 0; i < n_found; i++) {
        if (found[i].adapter_idx > 0 && add_udev_pin_rule(found[i].adapter_idx, found[i].name, false)) {
            pinned_any = true;
        }
    }
    if (pinned_any) reload_udev_dvb();

    for (size_t i = 0; i < n_found; i++) {
        DiscoveredTuner *t = &found[i];
        if (t->adapter_idx <= 0 || !is_tuner_pinned_udev(t->name)) continue;
        snprintf(t->presence_device, sizeof(t->presence_device),
                 "/dev/dvb/by-augma/%.63s/frontend0", t->name);
        snprintf(t->command, sizeof(t->command),
                 "/usr/bin/recisdb tune --no-decode -i %s -c {{{channel}}} -",
                 t->presence_device);
    }

    size_t cfg_len = 0;
    char *cfg = read_whole_file(MIRAKC_TUNERS_PATH, &cfg_len);
    if (!cfg) return -1;
    bool migrated = migrate_generated_tuners(&cfg, &cfg_len);

    char insert_buf[4096];
    size_t ins_len = 0;
    int added = 0;
    bool has_tuners_key = (strstr(cfg, "\ntuners:") != NULL || strncmp(cfg, "tuners:", 7) == 0);
    if (!has_tuners_key) {
        ins_len += (size_t)snprintf(insert_buf + ins_len, sizeof(insert_buf) - ins_len, "\ntuners:\n");
    }

    for (size_t i = 0; i < n_found; i++) {
        const DiscoveredTuner *t = &found[i];
        if (strstr(cfg, t->match_token) != NULL || strstr(cfg, t->name) != NULL ||
            strstr(insert_buf, t->name) != NULL)
            continue;
        int w = snprintf(insert_buf + ins_len, sizeof(insert_buf) - ins_len,
                         "  - name: %s\n"
                         "    types: [%s]\n"
                         "    device: %s\n"
                         "    command: %s\n"
                         "    decoded: %s\n",
                         t->name, t->types, t->presence_device, t->command,
                         t->decoded ? "true" : "false");
        if (w <= 0 || ins_len + (size_t)w >= sizeof(insert_buf)) break;
        ins_len += (size_t)w;
        if (added_summary && added_summary_cap > 0) {
            size_t cur = strlen(added_summary);
            if (cur + 1 < added_summary_cap) {
                snprintf(added_summary + cur, added_summary_cap - cur,
                         "%s%s", added > 0 ? ", " : "", t->name);
            }
        }
        added++;
        AUGMA_INFO("tuner", "auto-discovered %s [%s] -> %s", t->name, t->types, t->command);
    }

    if (added == 0 && !migrated) {
        free(cfg);
        return 0;
    }

    size_t split = find_tuners_insert_offset(cfg, cfg_len);
    char tmp_path[128];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", MIRAKC_TUNERS_PATH, (int)getpid());
    FILE *out = fopen(tmp_path, "wb");
    if (!out) {
        free(cfg);
        return -1;
    }
    bool ok = true;
    if (split > 0 && fwrite(cfg, 1, split, out) != split) ok = false;
    if (ok && split > 0 && cfg[split - 1] != '\n' && fputc('\n', out) == EOF) ok = false;
    if (ok && fwrite(insert_buf, 1, ins_len, out) != ins_len) ok = false;
    if (ok && split < cfg_len && fwrite(cfg + split, 1, cfg_len - split, out) != (cfg_len - split)) ok = false;
    if (fclose(out) != 0) ok = false;
    free(cfg);

    if (!ok || rename(tmp_path, MIRAKC_TUNERS_PATH) != 0) {
        unlink(tmp_path);
        return -1;
    }

    trigger_mirakc_restart(added_summary == NULL);
    return added;
}

static pthread_mutex_t g_scan_mu = PTHREAD_MUTEX_INITIALIZER;
static bool g_scan_running = false;
static bool g_scan_cancel = false;
static bool g_scan_done = false;
static AugmaScanPhase g_scan_phase = AUGMA_SCAN_PHASE_IDLE;
static int g_scan_added = 0;
static int g_scan_locked = 0;
static int g_scan_pct = 0;
static int g_scan_eta_s = 0;
static int g_scan_gr_adapter = -1;
static int g_scan_sat_adapter = -1;
static bool g_scan_want_gr = false;
static bool g_scan_want_bs = false;
static bool g_scan_want_cs = false;
static bool g_scan_want_bs4k = false;
static bool g_scan_gr_active = false;
static bool g_scan_sat_active = false;
static int g_scan_gr_pct = 0;
static int g_scan_gr_eta_s = 0;
static int g_scan_sat_pct = 0;
static int g_scan_sat_eta_s = 0;
static char g_scan_gr_ch[32] = { 0 };
static char g_scan_sat_ch[32] = { 0 };
static char g_scan_cur_ch[48] = { 0 };
static char g_scan_found_list[160] = { 0 };
static char g_scan_error_msg[160] = { 0 };
static AugmaScanChannelEntry g_scan_entries[64];
static size_t g_scan_entry_count = 0;
static pid_t g_scan_child_pid = -1;
static bool g_scan_satellite = false;

static bool types_has_band(const char *types, const char *band) {
    if (!types || !band || !band[0]) return false;
    size_t blen = strlen(band);
    const char *p = types;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
        size_t tlen = (size_t)(p - start);
        if (tlen == blen && strncmp(start, band, blen) == 0) return true;
    }
    return false;
}

static bool find_tuner_section(const char *cfg, size_t cfg_len, const char *name,
                               const char **out_start, const char **out_end);

static size_t list_local_tuners(AugmaTunerEntry *out, size_t max_out) {
    if (!out || max_out == 0) return 0;

    size_t count = 0;
    AugmaTunerEntry *sat = &out[count++];
    memset(sat, 0, sizeof(*sat));
    augma_strlcpy(sat->name, "XCode6-SAT-0", sizeof(sat->name));
    augma_strlcpy(sat->model, "DVB Tuner", sizeof(sat->model));
    {
        int sfd = open("/dev/dvb/adapter0/frontend0", O_RDONLY | O_NONBLOCK);
        if (sfd >= 0) {
            struct dvb_frontend_info sfi;
            memset(&sfi, 0, sizeof(sfi));
            if (ioctl(sfd, FE_GET_INFO, &sfi) == 0 && sfi.name[0]) {
                augma_strlcpy(sat->model, sfi.name, sizeof(sat->model));
            }
            close(sfd);
            sat->online = true;
        }
    }
    augma_strlcpy(sat->device, "/dev/dvb/adapter0", sizeof(sat->device));
    augma_strlcpy(sat->types, "BS, CS, BS4K", sizeof(sat->types));
    sat->adapter_idx = 0;
    sat->enabled = true;
    sat->pinned = true;

    DiscoveredTuner hw[MAX_DISCOVERED_TUNERS];
    size_t n_hw = scan_hardware_tuners(hw, MAX_DISCOVERED_TUNERS);
    size_t cfg_len = 0;
    char *cfg = read_whole_file(MIRAKC_TUNERS_PATH, &cfg_len);

    for (size_t i = 0; i < n_hw && count < max_out; i++) {
        AugmaTunerEntry *e = &out[count++];
        memset(e, 0, sizeof(*e));
        augma_strlcpy(e->name, hw[i].name, sizeof(e->name));
        augma_strlcpy(e->model, hw[i].model, sizeof(e->model));
        augma_strlcpy(e->device, hw[i].device, sizeof(e->device));
        augma_strlcpy(e->types, hw[i].types, sizeof(e->types));
        e->adapter_idx = hw[i].adapter_idx;
        e->online = true;
        e->enabled = true;
        e->pinned = is_tuner_pinned_udev(e->name);
        if (cfg) {
            const char *pos = NULL, *end_sec = NULL;
            if (find_tuner_section(cfg, cfg_len, e->name, &pos, &end_sec)) {
                const char *dis = strstr(pos, "disabled: true");
                if (dis && dis < end_sec) e->enabled = false;
            }
        }
    }
    if (cfg) {
        const char *pos = NULL, *end_sec = NULL;
        if (find_tuner_section(cfg, cfg_len, sat->name, &pos, &end_sec)) {
            const char *dis = strstr(pos, "disabled: true");
            if (dis && dis < end_sec) sat->enabled = false;
        }
        free(cfg);
    }
    return count;
}

static void find_scan_adapters(int gr_override, int *out_gr, int *out_sat, bool *out_bs4k) {
    AugmaTunerEntry tuners[MAX_DISCOVERED_TUNERS + 1];
    size_t n = list_local_tuners(tuners, MAX_DISCOVERED_TUNERS + 1);
    int gr = -1, sat = -1;
    bool bs4k = false;

    for (size_t i = 0; i < n; i++) {
        const AugmaTunerEntry *t = &tuners[i];
        if (!t->online || !t->enabled) continue;
        if (t->adapter_idx >= 0 && types_has_band(t->types, "GR")) {
            if (gr_override >= 0) {
                if (t->adapter_idx == gr_override) gr = t->adapter_idx;
            } else if (gr < 0 || t->adapter_idx < gr) {
                gr = t->adapter_idx;
            }
        }
        if (t->adapter_idx >= 0 &&
            (types_has_band(t->types, "BS") || types_has_band(t->types, "CS"))) {
            if (t->adapter_idx == 0) sat = 0;
            else if (sat < 0 || (sat != 0 && t->adapter_idx < sat)) sat = t->adapter_idx;
        }
        if (types_has_band(t->types, "BS4K")) bs4k = true;
    }
    if (gr_override >= 0 && gr < 0) {
        char devpath[96];
        snprintf(devpath, sizeof(devpath), "/dev/dvb/adapter%d/frontend0", gr_override);
        if (access(devpath, R_OK) == 0) gr = gr_override;
    }
    if (out_gr) *out_gr = gr;
    if (out_sat) *out_sat = sat;
    if (out_bs4k) *out_bs4k = bs4k;
}

static int run_systemctl(const char *action, const char *unit) {
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execl("/bin/systemctl", "systemctl", action, unit, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) return -1;
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static pid_t spawn_shell_pipe(const char *cmd, int *out_fd) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) {
        close(pfd[0]);
        return -1;
    }
    setpgid(pid, pid);
    *out_fd = pfd[0];
    return pid;
}

static void kill_child_group(pid_t pid) {
    if (pid <= 0) return;
    kill(-pid, SIGTERM);
    for (int i = 0; i < 10; i++) {
        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid || r < 0) return;
        usleep(50000);
    }
    kill(-pid, SIGKILL);
}

static void update_combined_progress_locked(void) {
    int active_count = (g_scan_gr_active ? 1 : 0) + (g_scan_sat_active ? 1 : 0);
    if (active_count == 2) {
        g_scan_pct = (g_scan_gr_pct + g_scan_sat_pct) / 2;
        g_scan_eta_s = (g_scan_gr_eta_s > g_scan_sat_eta_s) ? g_scan_gr_eta_s : g_scan_sat_eta_s;
        if (g_scan_gr_ch[0] && g_scan_sat_ch[0]) {
            snprintf(g_scan_cur_ch, sizeof(g_scan_cur_ch), "%s + %s",
                     g_scan_gr_ch, g_scan_sat_ch);
        } else if (g_scan_gr_ch[0]) {
            augma_strlcpy(g_scan_cur_ch, g_scan_gr_ch, sizeof(g_scan_cur_ch));
        } else if (g_scan_sat_ch[0]) {
            augma_strlcpy(g_scan_cur_ch, g_scan_sat_ch, sizeof(g_scan_cur_ch));
        }
    } else if (g_scan_gr_active) {
        g_scan_pct = g_scan_gr_pct;
        g_scan_eta_s = g_scan_gr_eta_s;
        if (g_scan_gr_ch[0]) augma_strlcpy(g_scan_cur_ch, g_scan_gr_ch, sizeof(g_scan_cur_ch));
    } else if (g_scan_sat_active) {
        g_scan_pct = g_scan_sat_pct;
        g_scan_eta_s = g_scan_sat_eta_s;
        if (g_scan_sat_ch[0]) augma_strlcpy(g_scan_cur_ch, g_scan_sat_ch, sizeof(g_scan_cur_ch));
    }
}

typedef struct {
    char name[64];
    char type[8];
    char channel[32];
    int gr_ch;
} PendingChannel;

typedef struct {
    PendingChannel items[128];
    size_t count;
} PendingChannelList;

static void pending_list_add(PendingChannelList *list, const char *name,
                             const char *type, const char *channel, int gr_ch) {
    if (!list || list->count >= 128) return;
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].type, type) == 0 &&
            strcmp(list->items[i].channel, channel) == 0) {
            return;
        }
    }
    PendingChannel *p = &list->items[list->count++];
    memset(p, 0, sizeof(*p));
    augma_strlcpy(p->name, name, sizeof(p->name));
    augma_strlcpy(p->type, type, sizeof(p->type));
    augma_strlcpy(p->channel, channel, sizeof(p->channel));
    p->gr_ch = gr_ch;
}

static bool channel_exists_in_cfg(const char *cfg, const PendingChannel *ch) {
    if (!cfg || !ch) return false;
    char q1[64], p1[64];
    snprintf(q1, sizeof(q1), "channel: '%s'", ch->channel);
    snprintf(p1, sizeof(p1), "channel: %s\n", ch->channel);
    if (strstr(cfg, q1) != NULL || strstr(cfg, p1) != NULL) return true;
    if (strcmp(ch->type, "GR") == 0 && ch->gr_ch > 0) {
        char q2[32], p2[32];
        snprintf(q2, sizeof(q2), "channel: '%d'", ch->gr_ch);
        snprintf(p2, sizeof(p2), "channel: %d\n", ch->gr_ch);
        if (strstr(cfg, q2) != NULL || strstr(cfg, p2) != NULL) return true;
    }
    return false;
}

static int append_channels_to_yml(const PendingChannelList *list) {
    if (!list || list->count == 0) return 0;
    size_t cfg_len = 0;
    char *cfg = read_whole_file(MIRAKC_CHANNELS_PATH, &cfg_len);
    if (!cfg) return -1;

    char ins[16384];
    size_t ins_len = 0;
    const char *channels = strstr(cfg, "channels:");
    bool has_channels = (strstr(cfg, "\nchannels:") != NULL ||
                         strncmp(cfg, "channels:", 9) == 0);
    const char *indent = "  ";
    if (channels) {
        const char *nl = strchr(channels, '\n');
        if (nl && nl[1] == '-') indent = "";
    }
    if (!has_channels) {
        ins_len += (size_t)snprintf(ins + ins_len, sizeof(ins) - ins_len, "\nchannels:\n");
    }

    int added = 0;
    for (size_t i = 0; i < list->count; i++) {
        const PendingChannel *ch = &list->items[i];
        if (channel_exists_in_cfg(cfg, ch)) continue;
        int w = snprintf(ins + ins_len, sizeof(ins) - ins_len,
                         "%s- name: '%s'\n%s  type: %s\n%s  channel: '%s'\n",
                         indent, ch->name, indent, ch->type, indent, ch->channel);
        if (w <= 0 || ins_len + (size_t)w >= sizeof(ins)) break;
        ins_len += (size_t)w;
        added++;
    }

    if (added > 0) {
        if (channels && strncmp(channels, "channels: []", 12) == 0) {
            size_t prefix = (size_t)(channels - cfg) + 9;
            memmove(cfg + prefix, cfg + prefix + 3, cfg_len - prefix - 2);
            cfg_len -= 3;
            channels = strstr(cfg, "channels:");
        }
        size_t split = cfg_len;
        if (channels) {
            const char *nl = strchr(channels, '\n');
            const char *p = nl ? nl + 1 : cfg + cfg_len;
            while (*p) {
                const char *le = strchr(p, '\n');
                size_t ll = le ? (size_t)(le - p) : strlen(p);
                if (ll > 0 && p[0] != ' ' && p[0] != '\t' && p[0] != '#' && p[0] != '\r' && p[0] != '-') {
                    split = (size_t)(p - cfg);
                    break;
                }
                if (!le) { split = cfg_len; break; }
                p = le + 1;
            }
        }
        char tmp_path[128];
        snprintf(tmp_path, sizeof(tmp_path), "%s.scan.%d", MIRAKC_CHANNELS_PATH, (int)getpid());
        FILE *out = fopen(tmp_path, "wb");
        if (out) {
            bool ok = true;
            if (split > 0 && fwrite(cfg, 1, split, out) != split) ok = false;
            if (ok && split > 0 && cfg[split - 1] != '\n' && fputc('\n', out) == EOF) ok = false;
            if (ok && fwrite(ins, 1, ins_len, out) != ins_len) ok = false;
            if (ok && split < cfg_len && fwrite(cfg + split, 1, cfg_len - split, out) != (cfg_len - split)) ok = false;
            if (fclose(out) != 0) ok = false;
            if (!ok || rename(tmp_path, MIRAKC_CHANNELS_PATH) != 0) {
                unlink(tmp_path);
                added = -1;
            }
        } else {
            added = -1;
        }
    }

    free(cfg);
    return added;
}

static int64_t now_mono_ms(void);

static int sat_physical_channel(const char *band, uint64_t frequency_hz) {
    int64_t khz = (int64_t)(frequency_hz / 1000) - 10678000;
    if (!strcmp(band, "BS") && khz >= 1049480 && khz <= 1471440 &&
        (khz - 1049480) % 38360 == 0)
        return 1 + 2 * (int)((khz - 1049480) / 38360);
    if (!strcmp(band, "CS") && khz >= 1613000 && khz <= 2053000 &&
        (khz - 1613000) % 40000 == 0)
        return 2 + 2 * (int)((khz - 1613000) / 40000);
    return -1;
}

static bool sat_cached_channel(struct json_object *cache, struct json_object *services,
                               unsigned nid, const char *band, int physical,
                               char *channel, size_t size) {
    if (!cache || !services) return false;
    size_t n = json_object_array_length(services);
    for (size_t i = 0; i < n; i++) {
        struct json_object *service = json_object_array_get_idx(services, i), *sid;
        if (!json_object_object_get_ex(service, "sid", &sid)) continue;
        int64_t id = (int64_t)nid * 100000 + json_object_get_int(sid);
        for (size_t j = 0; j < json_object_array_length(cache); j++) {
            struct json_object *pair = json_object_array_get_idx(cache, j);
            struct json_object *key = json_object_array_get_idx(pair, 0);
            struct json_object *entry = json_object_array_get_idx(pair, 1), *info, *kind, *name;
            if (json_object_get_int64(key) != id ||
                !json_object_object_get_ex(entry, "channel", &info) ||
                !json_object_object_get_ex(info, "type", &kind) ||
                !json_object_object_get_ex(info, "channel", &name) ||
                strcmp(json_object_get_string(kind), band)) continue;
            const char *value = json_object_get_string(name);
            if (strncmp(value, band, strlen(band))) continue;
            char *end;
            long parsed = strtol(value + strlen(band), &end, 10);
            if (end != value + strlen(band) && parsed == physical) {
                augma_strlcpy(channel, value, size);
                return true;
            }
        }
    }
    return false;
}

static int sat_fast_scan_collect(const char *band, int sat_adapter,
                                 PendingChannelList *acc,
                                 int pct_base, int pct_span,
                                 int *out_found,
                                 char *err_msg, size_t err_cap) {
    const char *seed = !strcmp(band, "BS") ? "BS15_0" : "CS2";
    int seconds = !strcmp(band, "CS") ? 30 : 15;
    char command[256];
    snprintf(command, sizeof(command),
             "timeout %d /usr/bin/recisdb tune --no-decode --device /dev/dvb/adapter%d/frontend0 "
             "--channel %s - 2>/dev/null | /usr/bin/mirakc-arib scan-network",
             seconds, sat_adapter, seed);

    pthread_mutex_lock(&g_scan_mu);
    snprintf(g_scan_sat_ch, sizeof(g_scan_sat_ch), "%s (%s)", band, seed);
    g_scan_sat_pct = pct_base;
    g_scan_sat_eta_s = seconds;
    update_combined_progress_locked();
    pthread_mutex_unlock(&g_scan_mu);

    int pipe_fd = -1;
    pid_t pid = spawn_shell_pipe(command, &pipe_fd);
    if (pid < 0) {
        snprintf(err_msg, err_cap, _("tuner.scan.process_start_failed"), band);
        return -1;
    }

    pthread_mutex_lock(&g_scan_mu);
    g_scan_child_pid = pid;
    pthread_mutex_unlock(&g_scan_mu);

    size_t buf_cap = 16384, buf_len = 0;
    char *buf = malloc(buf_cap);
    int64_t t0_ms = now_mono_ms();
    bool cancelled = false;
    bool eof = false;

    while (!eof && buf) {
        struct pollfd pfd = { .fd = pipe_fd, .events = POLLIN };
        int prc = poll(&pfd, 1, 250);

        pthread_mutex_lock(&g_scan_mu);
        cancelled = g_scan_cancel;
        int64_t elapsed_ms = now_mono_ms() - t0_ms;
        int frac = (int)((elapsed_ms * 95) / ((int64_t)seconds * 1000));
        if (frac > 95) frac = 95;
        if (frac < 0) frac = 0;
        g_scan_sat_pct = pct_base + (pct_span * frac) / 100;
        int rem_s = (int)(((int64_t)seconds * 1000 - elapsed_ms + 999) / 1000);
        if (rem_s < 1) rem_s = 1;
        g_scan_sat_eta_s = rem_s;
        update_combined_progress_locked();
        pthread_mutex_unlock(&g_scan_mu);

        if (cancelled) {
            kill_child_group(pid);
            break;
        }

        if (prc > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
            if (buf_len + 4096 + 1 > buf_cap) {
                if (buf_cap >= 1024 * 1024) break;
                size_t new_cap = buf_cap * 2;
                char *nb = realloc(buf, new_cap);
                if (!nb) break;
                buf = nb;
                buf_cap = new_cap;
            }
            ssize_t r = read(pipe_fd, buf + buf_len, buf_cap - buf_len - 1);
            if (r > 0) {
                buf_len += (size_t)r;
            } else if (r == 0) {
                eof = true;
            } else if (errno != EINTR && errno != EAGAIN) {
                eof = true;
            }
        }
    }
    close(pipe_fd);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) { status = -1; break; }
    }

    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_child_pid == pid) g_scan_child_pid = -1;
    cancelled = g_scan_cancel;
    pthread_mutex_unlock(&g_scan_mu);

    struct json_object *transports = NULL;
    if (buf && buf_len > 0 && !cancelled) {
        buf[buf_len] = '\0';
        transports = json_tokener_parse(buf);
    }
    free(buf);

    int found = 0;
    int new_count = 0;
    bool cs6 = false, cs7 = false;
    if (transports && json_object_is_type(transports, json_type_array) && !strcmp(band, "CS")) {
        for (size_t i = 0; i < json_object_array_length(transports); i++) {
            struct json_object *item = json_object_array_get_idx(transports, i), *network;
            if (!json_object_object_get_ex(item, "networkId", &network)) continue;
            if (json_object_get_int(network) == 6) cs6 = true;
            if (json_object_get_int(network) == 7) cs7 = true;
        }
    }

    int exit_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0);
    if (exit_ok && transports && json_object_is_type(transports, json_type_array) &&
        json_object_array_length(transports) > 0 &&
        (strcmp(band, "CS") || (cs6 && cs7)) && !cancelled) {
        size_t cfg_len = 0;
        char *cfg = read_whole_file(MIRAKC_CHANNELS_PATH, &cfg_len);
        struct json_object *cache = json_object_from_file("/var/cache/mirakc/epg/services.json");

        for (size_t i = 0; i < json_object_array_length(transports); i++) {
            struct json_object *item = json_object_array_get_idx(transports, i);
            struct json_object *freq, *tsid, *nid, *services;
            if (!json_object_object_get_ex(item, "frequencyHz", &freq) ||
                !json_object_object_get_ex(item, "transportStreamId", &tsid) ||
                !json_object_object_get_ex(item, "originalNetworkId", &nid) ||
                !json_object_object_get_ex(item, "services", &services)) continue;
            int physical = sat_physical_channel(band, json_object_get_uint64(freq));
            if (physical < 0) continue;
            char channel[32];
            snprintf(channel, sizeof(channel), "%s%02d@%u", band, physical, json_object_get_int(tsid));
            sat_cached_channel(cache, services, (unsigned)json_object_get_int(nid), band,
                               physical, channel, sizeof(channel));

            PendingChannel pc = {0};
            augma_strlcpy(pc.name, channel, sizeof(pc.name));
            augma_strlcpy(pc.type, band, sizeof(pc.type));
            augma_strlcpy(pc.channel, channel, sizeof(pc.channel));
            bool is_new = !cfg || !channel_exists_in_cfg(cfg, &pc);
            if (is_new) {
                pending_list_add(acc, channel, band, channel, 0);
                new_count++;
            }
            found++;

            pthread_mutex_lock(&g_scan_mu);
            for (size_t j = 0; j < json_object_array_length(services) && g_scan_entry_count < 64; j++) {
                struct json_object *service = json_object_array_get_idx(services, j), *name;
                if (!json_object_object_get_ex(service, "name", &name)) continue;
                AugmaScanChannelEntry *entry = &g_scan_entries[g_scan_entry_count++];
                memset(entry, 0, sizeof(*entry));
                augma_strlcpy(entry->ch_label, channel, sizeof(entry->ch_label));
                augma_strlcpy(entry->name, json_object_get_string(name), sizeof(entry->name));
                snprintf(entry->freq_label, sizeof(entry->freq_label), "%llu MHz",
                         (unsigned long long)(json_object_get_uint64(freq) / 1000000));
                augma_strlcpy(entry->status, is_new ? "NEW" : band, sizeof(entry->status));
                entry->is_new = is_new;
            }
            g_scan_locked += 1;
            pthread_mutex_unlock(&g_scan_mu);
        }
        if (cache) json_object_put(cache);
        free(cfg);
    } else if (!cancelled) {
        if (!strcmp(band, "CS") && transports && !(cs6 && cs7)) {
            snprintf(err_msg, err_cap, _("tuner.scan.network_info_failed"), band);
        } else {
            snprintf(err_msg, err_cap, _("tuner.scan.signal_failed"), band, seed);
        }
        if (transports) json_object_put(transports);
        if (out_found) *out_found = 0;
        return -1;
    }

    if (transports) json_object_put(transports);
    pthread_mutex_lock(&g_scan_mu);
    g_scan_sat_pct = pct_base + pct_span;
    update_combined_progress_locked();
    pthread_mutex_unlock(&g_scan_mu);
    if (out_found) *out_found = found;
    return new_count;
}

static int bs4k_scan_run(int pct_base, int pct_span, int *out_added, char *err_msg, size_t err_cap) {
    unlink("/run/augma-mirakc-scan.cancel");
    pthread_mutex_lock(&g_scan_mu);
    augma_strlcpy(g_scan_sat_ch, "BS4K", sizeof(g_scan_sat_ch));
    g_scan_sat_pct = pct_base;
    g_scan_sat_eta_s = 40;
    update_combined_progress_locked();
    pthread_mutex_unlock(&g_scan_mu);

    int pipe_fd = -1;
    pid_t pid = spawn_shell_pipe("/usr/lib/augma/mirakc-scan BS4K", &pipe_fd);
    if (pid < 0) {
        snprintf(err_msg, err_cap, _("tuner.scan.bs4k_start_failed"));
        return -1;
    }

    pthread_mutex_lock(&g_scan_mu);
    g_scan_child_pid = pid;
    pthread_mutex_unlock(&g_scan_mu);

    char line_buf[512];
    size_t line_len = 0;
    int added = 0, prev_added = 0;
    bool cancelled = false;
    bool eof = false;

    while (!eof) {
        struct pollfd pfd = { .fd = pipe_fd, .events = POLLIN };
        int prc = poll(&pfd, 1, 250);

        pthread_mutex_lock(&g_scan_mu);
        cancelled = g_scan_cancel;
        pthread_mutex_unlock(&g_scan_mu);

        if (cancelled) {
            FILE *cf = fopen("/run/augma-mirakc-scan.cancel", "w");
            if (cf) fclose(cf);
            usleep(300000);
            kill_child_group(pid);
            break;
        }

        if (prc > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
            char tmp[256];
            ssize_t r = read(pipe_fd, tmp, sizeof(tmp));
            if (r > 0) {
                for (ssize_t k = 0; k < r; k++) {
                    if (tmp[k] == '\n' || line_len + 1 >= sizeof(line_buf)) {
                        line_buf[line_len] = '\0';
                        int index = 0, total = 0, cur_added = 0;
                        char channel[48] = {0};
                        if (sscanf(line_buf, "%d %d %47s %d", &index, &total, channel, &cur_added) == 4 && total > 0) {
                            added = cur_added;
                            pthread_mutex_lock(&g_scan_mu);
                            g_scan_sat_pct = pct_base + (pct_span * index) / total;
                            g_scan_sat_eta_s = (total - index) * 4;
                            snprintf(g_scan_sat_ch, sizeof(g_scan_sat_ch), "BS4K: %s", channel);
                            if (cur_added > prev_added) {
                                int delta = cur_added - prev_added;
                                g_scan_locked += delta;
                                if (g_scan_entry_count < 64) {
                                    AugmaScanChannelEntry *e = &g_scan_entries[g_scan_entry_count++];
                                    memset(e, 0, sizeof(*e));
                                    augma_strlcpy(e->ch_label, channel, sizeof(e->ch_label));
                                    augma_strlcpy(e->freq_label, "BS4K", sizeof(e->freq_label));
                                    augma_strlcpy(e->name, channel, sizeof(e->name));
                                    augma_strlcpy(e->status, "4K", sizeof(e->status));
                                    e->is_new = true;
                                }
                                prev_added = cur_added;
                            }
                            update_combined_progress_locked();
                            pthread_mutex_unlock(&g_scan_mu);
                        }
                        line_len = 0;
                    } else if (tmp[k] != '\r') {
                        line_buf[line_len++] = tmp[k];
                    }
                }
            } else if (r == 0) {
                eof = true;
            } else if (errno != EINTR && errno != EAGAIN) {
                eof = true;
            }
        }
    }
    close(pipe_fd);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) { status = -1; break; }
    }

    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_child_pid == pid) g_scan_child_pid = -1;
    cancelled = g_scan_cancel;
    pthread_mutex_unlock(&g_scan_mu);
    unlink("/run/augma-mirakc-scan.cancel");

    if (cancelled) {
        if (out_added) *out_added = 0;
        return 0;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        snprintf(err_msg, err_cap, _("tuner.scan.bs4k_failed"));
        if (out_added) *out_added = 0;
        return -1;
    }
    if (out_added) *out_added = added;
    return added;
}

static bool dvb_tune_and_check_lock(int fd, int ch, char *cnr_out, size_t cnr_cap) {
    uint32_t freq = 473142857U + (uint32_t)(ch - 13) * 6000000U;
    struct dtv_property cmds[5];
    memset(cmds, 0, sizeof(cmds));
    cmds[0].cmd = DTV_CLEAR;
    cmds[1].cmd = DTV_DELIVERY_SYSTEM;
    cmds[1].u.data = SYS_ISDBT;
    cmds[2].cmd = DTV_FREQUENCY;
    cmds[2].u.data = freq;
    cmds[3].cmd = DTV_BANDWIDTH_HZ;
    cmds[3].u.data = 6000000U;
    cmds[4].cmd = DTV_TUNE;

    struct dtv_properties props = { .num = 5, .props = cmds };
    if (ioctl(fd, FE_SET_PROPERTY, &props) != 0) return false;

    for (int attempt = 0; attempt < 64; attempt++) {
        pthread_mutex_lock(&g_scan_mu);
        bool cancelled = g_scan_cancel;
        pthread_mutex_unlock(&g_scan_mu);
        if (cancelled) break;
        usleep(50000);
        fe_status_t st = 0;
        if (ioctl(fd, FE_READ_STATUS, &st) == 0) {
            if (st & FE_HAS_LOCK) {
                if (cnr_out && cnr_cap > 0) {
                    augma_strlcpy(cnr_out, "LOCKED", cnr_cap);
                    struct dtv_property cnr_p = { .cmd = DTV_STAT_CNR };
                    struct dtv_properties cnr_ps = { .num = 1, .props = &cnr_p };
                    if (ioctl(fd, FE_GET_PROPERTY, &cnr_ps) == 0 &&
                        cnr_p.u.st.len > 0 &&
                        cnr_p.u.st.stat[0].scale == FE_SCALE_DECIBEL) {
                        long long md = cnr_p.u.st.stat[0].svalue;
                        snprintf(cnr_out, cnr_cap, "%.1f dB", (double)md / 1000.0);
                    }
                }
                return true;
            }
            if (attempt >= 30 && (st & FE_TIMEDOUT)) break;
        }
    }
    return false;
}

static int64_t now_mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

typedef enum { CS_KANJI, CS_ALNUM, CS_HIRAGANA, CS_KATAKANA } AribSet;

static AribSet map_arib_cs(uint8_t fb, bool two_byte) {
    if (two_byte) return CS_KANJI;
    if (fb == 0x30) return CS_HIRAGANA;
    if (fb == 0x31) return CS_KATAKANA;
    if (fb == 0x4A || fb == 0x36) return CS_ALNUM;
    return CS_ALNUM;
}

static void arib_to_utf8(const uint8_t *src, size_t len, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!src || len == 0) return;

    uint8_t euc[512];
    size_t elen = 0;
    AribSet g[4] = { CS_KANJI, CS_ALNUM, CS_HIRAGANA, CS_KATAKANA };
    int gl = 0, gr = 2;
    int ss = -1;

    for (size_t i = 0; i < len && elen + 4 < sizeof(euc); i++) {
        uint8_t b = src[i];
        if (b == 0x0E) { gl = 1; continue; }
        if (b == 0x0F) { gl = 0; continue; }
        if (b == 0x19) { ss = 2; continue; }
        if (b == 0x1D) { ss = 3; continue; }
        if (b == 0x1B && i + 1 < len) {
            uint8_t b1 = src[++i];
            if (b1 == 0x6E) { gl = 2; continue; }
            if (b1 == 0x6F) { gl = 3; continue; }
            if (b1 == 0x7E) { gr = 1; continue; }
            if (b1 == 0x7D) { gr = 2; continue; }
            if (b1 == 0x7C) { gr = 3; continue; }
            if (b1 == 0x24 && i + 1 < len) {
                uint8_t b2 = src[++i];
                if (b2 >= 0x28 && b2 <= 0x2B && i + 1 < len) {
                    g[b2 - 0x28] = map_arib_cs(src[++i], true);
                } else {
                    g[0] = map_arib_cs(b2, true);
                }
                continue;
            }
            if (b1 >= 0x28 && b1 <= 0x2B && i + 1 < len) {
                g[b1 - 0x28] = map_arib_cs(src[++i], false);
                continue;
            }
            continue;
        }
        if (b == 0x20 || b == 0xA0) { euc[elen++] = ' '; ss = -1; continue; }
        if (b < 0x20 || b == 0x7F || (b >= 0x80 && b <= 0xA0) || b == 0xFF) { ss = -1; continue; }

        bool is_gr = (b >= 0xA1);
        int slot = (ss >= 0) ? ss : (is_gr ? gr : gl);
        ss = -1;
        AribSet cs = g[slot];
        uint8_t c = is_gr ? (uint8_t)(b & 0x7F) : b;

        if (cs == CS_KANJI) {
            if (i + 1 < len) {
                uint8_t b2 = src[++i];
                euc[elen++] = (uint8_t)(c | 0x80);
                euc[elen++] = (uint8_t)((b2 & 0x7F) | 0x80);
            }
        } else if (cs == CS_HIRAGANA) {
            if (c >= 0x21 && c <= 0x73) {
                euc[elen++] = 0xA4;
                euc[elen++] = (uint8_t)(c | 0x80);
            }
        } else if (cs == CS_KATAKANA) {
            if (c >= 0x21 && c <= 0x76) {
                euc[elen++] = 0xA5;
                euc[elen++] = (uint8_t)(c | 0x80);
            }
        } else {
            euc[elen++] = c;
        }
    }

    iconv_t cd = iconv_open("UTF-8", "EUC-JP");
    if (cd != (iconv_t)-1) {
        char *inbuf = (char *)euc;
        size_t inleft = elen;
        char *outbuf = out;
        size_t outleft = cap - 1;
        while (inleft > 0 && outleft > 0) {
            if (iconv(cd, &inbuf, &inleft, &outbuf, &outleft) == (size_t)-1) {
                if (errno == EILSEQ || errno == EINVAL) {
                    inbuf++;
                    inleft--;
                } else {
                    break;
                }
            }
        }
        *outbuf = '\0';
        iconv_close(cd);
    }
}

static bool read_sdt_station_name(int adapter, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    char dmx_path[96];
    snprintf(dmx_path, sizeof(dmx_path), "/dev/dvb/adapter%d/demux0", adapter);
    int dmx = open(dmx_path, O_RDONLY | O_NONBLOCK);
    if (dmx < 0) return false;

    struct dmx_sct_filter_params sct;
    memset(&sct, 0, sizeof(sct));
    sct.pid = 0x0011;
    sct.filter.filter[0] = 0x42;
    sct.filter.mask[0] = 0xFF;
    sct.timeout = 2600;
    sct.flags = DMX_IMMEDIATE_START | DMX_ONESHOT;
    if (ioctl(dmx, DMX_SET_FILTER, &sct) != 0) {
        AUGMA_WARN("tuner", "SDT DMX_SET_FILTER failed on adapter%d: %s", adapter, strerror(errno));
        close(dmx);
        return false;
    }

    struct pollfd pfd = { .fd = dmx, .events = POLLIN };
    uint8_t sec[4096];
    bool ok = false;
    int prc = poll(&pfd, 1, 2600);
    if (prc > 0 && (pfd.revents & POLLIN)) {
        ssize_t n = read(dmx, sec, sizeof(sec));
        if (n < 15) {
            AUGMA_WARN("tuner", "SDT short read on adapter%d: n=%zd", adapter, n);
        } else if (sec[0] == 0x42) {
            size_t sec_len = 3 + (((size_t)(sec[1] & 0x0F) << 8) | sec[2]);
            if (sec_len > (size_t)n) sec_len = (size_t)n;
            size_t pos = 11;
            while (pos + 5 <= sec_len - 4 && !ok) {
                size_t desc_loop = (((size_t)(sec[pos + 3] & 0x0F) << 8) | sec[pos + 4]);
                pos += 5;
                size_t end_desc = pos + desc_loop;
                if (end_desc > sec_len - 4) end_desc = sec_len - 4;
                while (pos + 2 <= end_desc) {
                    uint8_t tag = sec[pos];
                    uint8_t dlen = sec[pos + 1];
                    if (pos + 2 + dlen > end_desc) break;
                    if (tag == 0x48 && dlen >= 3) {
                        uint8_t stype = sec[pos + 2];
                        uint8_t plen = sec[pos + 3];
                        if (pos + 4 + plen < pos + 2 + dlen) {
                            uint8_t nlen = sec[pos + 4 + plen];
                            if (pos + 5 + plen + nlen <= pos + 2 + dlen && nlen > 0 &&
                                (stype == 0x01 || !out[0])) {
                                arib_to_utf8(&sec[pos + 5 + plen], nlen, out, cap);
                                if (out[0] && stype == 0x01) ok = true;
                            }
                        }
                    }
                    pos += 2 + dlen;
                }
                pos = end_desc;
            }
        }
    } else {
        AUGMA_WARN("tuner", "SDT poll timeout/err on adapter%d: prc=%d", adapter, prc);
    }
    close(dmx);
    return out[0] != '\0';
}

static bool config_has_gr_channels(const char *cfg) {
    return strstr(cfg, "type: GR\n") != NULL || strstr(cfg, "type: 'GR'") != NULL;
}

typedef struct {
    int adapter;
    PendingChannelList *acc;
    int n_locked;
    bool open_failed;
    int open_errno;
} GrWorkerCtx;

static void *gr_scan_worker(void *arg) {
    GrWorkerCtx *ctx = arg;
    int adapter = ctx->adapter;
    char devpath[96];
    snprintf(devpath, sizeof(devpath), "/dev/dvb/adapter%d/frontend0", adapter);
    int fd = open(devpath, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        ctx->open_failed = true;
        ctx->open_errno = errno;
        AUGMA_WARN("tuner", "cannot open GR frontend %s: %s", devpath, strerror(errno));
        return NULL;
    }

    AUGMA_INFO("tuner", "starting GR scan (ch 13..52) on %s", devpath);
    const int total_chs = 40;
    int64_t t0_ms = now_mono_ms();
    for (int ch = 13; ch <= 52; ch++) {
        pthread_mutex_lock(&g_scan_mu);
        bool cancelled = g_scan_cancel;
        int done_idx = ch - 13;
        uint32_t freq_mhz = (473142857U + (uint32_t)done_idx * 6000000U) / 1000000U;
        snprintf(g_scan_gr_ch, sizeof(g_scan_gr_ch), "GR ch%d (%u MHz)", ch, freq_mhz);
        g_scan_gr_pct = (done_idx * 100) / total_chs;
        if (done_idx == 0) {
            g_scan_gr_eta_s = 45;
        } else {
            int64_t elapsed_ms = now_mono_ms() - t0_ms;
            g_scan_gr_eta_s = (int)(((int64_t)(total_chs - done_idx) * elapsed_ms / done_idx + 500) / 1000);
        }
        update_combined_progress_locked();
        pthread_mutex_unlock(&g_scan_mu);
        if (cancelled) break;

        char cnr_buf[24];
        if (dvb_tune_and_check_lock(fd, ch, cnr_buf, sizeof(cnr_buf))) {
            char st_name[64];
            if (!read_sdt_station_name(adapter, st_name, sizeof(st_name))) {
                snprintf(st_name, sizeof(st_name), "地上デジタル ch%d", ch);
            }
            AUGMA_INFO("tuner", "GR ch%d locked (%s) -> %s", ch, cnr_buf, st_name);

            char ch_id[16];
            snprintf(ch_id, sizeof(ch_id), "T%d", ch);
            pending_list_add(ctx->acc, st_name, "GR", ch_id, ch);
            ctx->n_locked++;

            pthread_mutex_lock(&g_scan_mu);
            g_scan_locked++;
            if (g_scan_entry_count < 64) {
                AugmaScanChannelEntry *e = &g_scan_entries[g_scan_entry_count++];
                memset(e, 0, sizeof(*e));
                snprintf(e->ch_label, sizeof(e->ch_label), "ch%d", ch);
                snprintf(e->freq_label, sizeof(e->freq_label), "%u MHz", freq_mhz);
                augma_strlcpy(e->name, st_name, sizeof(e->name));
                snprintf(e->status, sizeof(e->status), "%s", cnr_buf);
                e->is_new = true;
            }
            size_t fl = strlen(g_scan_found_list);
            if (fl + 10 < sizeof(g_scan_found_list)) {
                snprintf(g_scan_found_list + fl, sizeof(g_scan_found_list) - fl,
                         "%sch%d", fl > 0 ? ", " : "", ch);
            }
            pthread_mutex_unlock(&g_scan_mu);
        }
    }
    close(fd);

    pthread_mutex_lock(&g_scan_mu);
    g_scan_gr_pct = 100;
    g_scan_gr_eta_s = 0;
    update_combined_progress_locked();
    pthread_mutex_unlock(&g_scan_mu);
    return NULL;
}

static void *unified_scan_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_scan_mu);
    bool do_gr = g_scan_want_gr && g_scan_gr_adapter >= 0;
    bool do_bs = g_scan_want_bs && g_scan_sat_adapter >= 0;
    bool do_cs = g_scan_want_cs && g_scan_sat_adapter >= 0;
    bool do_bs4k = g_scan_want_bs4k;
    int gr_ad = g_scan_gr_adapter;
    int sat_ad = g_scan_sat_adapter;
    g_scan_phase = AUGMA_SCAN_PHASE_STOPPING;
    augma_strlcpy(g_scan_cur_ch, _("tuner.scan.mirakc_stopping"), sizeof(g_scan_cur_ch));
    pthread_mutex_unlock(&g_scan_mu);

    char err_msg[160] = { 0 };
    bool any_ok = false;
    int total_added = 0;

    if (run_systemctl("stop", "mirakc") != 0) {
        AUGMA_WARN("tuner", "systemctl stop mirakc failed before scan");
    }

    pthread_mutex_lock(&g_scan_mu);
    bool cancelled = g_scan_cancel;
    if (!cancelled) {
        g_scan_phase = AUGMA_SCAN_PHASE_SCANNING;
        g_scan_gr_active = do_gr;
        g_scan_sat_active = (do_bs || do_cs);
        g_scan_gr_pct = 0;
        g_scan_sat_pct = 0;
        g_scan_gr_eta_s = do_gr ? 45 : 0;
        g_scan_sat_eta_s = (do_bs ? 15 : 0) + (do_cs ? 30 : 0) + (do_bs4k ? 40 : 0);
        g_scan_gr_ch[0] = '\0';
        g_scan_sat_ch[0] = '\0';
        update_combined_progress_locked();
    }
    pthread_mutex_unlock(&g_scan_mu);

    PendingChannelList *gr_acc = do_gr ? calloc(1, sizeof(PendingChannelList)) : NULL;
    PendingChannelList *sat_acc = (do_bs || do_cs) ? calloc(1, sizeof(PendingChannelList)) : NULL;
    GrWorkerCtx gr_ctx = { .adapter = gr_ad, .acc = gr_acc };

    if (!cancelled) {
        pthread_t gr_th;
        bool gr_spawned = false;
        if (do_gr && gr_acc) {
            if (do_bs || do_cs) {
                if (pthread_create(&gr_th, NULL, gr_scan_worker, &gr_ctx) == 0) {
                    gr_spawned = true;
                } else {
                    gr_scan_worker(&gr_ctx);
                }
            } else {
                gr_scan_worker(&gr_ctx);
            }
        }

        int sat_units = (do_bs ? 15 : 0) + (do_cs ? 30 : 0) + (do_bs4k ? 40 : 0);
        int sat_cursor = 0;
        if (do_bs && sat_acc && !cancelled) {
            int span = sat_units > 0 ? (15 * 100) / sat_units : 100;
            int found_bs = 0;
            int rc = sat_fast_scan_collect("BS", sat_ad, sat_acc, sat_cursor, span,
                                           &found_bs, err_msg, sizeof(err_msg));
            if (rc >= 0) any_ok = true;
            sat_cursor += span;
            pthread_mutex_lock(&g_scan_mu);
            cancelled = g_scan_cancel;
            pthread_mutex_unlock(&g_scan_mu);
        }
        if (do_cs && sat_acc && !cancelled) {
            int span = sat_units > 0 ? (30 * 100) / sat_units : 100;
            int found_cs = 0;
            char cs_err[160] = {0};
            int rc = sat_fast_scan_collect("CS", sat_ad, sat_acc, sat_cursor, span,
                                           &found_cs, cs_err, sizeof(cs_err));
            if (rc >= 0) any_ok = true;
            else if (!err_msg[0] && cs_err[0]) augma_strlcpy(err_msg, cs_err, sizeof(err_msg));
            sat_cursor += span;
            pthread_mutex_lock(&g_scan_mu);
            cancelled = g_scan_cancel;
            pthread_mutex_unlock(&g_scan_mu);
        }

        if (gr_spawned) {
            pthread_join(gr_th, NULL);
        }
        if (do_gr) {
            if (!gr_ctx.open_failed) any_ok = true;
            else if (!err_msg[0]) {
                snprintf(err_msg, sizeof(err_msg),
                         _("tuner.scan.gr_open_failed"),
                         gr_ad, strerror(gr_ctx.open_errno));
            }
        }

        pthread_mutex_lock(&g_scan_mu);
        cancelled = g_scan_cancel;
        g_scan_gr_active = false;
        pthread_mutex_unlock(&g_scan_mu);

        if (!cancelled && ((gr_acc && gr_acc->count > 0) || (sat_acc && sat_acc->count > 0))) {
            pthread_mutex_lock(&g_scan_mu);
            g_scan_phase = AUGMA_SCAN_PHASE_APPLYING;
            augma_strlcpy(g_scan_cur_ch, _("tuner.scan.channels_updating"), sizeof(g_scan_cur_ch));
            pthread_mutex_unlock(&g_scan_mu);

            PendingChannelList *merged = calloc(1, sizeof(PendingChannelList));
            if (merged) {
                if (gr_acc) {
                    for (size_t i = 0; i < gr_acc->count; i++) {
                        pending_list_add(merged, gr_acc->items[i].name, gr_acc->items[i].type,
                                         gr_acc->items[i].channel, gr_acc->items[i].gr_ch);
                    }
                }
                if (sat_acc) {
                    for (size_t i = 0; i < sat_acc->count; i++) {
                        pending_list_add(merged, sat_acc->items[i].name, sat_acc->items[i].type,
                                         sat_acc->items[i].channel, sat_acc->items[i].gr_ch);
                    }
                }
                int w_added = append_channels_to_yml(merged);
                if (w_added >= 0) total_added += w_added;
                else if (!err_msg[0]) {
                    augma_strlcpy(err_msg, _("tuner.scan.channels_write_failed"), sizeof(err_msg));
                }
                free(merged);
            }
        }

        if (do_bs4k && !cancelled) {
            pthread_mutex_lock(&g_scan_mu);
            g_scan_phase = AUGMA_SCAN_PHASE_SCANNING;
            g_scan_sat_active = true;
            pthread_mutex_unlock(&g_scan_mu);

            int span = 100 - sat_cursor;
            if (span < 10) span = 100;
            int bs4k_added = 0;
            char b4k_err[160] = {0};
            int rc = bs4k_scan_run(sat_cursor, span, &bs4k_added, b4k_err, sizeof(b4k_err));
            if (rc >= 0) {
                any_ok = true;
                total_added += bs4k_added;
            } else if (!err_msg[0] && b4k_err[0]) {
                augma_strlcpy(err_msg, b4k_err, sizeof(err_msg));
            }
        }
    }

    free(gr_acc);
    free(sat_acc);

    pthread_mutex_lock(&g_scan_mu);
    cancelled = g_scan_cancel;
    g_scan_gr_active = false;
    g_scan_sat_active = false;
    g_scan_phase = AUGMA_SCAN_PHASE_STARTING;
    augma_strlcpy(g_scan_cur_ch, _("tuner.scan.mirakc_starting"), sizeof(g_scan_cur_ch));
    g_scan_eta_s = 0;
    pthread_mutex_unlock(&g_scan_mu);

    if (run_systemctl("start", "mirakc") != 0) {
        if (!err_msg[0]) augma_strlcpy(err_msg, _("tuner.scan.mirakc_start_failed"), sizeof(err_msg));
        any_ok = false;
    }

    pthread_mutex_lock(&g_scan_mu);
    g_scan_running = false;
    g_scan_done = true;
    g_scan_pct = 100;
    g_scan_eta_s = 0;
    if (cancelled) {
        g_scan_phase = AUGMA_SCAN_PHASE_IDLE;
        g_scan_added = total_added;
        augma_strlcpy(g_scan_cur_ch, _("tuner.scan.cancelled"), sizeof(g_scan_cur_ch));
    } else if (!any_ok && err_msg[0]) {
        g_scan_phase = AUGMA_SCAN_PHASE_ERROR;
        g_scan_added = -1;
        augma_strlcpy(g_scan_error_msg, err_msg, sizeof(g_scan_error_msg));
        augma_strlcpy(g_scan_cur_ch, err_msg, sizeof(g_scan_cur_ch));
    } else {
        g_scan_phase = AUGMA_SCAN_PHASE_DONE;
        g_scan_added = total_added;
        if (err_msg[0]) augma_strlcpy(g_scan_error_msg, err_msg, sizeof(g_scan_error_msg));
        else g_scan_error_msg[0] = '\0';
        augma_strlcpy(g_scan_cur_ch, _("tuner.scan.mirakc_sync_waiting"), sizeof(g_scan_cur_ch));
    }
    pthread_mutex_unlock(&g_scan_mu);
    return NULL;
}

static bool find_tuner_section(const char *cfg, size_t cfg_len, const char *name,
                                const char **out_start, const char **out_end) {
    if (!cfg || !name || !name[0]) return false;
    const char *pos = strstr(cfg, name);
    if (!pos) return false;
    const char *end = cfg + cfg_len;
    const char *markers[] = { "\n  - name:", "\njobs:", "\nchannels:", "\nresource:" };
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        const char *m = strstr(pos + strlen(name), markers[i]);
        if (m && m < end) end = m;
    }
    *out_start = pos;
    *out_end = end;
    return true;
}

size_t augma_tuner_list_entries(const char *tv_endpoint,
                                AugmaTunerEntry *out,
                                size_t max_out) {
    if (!out || max_out == 0) return 0;
    if (!is_local_endpoint(tv_endpoint)) return 0;
    return list_local_tuners(out, max_out);
}

bool augma_tuner_toggle_enabled(const char *tv_endpoint, const char *name) {
    if (!is_local_endpoint(tv_endpoint) || !name || !name[0]) return false;
    size_t cfg_len = 0;
    char *cfg = read_whole_file(MIRAKC_TUNERS_PATH, &cfg_len);
    if (!cfg) return false;

    const char *pos = NULL, *end_sec = NULL;
    if (!find_tuner_section(cfg, cfg_len, name, &pos, &end_sec)) {
        free(cfg);
        return false;
    }

    const char *dis = strstr(pos, "disabled: true");
    char tmp_path[128];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tog.%d", MIRAKC_TUNERS_PATH, (int)getpid());
    FILE *out = fopen(tmp_path, "wb");
    if (!out) { free(cfg); return false; }

    bool ok = true;
    if (dis && dis < end_sec) {
        /* Remove '    disabled: true\n' */
        const char *line_start = dis;
        while (line_start > cfg && line_start[-1] != '\n') line_start--;
        const char *line_end = strchr(dis, '\n');
        line_end = line_end ? line_end + 1 : cfg + cfg_len;
        size_t pre = (size_t)(line_start - cfg);
        size_t post = cfg_len - (size_t)(line_end - cfg);
        if (pre > 0 && fwrite(cfg, 1, pre, out) != pre) ok = false;
        if (ok && post > 0 && fwrite(line_end, 1, post, out) != post) ok = false;
    } else {
        /* Insert '    disabled: true\n' at end of this tuner block */
        size_t pre = (size_t)(end_sec - cfg);
        const char *ins = "    disabled: true\n";
        size_t ins_l = strlen(ins);
        size_t post = cfg_len - pre;
        if (pre > 0 && fwrite(cfg, 1, pre, out) != pre) ok = false;
        if (ok && pre > 0 && cfg[pre - 1] != '\n' && fputc('\n', out) == EOF) ok = false;
        if (ok && fwrite(ins, 1, ins_l, out) != ins_l) ok = false;
        if (ok && post > 0 && fwrite(end_sec, 1, post, out) != post) ok = false;
    }
    if (fclose(out) != 0) ok = false;
    free(cfg);
    if (!ok || rename(tmp_path, MIRAKC_TUNERS_PATH) != 0) {
        unlink(tmp_path);
        return false;
    }
    trigger_mirakc_restart(false);
    return true;
}

bool augma_tuner_toggle_udev_pin(const char *tv_endpoint, const char *name) {
    if (!is_local_endpoint(tv_endpoint) || !name || !name[0]) return false;
    if (strcmp(name, "XCode6-SAT-0") == 0) return false;
    if (is_tuner_pinned_udev(name)) {
        size_t len = 0;
        char *rules = read_whole_file(UDEV_RULES_PATH, &len);
        if (!rules) return false;
        char marker[96];
        snprintf(marker, sizeof(marker), "# augma-tuner: %s\n", name);
        const char *hit = strstr(rules, marker);
        if (!hit) { free(rules); return false; }
        const char *after_marker = hit + strlen(marker);
        const char *next_nl = strchr(after_marker, '\n');
        const char *resume = next_nl ? next_nl + 1 : rules + len;

        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%s.tmp.%d", UDEV_RULES_PATH, (int)getpid());
        FILE *out = fopen(tmp, "wb");
        if (!out) { free(rules); return false; }
        bool ok = true;
        size_t pre = (size_t)(hit - rules);
        size_t post = len - (size_t)(resume - rules);
        if (pre > 0 && fwrite(rules, 1, pre, out) != pre) ok = false;
        if (ok && post > 0 && fwrite(resume, 1, post, out) != post) ok = false;
        if (fclose(out) != 0) ok = false;
        free(rules);
        if (!ok || rename(tmp, UDEV_RULES_PATH) != 0) {
            unlink(tmp);
            return false;
        }
        reload_udev_dvb();
        AUGMA_INFO("tuner", "unpinned & reloaded udev rule for %s", name);
        return true;
    }

    DiscoveredTuner hw[MAX_DISCOVERED_TUNERS];
    size_t n_hw = scan_hardware_tuners(hw, MAX_DISCOVERED_TUNERS);
    for (size_t i = 0; i < n_hw; i++) {
        if (strcmp(hw[i].name, name) == 0 && hw[i].adapter_idx >= 0) {
            return add_udev_pin_rule(hw[i].adapter_idx, name, true);
        }
    }
    return false;
}

void augma_tuner_format_summary(const char *tv_endpoint, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = '\0';
    if (!is_local_endpoint(tv_endpoint)) {
        augma_strlcpy(out, tv_endpoint ? tv_endpoint : "Remote", out_cap);
        return;
    }
    AugmaTunerEntry entries[MAX_DISCOVERED_TUNERS + 1];
    size_t n = list_local_tuners(entries, MAX_DISCOVERED_TUNERS + 1);
    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        if (!entries[i].online || !entries[i].enabled) continue;
        const char *friendly = entries[i].model[0] ? entries[i].model : entries[i].name;
        int w = snprintf(out + pos, out_cap - pos, "%s%s [%s]",
                         pos > 0 ? "  •  " : "",
                         friendly, entries[i].types);
        if (w < 0 || (size_t)w >= out_cap - pos) break;
        pos += (size_t)w;
    }
    if (pos == 0) augma_strlcpy(out, _("tuner.scan.no_enabled_tuner"), out_cap);
}

static bool token_list_contains(const char *csv, const char *band) {
    if (!csv || !csv[0] || strcmp(csv, "ALL") == 0) return true;
    return types_has_band(csv, band);
}

bool augma_tuner_scan_bands_async(const char *tv_endpoint,
                                  const char *bands,
                                  int gr_adapter_override) {
    if (!is_local_endpoint(tv_endpoint)) return false;
    if (access(MIRAKC_CHANNELS_PATH, R_OK | W_OK) != 0) {
        pthread_mutex_lock(&g_scan_mu);
        g_scan_phase = AUGMA_SCAN_PHASE_ERROR;
        augma_strlcpy(g_scan_error_msg, _("tuner.scan.channels_not_writable"), sizeof(g_scan_error_msg));
        pthread_mutex_unlock(&g_scan_mu);
        return false;
    }

    int gr_ad = -1, sat_ad = -1;
    bool has_bs4k = false;
    find_scan_adapters(gr_adapter_override, &gr_ad, &sat_ad, &has_bs4k);

    bool want_gr = token_list_contains(bands, "GR") && gr_ad >= 0;
    bool want_bs = token_list_contains(bands, "BS") && sat_ad >= 0;
    bool want_cs = token_list_contains(bands, "CS") && sat_ad >= 0;
    bool want_bs4k = token_list_contains(bands, "BS4K") && has_bs4k;

    if (!want_gr && !want_bs && !want_cs && !want_bs4k) {
        pthread_mutex_lock(&g_scan_mu);
        g_scan_phase = AUGMA_SCAN_PHASE_ERROR;
        if (bands && strcmp(bands, "GR") == 0) {
            augma_strlcpy(g_scan_error_msg, _("tuner.scan.no_gr_tuner"), sizeof(g_scan_error_msg));
        } else {
            augma_strlcpy(g_scan_error_msg, _("tuner.scan.no_band_tuner"), sizeof(g_scan_error_msg));
        }
        pthread_mutex_unlock(&g_scan_mu);
        return false;
    }

    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_running) {
        pthread_mutex_unlock(&g_scan_mu);
        return true;
    }
    g_scan_running = true;
    g_scan_satellite = (want_bs || want_cs || want_bs4k);
    g_scan_cancel = false;
    g_scan_done = false;
    g_scan_phase = AUGMA_SCAN_PHASE_STOPPING;
    g_scan_want_gr = want_gr;
    g_scan_want_bs = want_bs;
    g_scan_want_cs = want_cs;
    g_scan_want_bs4k = want_bs4k;
    g_scan_gr_adapter = gr_ad;
    g_scan_sat_adapter = sat_ad;
    g_scan_gr_active = false;
    g_scan_sat_active = false;
    g_scan_gr_pct = 0;
    g_scan_sat_pct = 0;
    g_scan_gr_eta_s = 0;
    g_scan_sat_eta_s = 0;
    g_scan_gr_ch[0] = '\0';
    g_scan_sat_ch[0] = '\0';
    g_scan_added = 0;
    g_scan_locked = 0;
    g_scan_pct = 0;
    g_scan_eta_s = 15;
    augma_strlcpy(g_scan_cur_ch, _("tuner.scan.mirakc_stopping"), sizeof(g_scan_cur_ch));
    g_scan_found_list[0] = '\0';
    g_scan_error_msg[0] = '\0';
    g_scan_entry_count = 0;
    g_scan_child_pid = -1;
    pthread_mutex_unlock(&g_scan_mu);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, unified_scan_thread, NULL);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_lock(&g_scan_mu);
        g_scan_running = false;
        g_scan_phase = AUGMA_SCAN_PHASE_ERROR;
        augma_strlcpy(g_scan_error_msg, _("tuner.scan.thread_start_failed"), sizeof(g_scan_error_msg));
        pthread_mutex_unlock(&g_scan_mu);
        return false;
    }
    return true;
}

bool augma_tuner_scan_gr_async(const char *tv_endpoint,
                               bool only_if_missing,
                               bool replace_existing,
                               int adapter_override) {
    (void)replace_existing;
    if (!is_local_endpoint(tv_endpoint)) return false;
    if (access(MIRAKC_CHANNELS_PATH, R_OK | W_OK) != 0) return false;
    if (only_if_missing) {
        size_t len = 0;
        char *cfg = read_whole_file(MIRAKC_CHANNELS_PATH, &len);
        if (!cfg) return false;
        bool has_gr = config_has_gr_channels(cfg);
        free(cfg);
        if (has_gr) return false;
    }
    return augma_tuner_scan_bands_async(tv_endpoint, "GR", adapter_override);
}

bool augma_tuner_scan_sat_async(const char *tv_endpoint, const char *band) {
    if (!band || (strcmp(band, "BS") && strcmp(band, "CS") && strcmp(band, "BS4K"))) return false;
    return augma_tuner_scan_bands_async(tv_endpoint, band, -1);
}

void augma_tuner_scan_cancel(void) {
    pid_t child = -1;
    bool sat = false;
    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_running) {
        g_scan_cancel = true;
        child = g_scan_child_pid;
        sat = g_scan_satellite;
    }
    pthread_mutex_unlock(&g_scan_mu);
    if (sat) {
        FILE *f = fopen("/run/augma-mirakc-scan.cancel", "w");
        if (f) fclose(f);
    }
    if (child > 0) {
        kill(-child, SIGTERM);
    }
}

AugmaScanPhase augma_tuner_scan_phase(char *out_error, size_t err_sz) {
    pthread_mutex_lock(&g_scan_mu);
    AugmaScanPhase p = g_scan_phase;
    if (out_error && err_sz > 0) {
        augma_strlcpy(out_error, g_scan_error_msg, err_sz);
    }
    pthread_mutex_unlock(&g_scan_mu);
    return p;
}

void augma_tuner_scan_status(bool *out_running,
                             char *out_cur_ch, size_t cur_ch_sz,
                             int *out_pct, int *out_eta_s,
                             int *out_locked_count,
                             char *out_found_list, size_t found_sz) {
    pthread_mutex_lock(&g_scan_mu);
    if (out_running) *out_running = g_scan_running;
    if (out_cur_ch && cur_ch_sz > 0) augma_strlcpy(out_cur_ch, g_scan_cur_ch, cur_ch_sz);
    if (out_pct) *out_pct = g_scan_pct;
    if (out_eta_s) *out_eta_s = g_scan_eta_s;
    if (out_locked_count) *out_locked_count = g_scan_locked;
    if (out_found_list && found_sz > 0) augma_strlcpy(out_found_list, g_scan_found_list, found_sz);
    pthread_mutex_unlock(&g_scan_mu);
}

size_t augma_tuner_scan_get_items(AugmaScanChannelEntry *out, size_t max_out) {
    if (!out || max_out == 0) return 0;
    pthread_mutex_lock(&g_scan_mu);
    size_t n = g_scan_entry_count < max_out ? g_scan_entry_count : max_out;
    if (n > 0) memcpy(out, g_scan_entries, n * sizeof(AugmaScanChannelEntry));
    pthread_mutex_unlock(&g_scan_mu);
    return n;
}

bool augma_tuner_scan_poll_result(int *out_added_channels, int *out_locked_channels) {
    pthread_mutex_lock(&g_scan_mu);
    bool done = g_scan_done;
    if (done) {
        g_scan_done = false;
        if (out_added_channels) *out_added_channels = g_scan_added;
        if (out_locked_channels) *out_locked_channels = g_scan_locked;
    }
    pthread_mutex_unlock(&g_scan_mu);
    return done;
}
#else
bool augma_tuner_scan_sat_async(const char *tv_endpoint, const char *band) {
    (void)tv_endpoint;
    (void)band;
    return false;
}

bool augma_tuner_config_upsert(const char *kind, const char *name,
                               const char *value, const char *types,
                               char *error, size_t error_size) {
    (void)kind; (void)name; (void)value; (void)types;
    snprintf(error, error_size, _("tuner.scan.config_unsupported"));
    return false;
}
int augma_tuner_hotplug_sync(const char *tv_endpoint,
                             char *added_summary,
                             size_t added_summary_cap) {
    (void)tv_endpoint;
    if (added_summary && added_summary_cap > 0) added_summary[0] = '\0';
    return 0;
}

#include "core/loop.h"
#include <string.h>

static AugmaTunerEntry g_mock_tuners[3] = {
    { "ISDB-S/S3-0", "Integrated 4K Satellite Tuner", "/dev/dvb/adapter0", "BS, CS, BS4K", 0, true,  true, true },
    { "USB-Tuner-1", "USB ISDB-T Terrestrial Tuner",  "/dev/dvb/adapter1", "GR",           1, true,  true, true },
    { "USB-Tuner-2", "USB Multi-Band Hybrid Tuner",   "/dev/dvb/adapter2", "GR, BS, CS",   2, false, true, false },
};
static const size_t g_mock_tuner_count = 3;

static const AugmaScanChannelEntry g_mock_scan_chs[7] = {
    { "ch13", "473 MHz", "テスト総合1",   "26.8 dB", true },
    { "ch14", "479 MHz", "テストEテレ",   "26.4 dB", true },
    { "ch15", "485 MHz", "テスト放送1",   "25.4 dB", true },
    { "ch16", "491 MHz", "テレビテスト",  "25.3 dB", true },
    { "ch18", "503 MHz", "サンテスト1",   "23.2 dB", true },
    { "ch24", "539 MHz", "メトロTV1",     "26.9 dB", true },
    { "ch26", "551 MHz", "テスト教育",    "17.1 dB", true },
};
static const size_t g_mock_scan_ch_count = 7;
static bool g_mock_scanning = false;
static bool g_mock_scan_done_pending = false;
static uint64_t g_mock_scan_start_ms = 0;

static void mock_scan_advance(void) {
    if (!g_mock_scanning) return;
    uint64_t now = augma_monotonic_ms();
    uint64_t elapsed = (now > g_mock_scan_start_ms) ? (now - g_mock_scan_start_ms) : 0;
    if (elapsed >= 2800) {
        g_mock_scanning = false;
        g_mock_scan_done_pending = true;
    }
}

size_t augma_tuner_list_entries(const char *tv_endpoint,
                                AugmaTunerEntry *out,
                                size_t max_out) {
    (void)tv_endpoint;
    if (!out || max_out == 0) return g_mock_tuner_count;
    size_t n = g_mock_tuner_count < max_out ? g_mock_tuner_count : max_out;
    for (size_t i = 0; i < n; i++) out[i] = g_mock_tuners[i];
    return n;
}
bool augma_tuner_toggle_enabled(const char *tv_endpoint, const char *name) {
    (void)tv_endpoint;
    if (!name) return false;
    for (size_t i = 0; i < g_mock_tuner_count; i++) {
        if (strcmp(g_mock_tuners[i].name, name) == 0) {
            g_mock_tuners[i].enabled = !g_mock_tuners[i].enabled;
            return true;
        }
    }
    return false;
}
bool augma_tuner_toggle_udev_pin(const char *tv_endpoint, const char *name) {
    (void)tv_endpoint;
    if (!name) return false;
    for (size_t i = 0; i < g_mock_tuner_count; i++) {
        if (strcmp(g_mock_tuners[i].name, name) == 0) {
            g_mock_tuners[i].pinned = !g_mock_tuners[i].pinned;
            return true;
        }
    }
    return false;
}
void augma_tuner_format_summary(const char *tv_endpoint, char *out, size_t out_cap) {
    (void)tv_endpoint;
    if (!out || out_cap == 0) return;
    size_t pos = 0;
    out[0] = '\0';
    for (size_t i = 0; i < g_mock_tuner_count; i++) {
        if (!g_mock_tuners[i].online || !g_mock_tuners[i].enabled) continue;
        const char *friendly = g_mock_tuners[i].model[0] ? g_mock_tuners[i].model : g_mock_tuners[i].name;
        int w = snprintf(out + pos, out_cap - pos, "%s%s [%s]",
                         pos > 0 ? "  •  " : "",
                         friendly,
                         g_mock_tuners[i].types);
        if (w < 0 || (size_t)w >= out_cap - pos) break;
        pos += (size_t)w;
    }
    if (pos == 0) augma_strlcpy(out, _("tuner.scan.no_enabled_tuner"), out_cap);
}
bool augma_tuner_scan_bands_async(const char *tv_endpoint,
                                  const char *bands,
                                  int gr_adapter_override) {
    (void)tv_endpoint;
    (void)bands;
    (void)gr_adapter_override;
    g_mock_scanning = true;
    g_mock_scan_done_pending = false;
    g_mock_scan_start_ms = augma_monotonic_ms();
    return true;
}
bool augma_tuner_scan_gr_async(const char *tv_endpoint,
                               bool only_if_missing,
                               bool replace_existing,
                               int adapter_override) {
    (void)only_if_missing;
    (void)replace_existing;
    return augma_tuner_scan_bands_async(tv_endpoint, "GR", adapter_override);
}
AugmaScanPhase augma_tuner_scan_phase(char *out_error, size_t err_sz) {
    mock_scan_advance();
    if (out_error && err_sz > 0) out_error[0] = '\0';
    return g_mock_scanning ? AUGMA_SCAN_PHASE_SCANNING : AUGMA_SCAN_PHASE_DONE;
}
void augma_tuner_scan_cancel(void) {
    g_mock_scanning = false;
    g_mock_scan_done_pending = false;
}
void augma_tuner_scan_status(bool *out_running,
                             char *out_cur_ch, size_t cur_ch_sz,
                             int *out_pct, int *out_eta_s,
                             int *out_locked_count,
                             char *out_found_list, size_t found_sz) {
    mock_scan_advance();
    uint64_t now = augma_monotonic_ms();
    uint64_t elapsed = (now > g_mock_scan_start_ms) ? (now - g_mock_scan_start_ms) : 0;
    size_t unlocked = g_mock_scanning ? (size_t)(elapsed / 400) : g_mock_scan_ch_count;
    if (unlocked > g_mock_scan_ch_count) unlocked = g_mock_scan_ch_count;
    int pct = g_mock_scanning ? (int)((elapsed * 100) / 2800) : 100;
    if (pct > 100) pct = 100;
    int eta = g_mock_scanning ? (int)((2800 - (elapsed < 2800 ? elapsed : 2800) + 999) / 1000) : 0;

    if (out_running) *out_running = g_mock_scanning;
    if (out_cur_ch && cur_ch_sz > 0) {
        if (g_mock_scanning && unlocked < g_mock_scan_ch_count) {
            snprintf(out_cur_ch, cur_ch_sz, "%s (%s)",
                     g_mock_scan_chs[unlocked].ch_label,
                     g_mock_scan_chs[unlocked].freq_label);
        } else {
            augma_strlcpy(out_cur_ch, "ch27 (557 MHz)", cur_ch_sz);
        }
    }
    if (out_pct) *out_pct = pct;
    if (out_eta_s) *out_eta_s = eta;
    if (out_locked_count) *out_locked_count = (int)unlocked;
    if (out_found_list && found_sz > 0) out_found_list[0] = '\0';
}
bool augma_tuner_scan_poll_result(int *out_added_channels, int *out_locked_channels) {
    mock_scan_advance();
    if (!g_mock_scan_done_pending) return false;
    g_mock_scan_done_pending = false;
    if (out_added_channels) *out_added_channels = 2;
    if (out_locked_channels) *out_locked_channels = (int)g_mock_scan_ch_count;
    return true;
}
size_t augma_tuner_scan_get_items(AugmaScanChannelEntry *out, size_t max_out) {
    mock_scan_advance();
    uint64_t now = augma_monotonic_ms();
    uint64_t elapsed = (now > g_mock_scan_start_ms) ? (now - g_mock_scan_start_ms) : 0;
    size_t unlocked = g_mock_scanning ? (size_t)(elapsed / 400) : g_mock_scan_ch_count;
    if (unlocked > g_mock_scan_ch_count) unlocked = g_mock_scan_ch_count;
    if (!out || max_out == 0) return unlocked;
    size_t n = unlocked < max_out ? unlocked : max_out;
    for (size_t i = 0; i < n; i++) out[i] = g_mock_scan_chs[i];
    return n;
}
#endif
