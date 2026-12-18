#include "core/i18n.h"
#include "backend/device/device.h"
#include "core/log.h"
#include "util/json_util.h"
#include <winscard.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    bool destroyed;
    bool probe_inflight;

    char reader_match[64];
    bool daemon_ok;
    bool card_present;
    bool acas_reader;
    char service_text[96];
    char reader_text[96];
    char card_text[96];
    char acas_number[32];

    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[5];
} PcscDev;

typedef struct {
    PcscDev *dev;
    AugmaSettingResultCb cb;
    void *ud;
    char setting_id[64];

    bool daemon_ok;
    bool card_present;
    char service_text[96];
    char reader_text[96];
    char card_text[96];
    char acas_number[32];
} PcscJob;

static bool read_acas_number(SCARDCONTEXT ctx, const char *reader, char out[32]) {
    SCARDHANDLE card;
    DWORD proto;
    if (SCardConnect(ctx, reader, SCARD_SHARE_SHARED, SCARD_PROTOCOL_T1,
                     &card, &proto) != SCARD_S_SUCCESS) return false;

    const uint8_t command[] = { 0x90, 0x32, 0x00, 0x01, 0x00 };
    uint8_t response[258];
    DWORD len = sizeof(response);
    LONG rv = SCardTransmit(card, SCARD_PCI_T1, command, sizeof(command),
                            NULL, response, &len);
    SCardDisconnect(card, SCARD_LEAVE_CARD);
    if (rv != SCARD_S_SUCCESS || len < 19 || response[4] != 0x21 ||
        response[5] != 0 || response[6] == 0 ||
        response[len - 2] != 0x90 || response[len - 1] != 0) return false;

    /* The first Card ID record has a two-byte header and a 48-bit ID. */
    uint64_t id = 0;
    for (size_t i = 9; i < 15; i++) id = (id << 8) | response[i];
    unsigned checksum = (uint16_t)(id >> 32) ^ (uint16_t)(id >> 16) ^ (uint16_t)id;
    char digits[21];
    snprintf(digits, sizeof(digits), "%015" PRIu64 "%05u", id, checksum);
    snprintf(out, 32, "%.4s %.4s %.4s %.4s %.4s",
             digits, digits + 4, digits + 8, digits + 12, digits + 16);
    return true;
}

static void pcsc_probe_run(void *arg) {
    PcscJob *j = arg;
    SCARDCONTEXT ctx = 0;
    LONG rv = SCardEstablishContext(SCARD_SCOPE_SYSTEM, NULL, NULL, &ctx);
    if (rv != SCARD_S_SUCCESS) {
        j->daemon_ok = false;
        j->card_present = false;
        snprintf(j->service_text, sizeof(j->service_text), _("device.pcsc.service_error"), (unsigned long)rv);
        augma_strlcpy(j->reader_text, _("device.pcsc.reader_undetected"), sizeof(j->reader_text));
        augma_strlcpy(j->card_text, _("device.pcsc.unconfirmed"), sizeof(j->card_text));
        return;
    }

    j->daemon_ok = true;
    augma_strlcpy(j->service_text, "pcscd active", sizeof(j->service_text));

    DWORD len = 0;
    rv = SCardListReaders(ctx, NULL, NULL, &len);
    if (rv != SCARD_S_SUCCESS || len <= 1) {
        augma_strlcpy(j->reader_text, _("device.pcsc.reader_missing"), sizeof(j->reader_text));
        augma_strlcpy(j->card_text, _("device.pcsc.card_missing"), sizeof(j->card_text));
        SCardReleaseContext(ctx);
        return;
    }

    char *readers = calloc(1, len + 2);
    if (!readers || SCardListReaders(ctx, NULL, readers, &len) != SCARD_S_SUCCESS) {
        free(readers);
        SCardReleaseContext(ctx);
        return;
    }

    const char *chosen = readers;
    if (j->dev->reader_match[0]) {
        for (const char *p = readers; *p; p += strlen(p) + 1) {
            if (strstr(p, j->dev->reader_match)) {
                chosen = p;
                break;
            }
        }
    }
    augma_strlcpy(j->reader_text, chosen, sizeof(j->reader_text));

    SCARD_READERSTATE st;
    memset(&st, 0, sizeof(st));
    st.szReader = chosen;
    st.dwCurrentState = SCARD_STATE_UNAWARE;
    rv = SCardGetStatusChange(ctx, 0, &st, 1);
    if (rv == SCARD_S_SUCCESS && (st.dwEventState & SCARD_STATE_PRESENT)) {
        j->card_present = true;
        char atr[64] = {0};
        size_t pos = 0;
        for (DWORD i = 0; i < st.cbAtr && i < 12 && pos + 3 < sizeof(atr); i++) {
            pos += (size_t)snprintf(atr + pos, sizeof(atr) - pos, "%02X", st.rgbAtr[i]);
        }
        snprintf(j->card_text, sizeof(j->card_text), _("device.pcsc.card_inserted"), atr[0] ? atr : "--");
        if (j->dev->acas_reader && strstr(chosen, "ACAS")) {
            if (!j->cb && strcmp(chosen, j->dev->reader_text) == 0 &&
                j->dev->acas_number[0]) {
                augma_strlcpy(j->acas_number, j->dev->acas_number, sizeof(j->acas_number));
            } else if (!read_acas_number(ctx, chosen, j->acas_number)) {
                augma_strlcpy(j->acas_number, _("device.pcsc.acas_unavailable"), sizeof(j->acas_number));
            }
        }
    } else {
        j->card_present = false;
        augma_strlcpy(j->card_text, _("device.pcsc.card_not_inserted"), sizeof(j->card_text));
    }

    free(readers);
    SCardReleaseContext(ctx);
}

static void pcsc_probe_done(void *arg) {
    PcscJob *j = arg;
    PcscDev *d = j->dev;
    d->probe_inflight = false;
    if (!d->destroyed) {
        d->daemon_ok = j->daemon_ok;
        d->card_present = j->card_present;
        augma_strlcpy(d->service_text, j->service_text, sizeof(d->service_text));
        augma_strlcpy(d->reader_text, j->reader_text, sizeof(d->reader_text));
        augma_strlcpy(d->card_text, j->card_text, sizeof(d->card_text));
        augma_strlcpy(d->acas_number, j->acas_number, sizeof(d->acas_number));
        if (d->host && d->host->emit) d->host->emit(d->host, AUGMA_EV_STATUS_CHANGED, NULL);
        if (j->cb) {
            j->cb(j->ud, j->setting_id, d->card_present, NULL,
                  d->card_present ? _("device.pcsc.card_detected") : _("device.pcsc.service_error0"));
        }
    }
    free(j);
}

static void trigger_probe(PcscDev *d, const char *id, AugmaSettingResultCb cb, void *ud) {
    if (!d || d->probe_inflight || !d->host || !d->host->worker) return;
    d->probe_inflight = true;
    PcscJob *j = calloc(1, sizeof(*j));
    if (!j) { d->probe_inflight = false; return; }
    j->dev = d;
    j->cb = cb;
    j->ud = ud;
    if (id) augma_strlcpy(j->setting_id, id, sizeof(j->setting_id));
    augma_worker_submit(d->host->worker, pcsc_probe_run, pcsc_probe_done, j);
}

static size_t ps_count(void *self) { return ((PcscDev *)self)->acas_reader ? 5 : 4; }
static const AugmaSettingDesc *ps_describe(void *self, size_t idx) {
    PcscDev *d = self;
    return idx < ps_count(self) ? &d->descs[idx] : NULL;
}

static bool ps_get(void *self, const char *id, AugmaSettingValue *out) {
    PcscDev *d = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;
    if (strcmp(id, "pcsc.service") == 0) {
        augma_strlcpy(out->text, d->service_text, sizeof(out->text));
        out->style = d->daemon_ok ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "pcsc.reader") == 0) {
        augma_strlcpy(out->text, d->reader_text, sizeof(out->text));
        return true;
    }
    if (strcmp(id, "pcsc.card") == 0) {
        augma_strlcpy(out->text, d->card_text, sizeof(out->text));
        out->style = d->card_present ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "pcsc.acas_number") == 0) {
        augma_strlcpy(out->text, d->acas_number[0] ? d->acas_number : _("device.pcsc.unconfirmed"), sizeof(out->text));
        return true;
    }
    if (strcmp(id, "pcsc.reprobe") == 0) {
        augma_strlcpy(out->text, _("device.pcsc.service_error1"), sizeof(out->text));
        return true;
    }
    return false;
}

static void ps_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    PcscDev *d = self;
    if (strcmp(id, "pcsc.reprobe") == 0) {
        trigger_probe(d, id, cb, ud);
    }
}

static void ps_refresh(void *self) {
    trigger_probe(self, NULL, NULL, NULL);
}

static AugmaDeviceModule *pcsc_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)err;
    PcscDev *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->base.ops = &augma_devmod_pcsc;
    d->host = h;
    augma_strlcpy(d->reader_match, augma_json_get_str(cfg, "reader_match", ""), sizeof(d->reader_match));
    d->acas_reader = strstr(d->reader_match, "ACAS") != NULL;
    augma_strlcpy(d->service_text, _("device.pcsc.service_error2"), sizeof(d->service_text));
    augma_strlcpy(d->reader_text, _("device.pcsc.service_error2"), sizeof(d->reader_text));
    augma_strlcpy(d->card_text, _("device.pcsc.service_error2"), sizeof(d->card_text));

    d->descs[0] = (AugmaSettingDesc){
        .id = "pcsc.service", .label = NI_("device.pcsc.service_error01"),
        .hint = NI_("device.pcsc.service_error02"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO, .order = 100,
    };
    d->descs[1] = (AugmaSettingDesc){
        .id = "pcsc.reader", .label = NI_("device.pcsc.service_error03"),
        .hint = NI_("device.pcsc.service_error04"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO, .order = 110,
    };
    d->descs[2] = (AugmaSettingDesc){
        .id = "pcsc.card", .label = NI_("device.pcsc.service_error05"),
        .hint = NI_("device.pcsc.service_error06"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE, .order = 120,
    };
    d->descs[3] = (AugmaSettingDesc){
        .id = "pcsc.reprobe", .label = NI_("device.pcsc.service_error07"),
        .hint = NI_("device.pcsc.service_error08"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 130,
    };
    d->descs[4] = (AugmaSettingDesc){
        .id = "pcsc.acas_number", .label = NI_("device.pcsc.service_error09"),
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 125,
    };

    d->provider = (AugmaSettingsProvider){
        .name = "pcsc",
        .self = d,
        .count = ps_count,
        .describe = ps_describe,
        .get = ps_get,
        .invoke = ps_invoke,
        .refresh = ps_refresh,
    };

    trigger_probe(d, NULL, NULL, NULL);
    return &d->base;
}

static void pcsc_destroy(AugmaDeviceModule *m) {
    PcscDev *d = (PcscDev *)m;
    if (!d) return;
    d->destroyed = true;
    free(d);
}

static const AugmaSettingsProvider *pcsc_settings(AugmaDeviceModule *m) {
    return &((PcscDev *)m)->provider;
}

static size_t pcsc_badges(AugmaDeviceModule *m, AugmaBadge *out, size_t max) {
    PcscDev *d = (PcscDev *)m;
    if (!out || max == 0) return 0;
    augma_strlcpy(out[0].label, d->card_present ? "ACAS OK" : "ACAS --", 24);
    out[0].style = d->card_present ? AUGMA_BADGE_OK : AUGMA_BADGE_WARN;
    return 1;
}

const AugmaDeviceModuleOps augma_devmod_pcsc = {
    .name = "pcsc",
    .create = pcsc_create,
    .destroy = pcsc_destroy,
    .settings = pcsc_settings,
    .badges = pcsc_badges,
};
