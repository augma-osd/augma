#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/errors.h"
#include "core/worker.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#ifdef __linux__
#include <linux/vt.h>
#endif
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#define NETWORK_CONF_PATH "/etc/systemd/network/10-xcode-ethernet.network"
#define RESOLV_CONF_PATH  "/etc/resolv.conf"

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[13];
    AugmaSettingOption net_opts[2];
    char net_uptime_ram[96];
    char alsa_status[96];
    bool adb_available;
    bool adb_enabled;

    char net_link[96];
    bool net_up;
    int32_t net_mode; /* 0 = DHCP, 1 = Static */
    char net_addr[64];
    char net_gw[64];
    char net_dns[64];
} ProcInfoDev;

static void trim_crlf(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

static int mask_to_prefix(const struct sockaddr_in *mask) {
    if (!mask) return 24;
    uint32_t m = ntohl(mask->sin_addr.s_addr);
    int p = 0;
    while (m & 0x80000000u) {
        p++;
        m <<= 1;
    }
    return p;
}

static void read_ip_addr(char *out, size_t n, char *cidr_out, size_t cn, bool *up_out) {
    augma_strlcpy(out, "no-ip", n);
    if (cidr_out && cn) cidr_out[0] = '\0';
    if (up_out) *up_out = false;
    struct ifaddrs *ifas = NULL;
    if (getifaddrs(&ifas) != 0) return;
    for (struct ifaddrs *ifa = ifas; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if (ifa->ifa_flags & IFF_LOOPBACK) continue;
        if (!(ifa->ifa_flags & IFF_UP)) continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
        inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)n);
        if (up_out) *up_out = true;
        if (cidr_out && cn) {
            int pfx = mask_to_prefix((const struct sockaddr_in *)ifa->ifa_netmask);
            snprintf(cidr_out, cn, "%s/%d", out, pfx);
        }
        break;
    }
    freeifaddrs(ifas);
}

static void read_default_gateway(char *out, size_t n) {
    out[0] = '\0';
    FILE *f = fopen("/proc/net/route", "r");
    if (!f) return;
    char line[256];
    if (fgets(line, sizeof(line), f)) {
        while (fgets(line, sizeof(line), f)) {
            char iface[32];
            unsigned long dest = 0, gw = 0;
            if (sscanf(line, "%31s %lx %lx", iface, &dest, &gw) == 3 && dest == 0 && gw != 0) {
                struct in_addr addr;
                addr.s_addr = (in_addr_t)gw;
                inet_ntop(AF_INET, &addr, out, (socklen_t)n);
                break;
            }
        }
    }
    fclose(f);
}

static void read_resolv_dns(char *out, size_t n) {
    out[0] = '\0';
    FILE *f = fopen(RESOLV_CONF_PATH, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char ns[64];
        if (sscanf(line, "nameserver %63s", ns) == 1) {
            augma_strlcpy(out, ns, n);
            break;
        }
    }
    fclose(f);
}

static void load_network_config(ProcInfoDev *p, const char *live_cidr) {
    FILE *f = fopen(NETWORK_CONF_PATH, "r");
    if (f) {
        char line[160];
        bool dhcp = false;
        while (fgets(line, sizeof(line), f)) {
            trim_crlf(line);
            if (strncmp(line, "DHCP=", 5) == 0 && strcmp(line + 5, "yes") == 0) {
                dhcp = true;
            } else if (strncmp(line, "Address=", 8) == 0 && !p->net_addr[0]) {
                augma_strlcpy(p->net_addr, line + 8, sizeof(p->net_addr));
            } else if (strncmp(line, "Gateway=", 8) == 0 && !p->net_gw[0]) {
                augma_strlcpy(p->net_gw, line + 8, sizeof(p->net_gw));
            } else if (strncmp(line, "DNS=", 4) == 0 && !p->net_dns[0]) {
                augma_strlcpy(p->net_dns, line + 4, sizeof(p->net_dns));
            }
        }
        fclose(f);
        p->net_mode = dhcp ? 0 : 1;
    }
    if (!p->net_addr[0] && live_cidr && live_cidr[0]) {
        augma_strlcpy(p->net_addr, live_cidr, sizeof(p->net_addr));
    }
    if (!p->net_gw[0]) {
        read_default_gateway(p->net_gw, sizeof(p->net_gw));
    }
    if (!p->net_dns[0]) {
        read_resolv_dns(p->net_dns, sizeof(p->net_dns));
    }
}

static void refresh_procinfo(ProcInfoDev *p) {
    char ip[48] = {0};
    char cidr[64] = {0};
    bool up = false;
    read_ip_addr(ip, sizeof(ip), cidr, sizeof(cidr), &up);
    p->net_up = up;
    if (up && cidr[0]) {
        snprintf(p->net_link, sizeof(p->net_link), "UP • %s", cidr);
    } else {
        augma_strlcpy(p->net_link, _("device.procinfo.link_down"), sizeof(p->net_link));
    }
    load_network_config(p, cidr);

    char up_s[32] = "--";
    FILE *fu = fopen("/proc/uptime", "r");
    if (fu) {
        double secs = 0;
        if (fscanf(fu, "%lf", &secs) == 1) {
            long s = (long)secs;
            long d = s / 86400;
            long h = (s % 86400) / 3600;
            long m = (s % 3600) / 60;
            if (d > 0) snprintf(up_s, sizeof(up_s), "up %ldd %ldh", d, h);
            else snprintf(up_s, sizeof(up_s), "up %ldh %ldm", h, m);
        }
        fclose(fu);
    }

    char ram[32] = "";
    FILE *fm = fopen("/proc/meminfo", "r");
    if (fm) {
        long total_kb = 0, avail_kb = 0;
        char line[128];
        while (fgets(line, sizeof(line), fm)) {
            if (strncmp(line, "MemTotal:", 9) == 0) sscanf(line + 9, "%ld", &total_kb);
            else if (strncmp(line, "MemAvailable:", 13) == 0) sscanf(line + 13, "%ld", &avail_kb);
        }
        fclose(fm);
        if (total_kb > 0) {
            long used_mb = (total_kb - avail_kb) / 1024;
            long tot_mb = total_kb / 1024;
            snprintf(ram, sizeof(ram), " • RAM %ld/%ld MiB", used_mb, tot_mb);
        }
    }

    snprintf(p->net_uptime_ram, sizeof(p->net_uptime_ram), "%s • %s%s", ip, up_s, ram);

    augma_strlcpy(p->alsa_status, _("device.procinfo.alsa_missing"), sizeof(p->alsa_status));
    FILE *fa = fopen("/proc/asound/cards", "r");
    if (fa) {
        char line[160];
        if (fgets(line, sizeof(line), fa)) {
            trim_crlf(line);
            const char *s = line;
            while (*s == ' ') s++;
            if (*s) snprintf(p->alsa_status, sizeof(p->alsa_status), "hw:0,0 • %s", s);
        }
        fclose(fa);
    }

    p->adb_available =
        access("/etc/systemd/system/augma-adbd.service", F_OK) == 0 ||
        access("/usr/lib/systemd/system/augma-adbd.service", F_OK) == 0 ||
        access("/lib/systemd/system/augma-adbd.service", F_OK) == 0 ||
        access("/run/systemd/system/augma-adbd.service", F_OK) == 0;
    if (p->adb_available) {
        struct stat st;
        p->adb_enabled = (lstat("/run/systemd/units/invocation:augma-adbd.service", &st) == 0);
    } else {
        p->adb_enabled = false;
    }
}

static bool valid_ipv4(const char *s) {
    struct in_addr a;
    return s && s[0] && inet_pton(AF_INET, s, &a) == 1;
}

static bool valid_ipv4_cidr(const char *s) {
    if (!s || !s[0]) return false;
    const char *sl = strchr(s, '/');
    if (!sl) return false;
    char ip[64];
    size_t len = (size_t)(sl - s);
    if (len == 0 || len >= sizeof(ip)) return false;
    memcpy(ip, s, len);
    ip[len] = '\0';
    if (!valid_ipv4(ip)) return false;
    char *end = NULL;
    long pfx = strtol(sl + 1, &end, 10);
    return end && *end == '\0' && pfx >= 1 && pfx <= 32;
}

static size_t pi_count(void *self) {
    (void)self;
    return 13;
}
static const AugmaSettingDesc *pi_describe(void *self, size_t idx) {
    ProcInfoDev *p = self;
    return idx < 13 ? &p->descs[idx] : NULL;
}

static bool pi_get(void *self, const char *id, AugmaSettingValue *out) {
    ProcInfoDev *p = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "procinfo.net_sys") == 0) {
        augma_strlcpy(out->text, p->net_uptime_ram, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.alsa") == 0) {
        augma_strlcpy(out->text, p->alsa_status, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.adb") == 0) {
        out->i = (p->adb_available && p->adb_enabled) ? 1 : 0;
        return true;
    }
    if (strcmp(id, "net.status") == 0) {
        augma_strlcpy(out->text, p->net_link, sizeof(out->text));
        out->style = p->net_up ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "net.mode") == 0) {
        out->i = p->net_mode;
        return true;
    }
    if (strcmp(id, "net.address") == 0) {
        augma_strlcpy(out->text, p->net_addr, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "net.gateway") == 0) {
        augma_strlcpy(out->text, p->net_gw, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "net.dns") == 0) {
        augma_strlcpy(out->text, p->net_dns, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "net.apply") == 0) {
        augma_strlcpy(out->text, _("device.procinfo.apply"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.standby") == 0) {
        augma_strlcpy(out->text, _("device.procinfo.standby"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.reboot") == 0) {
        augma_strlcpy(out->text, _("device.procinfo.reboot"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "procinfo.tty") == 0) {
        augma_strlcpy(out->text, _("device.procinfo.switch_tty"), sizeof(out->text));
        return true;
    }
    return false;
}

typedef struct {
    ProcInfoDev         *dev;
    char                 id[32];
    char                 cmd[160];
    char                 ok_msg[96];
    char                 err_code[32];
    char                 err_title[64];
    char                 err_why[96];
    bool                 is_adb;
    bool                 is_tty;
    bool                 adb_target;
    bool                 ok;
    AugmaSettingResultCb cb;
    void                *ud;
} ProcInfoCmdJob;

static void procinfo_cmd_run(void *arg) {
    ProcInfoCmdJob *j = arg;
    if (j->is_tty) {
#ifdef __linux__
        int rc = system("systemctl start getty@tty2.service >/dev/null 2>&1");
        FILE *f = fopen("/sys/class/vtconsole/vtcon1/bind", "w");
        if (f) {
            fputs("1\n", f);
            fclose(f);
        }
        int fd = open("/dev/tty0", O_RDWR);
        bool vt_ok = false;
        if (fd >= 0) {
            vt_ok = (ioctl(fd, VT_ACTIVATE, 2) == 0);
            if (vt_ok) (void)ioctl(fd, VT_WAITACTIVE, 2);
            close(fd);
        }
        j->ok = (rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 0 && vt_ok);
#else
        j->ok = false;
#endif
        return;
    }
    int rc = system(j->cmd);
    j->ok = (rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
}

static void procinfo_cmd_done(void *arg) {
    ProcInfoCmdJob *j = arg;
    ProcInfoDev *p = j->dev;
    refresh_procinfo(p);
    if ((j->is_adb && (!j->ok || p->adb_enabled != j->adb_target)) ||
        (j->is_tty && !j->ok)) {
        AugmaError e;
        augma_error_info(&e, j->err_code, j->err_title, j->err_why, "");
        if (p->host && p->host->emit) p->host->emit(p->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (j->cb) j->cb(j->ud, j->id, false, &e, e.why);
        free(j);
        return;
    }
    if (p->host && p->host->emit) p->host->emit(p->host, AUGMA_EV_STATUS_CHANGED, NULL);
    if (j->cb) j->cb(j->ud, j->id, true, NULL, j->ok_msg);
    free(j);
}

static void pi_set(void *self, const char *id, const AugmaSettingValue *v,
                   AugmaSettingResultCb cb, void *ud) {
    ProcInfoDev *p = self;
    if (strcmp(id, "procinfo.adb") == 0) {
        if (!p->adb_available) {
            AugmaError e;
            augma_error_info(&e, "ERR_ADB_UNAVAILABLE",
                             _("device.procinfo.adbd_service_missing"),
                             _("device.procinfo.adbd_package_missing"), "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        bool enable = (v->i != 0);
        ProcInfoCmdJob *j = calloc(1, sizeof(*j));
        if (!j) return;
        j->dev = p;
        augma_strlcpy(j->id, id, sizeof(j->id));
        augma_strlcpy(j->cmd, enable
            ? "systemctl start augma-adbd.service >/dev/null 2>&1"
            : "systemctl stop augma-adbd.service >/dev/null 2>&1", sizeof(j->cmd));
        augma_strlcpy(j->ok_msg, enable
            ? _("device.procinfo.adb_enabled")
            : _("device.procinfo.link_down0"), sizeof(j->ok_msg));
        augma_strlcpy(j->err_code, "ERR_ADB_CTL", sizeof(j->err_code));
        augma_strlcpy(j->err_title, enable ? _("device.procinfo.link_down1") : _("device.procinfo.link_down2"), sizeof(j->err_title));
        augma_strlcpy(j->err_why, _("device.procinfo.link_down3"), sizeof(j->err_why));
        j->is_adb = true;
        j->adb_target = enable;
        j->cb = cb;
        j->ud = ud;
        p->adb_enabled = enable; /* optimistic UI update */
        if (cb) cb(ud, id, true, NULL, enable ? _("device.procinfo.link_down4") : _("device.procinfo.link_down5"));
        if (p->host && p->host->worker) {
            augma_worker_submit(p->host->worker, procinfo_cmd_run, procinfo_cmd_done, j);
        } else {
            procinfo_cmd_run(j);
            procinfo_cmd_done(j);
        }
        return;
    }
    if (strcmp(id, "net.mode") == 0) {
        p->net_mode = v->i ? 1 : 0;
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.link_down6"));
        return;
    }
    if (strcmp(id, "net.address") == 0) {
        augma_strlcpy(p->net_addr, v->text, sizeof(p->net_addr));
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.link_down7"));
        return;
    }
    if (strcmp(id, "net.gateway") == 0) {
        augma_strlcpy(p->net_gw, v->text, sizeof(p->net_gw));
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.link_down8"));
        return;
    }
    if (strcmp(id, "net.dns") == 0) {
        augma_strlcpy(p->net_dns, v->text, sizeof(p->net_dns));
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.link_down9"));
        return;
    }
    if (cb) cb(ud, id, false, NULL, _("device.procinfo.alsa_missing0"));
}

static void pi_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    ProcInfoDev *p = self;
    if (strcmp(id, "procinfo.standby") == 0) {
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.alsa_missing1"));
        return;
    }
    if (strcmp(id, "procinfo.reboot") == 0) {
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.alsa_missing2"));
        int rc = system("(sleep 1 && (systemctl reboot || reboot)) >/dev/null 2>&1 &");
        (void)rc;
        return;
    }
    if (strcmp(id, "procinfo.debug_unlock") == 0) {
        p->descs[10].flags &= ~AUGMA_SETTING_F_HIDDEN;
        p->descs[11].flags &= ~AUGMA_SETTING_F_HIDDEN;
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.alsa_missing3"));
        return;
    }
    if (strcmp(id, "procinfo.debug_unlock") == 0) {
        p->descs[10].flags &= ~AUGMA_SETTING_F_HIDDEN;
        p->descs[11].flags &= ~AUGMA_SETTING_F_HIDDEN;
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.alsa_missing3"));
        return;
    }
    if (strcmp(id, "procinfo.tty") == 0) {
        ProcInfoCmdJob *j = calloc(1, sizeof(*j));
        if (!j) return;
        j->dev = p;
        augma_strlcpy(j->id, id, sizeof(j->id));
        augma_strlcpy(j->ok_msg, _("device.procinfo.alsa_missing4"), sizeof(j->ok_msg));
        augma_strlcpy(j->err_code, "ERR_TTY_SWITCH", sizeof(j->err_code));
        augma_strlcpy(j->err_title, _("device.procinfo.alsa_missing5"), sizeof(j->err_title));
        augma_strlcpy(j->err_why, _("device.procinfo.alsa_missing6"), sizeof(j->err_why));
        j->is_tty = true;
        j->cb = cb;
        j->ud = ud;
        if (cb) cb(ud, id, true, NULL, _("device.procinfo.alsa_missing7"));
        if (p->host && p->host->worker) {
            augma_worker_submit(p->host->worker, procinfo_cmd_run, procinfo_cmd_done, j);
        } else {
            procinfo_cmd_run(j);
            procinfo_cmd_done(j);
        }
        return;
    }
    if (strcmp(id, "net.apply") != 0) {
        if (cb) cb(ud, id, false, NULL, _("device.procinfo.alsa_missing8"));
        return;
    }
    if (p->net_mode == 1) {
        if (!valid_ipv4_cidr(p->net_addr)) {
            AugmaError e;
            augma_error_info(&e, "ERR_NET_CONFIG", _("device.procinfo.alsa_missing9"),
                             _("device.procinfo.apply0"), "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        if (p->net_gw[0] && !valid_ipv4(p->net_gw)) {
            AugmaError e;
            augma_error_info(&e, "ERR_NET_CONFIG", _("device.procinfo.apply1"),
                             _("device.procinfo.apply2"), "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
        if (p->net_dns[0] && !valid_ipv4(p->net_dns)) {
            AugmaError e;
            augma_error_info(&e, "ERR_NET_CONFIG", _("device.procinfo.apply3"),
                             _("device.procinfo.apply2"), "");
            if (cb) cb(ud, id, false, &e, e.why);
            return;
        }
    }

    FILE *f = fopen(NETWORK_CONF_PATH, "w");
    if (!f) {
        AugmaError e;
        char detail[256];
        snprintf(detail, sizeof(detail), _("device.procinfo.file_write_failed"), NETWORK_CONF_PATH);
        augma_error_info(&e, "ERR_NET_WRITE", _("device.procinfo.network_write_failed"),
                         detail, "");
        if (cb) cb(ud, id, false, &e, e.why);
        return;
    }
    fprintf(f, "[Match]\nName=eth0\n\n[Network]\n");
    if (p->net_mode == 0) {
        fprintf(f, "DHCP=yes\n");
    } else {
        fprintf(f, "Address=%s\n", p->net_addr);
        if (p->net_gw[0]) fprintf(f, "Gateway=%s\n", p->net_gw);
        if (p->net_dns[0]) fprintf(f, "DNS=%s\n", p->net_dns);
    }
    fclose(f);

    if (p->net_mode == 1 && p->net_dns[0]) {
        FILE *rf = fopen(RESOLV_CONF_PATH, "w");
        if (rf) {
            fprintf(rf, "nameserver %s\n", p->net_dns);
            fclose(rf);
        }
    }

    ProcInfoCmdJob *j = calloc(1, sizeof(*j));
    if (!j) return;
    j->dev = p;
    augma_strlcpy(j->id, id, sizeof(j->id));
    augma_strlcpy(j->cmd, "networkctl reload >/dev/null 2>&1 && networkctl reconfigure eth0 >/dev/null 2>&1", sizeof(j->cmd));
    augma_strlcpy(j->ok_msg, p->net_mode == 0 ? _("device.procinfo.apply6") : _("device.procinfo.apply7"), sizeof(j->ok_msg));
    j->cb = cb;
    j->ud = ud;
    if (cb) cb(ud, id, true, NULL, _("device.procinfo.apply8"));
    if (p->host && p->host->worker) {
        augma_worker_submit(p->host->worker, procinfo_cmd_run, procinfo_cmd_done, j);
    } else {
        procinfo_cmd_run(j);
        procinfo_cmd_done(j);
    }
}

static void pi_refresh(void *self) {
    refresh_procinfo(self);
}

static AugmaDeviceModule *pi_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)cfg; (void)err;
    ProcInfoDev *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->base.ops = &augma_devmod_procinfo;
    p->host = h;

    augma_strlcpy(p->net_opts[0].id, "dhcp", 32);
    augma_strlcpy(p->net_opts[0].label, _("device.procinfo.apply9"), 48);
    augma_strlcpy(p->net_opts[1].id, "static", 32);
    augma_strlcpy(p->net_opts[1].label, _("device.procinfo.standby0"), 48);

    p->descs[0] = (AugmaSettingDesc){
        .id = "procinfo.net_sys",
        .label = NI_("device.procinfo.link_down01"),
        .hint = NI_("device.procinfo.link_down02"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_HIDDEN,
        .order = 50,
    };
    p->descs[1] = (AugmaSettingDesc){
        .id = "procinfo.alsa",
        .label = NI_("device.procinfo.link_down03"),
        .hint = NI_("device.procinfo.link_down04"),
        .category = AUGMA_CAT_DISPLAY,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 130,
    };
    p->descs[2] = (AugmaSettingDesc){
        .id = "net.status",
        .label = NI_("device.procinfo.link_down05"),
        .hint = NI_("device.procinfo.link_down06"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 10,
    };
    p->descs[3] = (AugmaSettingDesc){
        .id = "net.mode",
        .label = NI_("device.procinfo.link_down07"),
        .hint = NI_("device.procinfo.link_down08"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_ENUM,
        .order = 20,
        .options = p->net_opts,
        .n_options = 2,
    };
    p->descs[4] = (AugmaSettingDesc){
        .id = "net.address",
        .label = NI_("device.procinfo.link_down09"),
        .hint = NI_("device.procinfo.link_down10"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_TEXT,
        .order = 30,
    };
    p->descs[5] = (AugmaSettingDesc){
        .id = "net.gateway",
        .label = NI_("device.procinfo.link_down11"),
        .hint = NI_("device.procinfo.link_down12"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_TEXT,
        .order = 40,
    };
    p->descs[6] = (AugmaSettingDesc){
        .id = "net.dns",
        .label = NI_("device.procinfo.link_down13"),
        .hint = NI_("device.procinfo.link_down14"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_TEXT,
        .order = 50,
    };
    p->descs[7] = (AugmaSettingDesc){
        .id = "net.apply",
        .label = NI_("device.procinfo.link_down15"),
        .hint = NI_("device.procinfo.link_down16"),
        .category = AUGMA_CAT_NETWORK,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER,
        .order = 60,
    };
    p->descs[8] = (AugmaSettingDesc){
        .id = "procinfo.standby",
        .label = NI_("device.procinfo.link_down17"),
        .hint = NI_("device.procinfo.link_down18"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_VOLATILE,
        .order = 85,
    };
    p->descs[9] = (AugmaSettingDesc){
        .id = "procinfo.reboot",
        .label = NI_("device.procinfo.link_down19"),
        .hint = NI_("device.procinfo.link_down20"),
        .category = AUGMA_CAT_SYSTEM,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_DANGER,
        .order = 90,
    };
    p->descs[10] = (AugmaSettingDesc){
        .id = "procinfo.adb",
        .label = NI_("device.procinfo.link_down21"),
        .hint = NI_("device.procinfo.link_down22"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_TOGGLE,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_HIDDEN,
        .order = 30,
    };
    p->descs[11] = (AugmaSettingDesc){
        .id = "procinfo.tty",
        .label = NI_("device.procinfo.link_down23"),
        .hint = NI_("device.procinfo.link_down24"),
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_VOLATILE | AUGMA_SETTING_F_CONFIRM | AUGMA_SETTING_F_HIDDEN,
        .order = 35,
    };
    p->descs[12] = (AugmaSettingDesc){
        .id = "procinfo.debug_unlock",
        .label = "Debug Unlock",
        .category = AUGMA_CAT_ABOUT,
        .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_HIDDEN,
        .order = 36,
    };

    p->provider = (AugmaSettingsProvider){
        .name = "procinfo",
        .self = p,
        .count = pi_count,
        .describe = pi_describe,
        .get = pi_get,
        .set = pi_set,
        .invoke = pi_invoke,
        .refresh = pi_refresh,
    };
    refresh_procinfo(p);
    return &p->base;
}

static void pi_destroy(AugmaDeviceModule *m) { free(m); }
static const AugmaSettingsProvider *pi_settings(AugmaDeviceModule *m) {
    return &((ProcInfoDev *)m)->provider;
}
static size_t pi_summary(AugmaDeviceModule *m, char out[][64], size_t max) {
    (void)m; (void)out; (void)max;
    return 0;
}

const AugmaDeviceModuleOps augma_devmod_procinfo = {
    .name = "procinfo",
    .create = pi_create,
    .destroy = pi_destroy,
    .settings = pi_settings,
    .summary = pi_summary,
};
