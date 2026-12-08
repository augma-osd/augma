#include "backend/device/device.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    AugmaDeviceModule base;
    AugmaHost *host;
    AugmaSettingsProvider provider;
    AugmaSettingDesc descs[24];
    size_t n_descs;

    AugmaSettingOption mode_opts[4];
    AugmaSettingOption hdr_opts[7];
    AugmaSettingOption bpc_opts[3];
    AugmaSettingOption audio_opts[3];
    AugmaSettingOption net_opts[2];

    int32_t mode_idx;
    int32_t hdr_idx;
    int32_t bpc_idx;
    int32_t hdr_force;
    int32_t audio_idx;
    int32_t net_mode_idx;
    char net_addr[64];
    char net_gw[64];
    char net_dns[64];
    int32_t adb_enabled;
} MockDev;

static size_t md_count(void *self) {
    MockDev *m = self;
    return m->n_descs;
}

static const AugmaSettingDesc *md_describe(void *self, size_t idx) {
    MockDev *m = self;
    if (idx >= m->n_descs) return NULL;
    return &m->descs[idx];
}

static bool md_get(void *self, const char *id, AugmaSettingValue *out) {
    MockDev *m = self;
    memset(out, 0, sizeof(*out));
    out->progress_pct = -1;

    if (strcmp(id, "mock.hdmi.mode") == 0) { out->i = m->mode_idx; return true; }
    if (strcmp(id, "mock.hdmi.hdr_mode") == 0) { out->i = m->hdr_idx; return true; }
    if (strcmp(id, "mock.hdmi.bpc") == 0) { out->i = m->bpc_idx; return true; }
    if (strcmp(id, "mock.hdmi.hdr_force") == 0) { out->i = m->hdr_force; return true; }
    if (strcmp(id, "mock.hdmi.safe_reset") == 0) {
        augma_strlcpy(out->text, "1080p SDR リセット", sizeof(out->text));
        out->style = AUGMA_BADGE_WARN;
        return true;
    }
    if (strcmp(id, "mock.hdmi.link") == 0) {
        augma_strlcpy(out->text, "HPD 1 • TMDS 594.0 MHz • PQ/HLG/10bit", sizeof(out->text));
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "mock.audio.sink") == 0) { out->i = m->audio_idx; return true; }
    if (strcmp(id, "mock.audio.format") == 0) {
        augma_strlcpy(out->text, "PCM Stereo 48kHz / 24-bit", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "mock.audio.alsa") == 0) {
        augma_strlcpy(out->text, "hw:0,0 (HDMI Digital Audio) • Active", sizeof(out->text));
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "mock.pcsc.service") == 0) {
        augma_strlcpy(out->text, "pcscd active (v1.9.9)", sizeof(out->text));
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "mock.pcsc.reader") == 0) {
        augma_strlcpy(out->text, "Built-in ACAS Smartcard Reader 00 00", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "mock.pcsc.card") == 0) {
        augma_strlcpy(out->text, "ACAS 認識済 • 0000-2048-9104-XXXX", sizeof(out->text));
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "mock.pcsc.reprobe") == 0) {
        augma_strlcpy(out->text, "カード再検出 / RE-PROBE", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "mock.sys.net") == 0) {
        augma_strlcpy(out->text, "192.0.2.10 • up 3d 14h • RAM 412/1024 MiB", sizeof(out->text));
        return true;
    }
    if (strcmp(id, "mock.sys.adb") == 0) { out->i = m->adb_enabled; return true; }
    if (strcmp(id, "mock.net.status") == 0) {
        augma_strlcpy(out->text, "UP • 192.0.2.10/24 (eth0)", sizeof(out->text));
        out->style = AUGMA_BADGE_OK;
        return true;
    }
    if (strcmp(id, "mock.net.mode") == 0) { out->i = m->net_mode_idx; return true; }
    if (strcmp(id, "mock.net.address") == 0) { augma_strlcpy(out->text, m->net_addr, sizeof(out->text)); return true; }
    if (strcmp(id, "mock.net.gateway") == 0) { augma_strlcpy(out->text, m->net_gw, sizeof(out->text)); return true; }
    if (strcmp(id, "mock.net.dns") == 0) { augma_strlcpy(out->text, m->net_dns, sizeof(out->text)); return true; }
    if (strcmp(id, "mock.net.apply") == 0) {
        augma_strlcpy(out->text, "適用 / APPLY", sizeof(out->text));
        return true;
    }
    return false;
}

static void md_set(void *self, const char *id, const AugmaSettingValue *v,
                   AugmaSettingResultCb cb, void *ud) {
    MockDev *m = self;
    if (strcmp(id, "mock.hdmi.mode") == 0) m->mode_idx = v->i;
    else if (strcmp(id, "mock.hdmi.hdr_mode") == 0) m->hdr_idx = v->i;
    else if (strcmp(id, "mock.hdmi.bpc") == 0) m->bpc_idx = v->i;
    else if (strcmp(id, "mock.hdmi.hdr_force") == 0) m->hdr_force = v->i ? 1 : 0;
    else if (strcmp(id, "mock.audio.sink") == 0) m->audio_idx = v->i;
    else if (strcmp(id, "mock.net.mode") == 0) m->net_mode_idx = v->i ? 1 : 0;
    else if (strcmp(id, "mock.net.address") == 0) augma_strlcpy(m->net_addr, v->text, sizeof(m->net_addr));
    else if (strcmp(id, "mock.net.gateway") == 0) augma_strlcpy(m->net_gw, v->text, sizeof(m->net_gw));
    else if (strcmp(id, "mock.net.dns") == 0) augma_strlcpy(m->net_dns, v->text, sizeof(m->net_dns));
    else if (strcmp(id, "mock.sys.adb") == 0) m->adb_enabled = v->i ? 1 : 0;
    if (m->host && m->host->emit) m->host->emit(m->host, AUGMA_EV_STATUS_CHANGED, NULL);
    if (cb) cb(ud, id, true, NULL, "設定を適用しました");
}

static void md_invoke(void *self, const char *id, AugmaSettingResultCb cb, void *ud) {
    MockDev *m = self;
    if (strcmp(id, "mock.hdmi.safe_reset") == 0) {
        m->mode_idx = 2;
        m->hdr_idx = 1;
        m->bpc_idx = 2;
        if (cb) cb(ud, id, true, NULL, "HDMI出力を 1080p SDR にリセットしました");
        return;
    }
    if (strcmp(id, "mock.pcsc.reprobe") == 0) {
        if (cb) cb(ud, id, true, NULL, "ACAS カードを正常に再検出しました");
        return;
    }
    if (strcmp(id, "mock.net.apply") == 0) {
        if (cb) cb(ud, id, true, NULL, m->net_mode_idx == 0 ? "DHCP 設定を適用しました" : "固定 IP 設定を適用しました");
        return;
    }
    if (cb) cb(ud, id, false, NULL, "実行できませんでした");
}

static AugmaDeviceModule *md_create(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    (void)cfg;
    (void)err;
    MockDev *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->base.ops = &augma_devmod_mock;
    m->host = h;

    const char *modes[4] = { "3840x2160p60", "3840x2160p30", "1920x1080p60", "1280x720p60" };
    for (int i = 0; i < 4; i++) {
        augma_strlcpy(m->mode_opts[i].id, modes[i], 32);
        augma_strlcpy(m->mode_opts[i].label, modes[i], 48);
    }

    const char *hdr_ids[7] = { "auto", "off", "hlg2hdr10", "hlg2sdr", "pq2sdr", "hlg", "pq" };
    const char *hdr_lbl[7] = { "Auto (HLG→HDR10)", "SDR (Off)", "HDR10 (HLG→PQ)",
                               "SDR (HLG→SDR)", "SDR (PQ→SDR)", "HLG Native", "PQ Native" };
    for (int i = 0; i < 7; i++) {
        augma_strlcpy(m->hdr_opts[i].id, hdr_ids[i], 32);
        augma_strlcpy(m->hdr_opts[i].label, hdr_lbl[i], 48);
    }

    const char *bpc_ids[3] = { "auto", "10", "8" };
    const char *bpc_lbl[3] = { "Auto (10-bit)", "10-bit Deep Color", "8-bit" };
    for (int i = 0; i < 3; i++) {
        augma_strlcpy(m->bpc_opts[i].id, bpc_ids[i], 32);
        augma_strlcpy(m->bpc_opts[i].label, bpc_lbl[i], 48);
    }

    const char *aud_ids[3] = { "hdmi", "spdif", "i2s" };
    const char *aud_lbl[3] = { "HDMI Digital", "Optical S/PDIF", "I2S Line Out" };
    for (int i = 0; i < 3; i++) {
        augma_strlcpy(m->audio_opts[i].id, aud_ids[i], 32);
        augma_strlcpy(m->audio_opts[i].label, aud_lbl[i], 48);
    }

    const char *net_ids[2] = { "dhcp", "static" };
    const char *net_lbl[2] = { "DHCP (自動取得)", "Static (固定 IP)" };
    for (int i = 0; i < 2; i++) {
        augma_strlcpy(m->net_opts[i].id, net_ids[i], 32);
        augma_strlcpy(m->net_opts[i].label, net_lbl[i], 48);
    }

    m->mode_idx = 0;
    m->hdr_idx = 2; /* HDR10 (HLG->PQ) */
    m->bpc_idx = 0; /* Auto (10-bit) */
    m->hdr_force = 0;
    m->audio_idx = 0;
    m->net_mode_idx = 0;
    augma_strlcpy(m->net_addr, "192.0.2.10/24", sizeof(m->net_addr));
    augma_strlcpy(m->net_gw, "192.0.2.1", sizeof(m->net_gw));
    augma_strlcpy(m->net_dns, "1.1.1.1", sizeof(m->net_dns));

    size_t i = 0;
    /* PICTURE / HDMI */
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.mode", .label = "HDMI 解像度・リフレッシュ",
        .hint = "接続ディスプレイの EDID 対応モード",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .order = 10,
        .options = m->mode_opts, .n_options = 4,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.hdr_mode", .label = "HDR 出力変換モード",
        .hint = "BS4K HLG 信号の HDR10 / SDR 出力方式",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .order = 20,
        .options = m->hdr_opts, .n_options = 7,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.bpc", .label = "色深度 (Color Depth)",
        .hint = "HDMI 出力ビット深度 (8/10-bit)",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .order = 30,
        .options = m->bpc_opts, .n_options = 3,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.hdr_force", .label = "HDR 強制出力 (Force HDR)",
        .hint = "EDID に関係なく HDR InfoFrame を送出",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_TOGGLE, .order = 40,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.safe_reset", .label = "HDMI 出力リセット",
        .hint = "1080p60 / SDR / 8-bit 安全モードへ復帰",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_DANGER,
        .order = 50, .hotkey = ACT_OUTPUT_RESET,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.hdmi.link", .label = "Sink Link & EDID",
        .hint = "HPD / TMDS クロック / 対応 HDR 規格",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE, .order = 60,
    };

    /* AUDIO (merged into VIDEO & AUDIO) */
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.audio.sink", .label = "音声出力先 (Audio Sink)",
        .hint = "出力インターフェース切替",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_ENUM, .order = 110,
        .options = m->audio_opts, .n_options = 3,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.audio.format", .label = "出力フォーマット",
        .hint = "現在のデコード出力形式",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_INFO, .order = 120,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.audio.alsa", .label = "ALSA デバイス状態",
        .hint = "カーネル音声デバイスステータス",
        .category = AUGMA_CAT_DISPLAY, .type = AUGMA_SET_INFO, .order = 130,
    };

    /* NETWORK */
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.status", .label = "接続状態 (eth0)",
        .hint = "現在のリンク状態と IP アドレス",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_INFO, .order = 10,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.mode", .label = "IP 設定方式 (Mode)",
        .hint = "DHCP 自動取得または固定 IP",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_ENUM, .order = 20,
        .options = m->net_opts, .n_options = 2,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.address", .label = "IP アドレス / CIDR",
        .hint = "固定 IP 設定時に使用 (例: 192.0.2.10/24)",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_TEXT, .order = 30,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.gateway", .label = "ゲートウェイ (Gateway)",
        .hint = "デフォルトゲートウェイ IPv4",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_TEXT, .order = 40,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.dns", .label = "DNS サーバー",
        .hint = "名前解決用 DNS サーバー",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_TEXT, .order = 50,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.net.apply", .label = "ネットワーク設定を適用",
        .hint = "設定を保存してインターフェースを再構成",
        .category = AUGMA_CAT_NETWORK, .type = AUGMA_SET_ACTION,
        .flags = AUGMA_SETTING_F_CONFIRM, .order = 60,
    };

    /* Smartcard diagnostics */
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.pcsc.service", .label = "PC/SC デーモン状態",
        .hint = "pcscd サービス接続",
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO, .order = 100,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.pcsc.reader", .label = "カードリーダー",
        .hint = "検出されたスマートカードリーダー",
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO, .order = 110,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.pcsc.card", .label = "ACAS カード状態 & ID",
        .hint = "限定受信チップ認識状況",
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_VOLATILE, .order = 120,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.pcsc.reprobe", .label = "カード再検出",
        .hint = "リーダーのカード状態を即時再スキャン",
        .category = AUGMA_CAT_TUNER, .type = AUGMA_SET_ACTION, .order = 130,
    };

    /* SYSTEM */
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.sys.net", .label = "ネットワーク・稼働時間",
        .hint = "IP アドレス / Uptime / メモリ使用量",
        .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_INFO,
        .flags = AUGMA_SETTING_F_HIDDEN, .order = 50,
    };
    m->descs[i++] = (AugmaSettingDesc){
        .id = "mock.sys.adb", .label = "ADB デバッグ (adbd)",
        .hint = "ネットワーク経由の ADB 接続 (TCP 5555)",
        .category = AUGMA_CAT_SYSTEM, .type = AUGMA_SET_TOGGLE,
        .order = 80,
    };
    m->n_descs = i;

    m->provider = (AugmaSettingsProvider){
        .name = "mock-device",
        .self = m,
        .count = md_count,
        .describe = md_describe,
        .get = md_get,
        .set = md_set,
        .invoke = md_invoke,
    };
    return &m->base;
}

static void md_destroy(AugmaDeviceModule *m) {
    free(m);
}

static const AugmaSettingsProvider *md_settings(AugmaDeviceModule *m) {
    MockDev *md = (MockDev *)m;
    return md ? &md->provider : NULL;
}

static size_t md_badges(AugmaDeviceModule *m, AugmaBadge *out, size_t max) {
    (void)m;
    size_t n = 0;
    if (n < max) { augma_strlcpy(out[n].label, "4K60", 24); out[n].style = AUGMA_BADGE_ACCENT; n++; }
    if (n < max) { augma_strlcpy(out[n].label, "HDR10 HLG→PQ", 24); out[n].style = AUGMA_BADGE_ACCENT; n++; }
    if (n < max) { augma_strlcpy(out[n].label, "10-BIT", 24); out[n].style = AUGMA_BADGE_NEUTRAL; n++; }
    if (n < max) { augma_strlcpy(out[n].label, "ACAS OK", 24); out[n].style = AUGMA_BADGE_OK; n++; }
    return n;
}

static size_t md_summary(AugmaDeviceModule *m, char out[][64], size_t max) {
    (void)m;
    if (!out || max == 0) return 0;
    augma_strlcpy(out[0], "Audio: HDMI PCM 48kHz", 64);
    return 1;
}

const AugmaDeviceModuleOps augma_devmod_mock = {
    .name = "mock",
    .create = md_create,
    .destroy = md_destroy,
    .settings = md_settings,
    .badges = md_badges,
    .summary = md_summary,
};
