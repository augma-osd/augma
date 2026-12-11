#include "core/errors.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *code;
    const char *what_ja;
    const char *why_ja;
    const char *next_ja;
    const char *what_en;
    const char *why_en;
    const char *next_en;
} ErrorTemplate;

static const ErrorTemplate ERROR_TABLE[] = {
    { "ERR_OTA_INTERNAL", "システム更新に失敗しました", "更新処理を実行できませんでした。", "設定を確認して再試行してください", "System update failed", "The update operation could not be completed.", "Check settings and retry" },
    { "ERR_OTA_CONFIG", "更新を開始できません", "更新先またはバックエンドが設定されていません。", "システムの更新設定を確認してください", "Update unavailable", "The update source or backend is not configured.", "Check system update configuration" },
    { "ERR_OTA_MANIFEST_DOWNLOAD", "更新を確認できません", "更新情報を取得できませんでした。", "ネットワークを確認して再試行してください", "Update check failed", "Could not download update information.", "Check the network and retry" },
    { "ERR_OTA_SIGNATURE", "更新を検証できません", "更新情報の署名が正しくありません。", "更新元を確認してください", "Update verification failed", "The update manifest signature is invalid.", "Check the update source" },
    { "ERR_OTA_MANIFEST_INVALID", "更新を確認できません", "更新情報の形式が正しくありません。", "更新元を確認してください", "Update information invalid", "The update manifest is incomplete.", "Check the update source" },
    { "ERR_OTA_IMAGE_DOWNLOAD", "更新をダウンロードできません", "更新データの取得に失敗しました。", "ネットワークを確認して再試行してください", "Update download failed", "Could not download the update.", "Check the network and retry" },
    { "ERR_OTA_IMAGE_HASH", "更新を検証できません", "更新データのハッシュが一致しません。", "更新元を確認して再試行してください", "Update verification failed", "The update data hash does not match.", "Check the update source and retry" },
    { "ERR_OTA_WRITE", "更新を書き込めません", "待機スロットへの書き込みに失敗しました。", "再試行してください", "Update installation failed", "Could not write the inactive slot.", "Retry the update" },
    { "ERR_OTA_SELECT", "更新を適用できません", "次回起動スロットの設定に失敗しました。", "再試行してください", "Update activation failed", "Could not select the next boot slot.", "Retry the update" },
    { "ERR_OTA_CONTROL", "更新設定を変更できません", "バックグラウンドの CPU 制限または自動確認を設定できません。", "更新画面で続行するか設定を確認してください", "Update setting failed", "Could not configure the background CPU limit or automatic checks.", "Continue on the update screen or check settings" },
    {
        AUGMA_ERR_TUNER_UNREACHABLE,
        "チューナーサーバーに接続できません",
        "Mirakurun サーバー (%s) への接続がタイムアウトしました。サーバーが停止しているか、ネットワークを確認してください。",
        "[ホーム] > チューナー で接続先を確認するか、[決定] で再試行",
        "Tuner Server Unreachable",
        "Connection to tuner server (%s) timed out. Check if the server is running and reachable.",
        "Open [HOME] > Tuner to check endpoint, or press [OK] to retry",
    },
    {
        AUGMA_ERR_TUNER_HTTP,
        "チューナーサーバーがエラーを返しました",
        "チューナーサーバーからエラー応答を受信しました (%s)。サーバー側の状態を確認してください。",
        "[決定] で再試行するか、[ホーム] > チューナー で状態を確認",
        "Tuner Server Error",
        "The tuner server returned an error response (%s). Check server status.",
        "Press [OK] to retry or inspect [HOME] > Tuner",
    },
    {
        AUGMA_ERR_NO_TUNER_AVAILABLE,
        "空きチューナーがありません",
        "すべてのチューナーが使用中または利用不可です (%s)。他の録画や視聴が終了するまでお待ちください。",
        "別の放送波を選択するか、[決定] で再試行",
        "No Tuner Available",
        "All tuners are currently busy or unavailable (%s).",
        "Switch to another band or press [OK] to retry",
    },
    {
        AUGMA_ERR_NO_SIGNAL,
        "放送を受信できません",
        "降雨・降雪などの悪天候により信号が低下しているか、アンテナ接続・放送休止をご確認ください。",
        "[決定] 再試行　[選局] チャンネル変更",
        "No broadcast signal",
        "Signal may be weakened by rain/snow, or check antenna connection and off-air status.",
        "[OK] Retry  [CH] Change channel",
    },
    {
        AUGMA_ERR_SCRAMBLED,
        "番組を視聴できません（スクランブル解除不可）",
        "放送波は受信していますが暗号化を解除できません。未契約の有料チャンネルか、B-CAS / ACAS カードの認識状態をご確認ください。別のチャンネルに切り替えてください。",
        "[選局] チャンネル変更　[ホーム] カード確認",
        "Cannot Decrypt Broadcast",
        "Signal is received, but the broadcast cannot be decrypted. Check subscription status or switch to another channel.",
        "[CH] Change channel  [HOME] Check smartcard",
    },
    {
        AUGMA_ERR_STREAM_OPEN,
        "ストリームを開始できませんでした",
        "選局したチャンネルのストリーム取得に失敗しました (%s)。受信状態またはサーバー設定を確認してください。",
        "[決定] で再試行するか、[選局] で別のチャンネルへ移動",
        "Stream Open Failed",
        "Failed to open the requested broadcast stream (%s).",
        "Press [OK] to retry or [CH+/-] to tune another channel",
    },
    {
        AUGMA_ERR_STREAM_EOF,
        "ストリーム接続が切断されました",
        "チューナーサーバーとの接続が終了しました。",
        "[決定] 再接続　[選局] チャンネル変更",
        "Stream Disconnected",
        "Connection to the tuner server ended.",
        "[OK] Reconnect  [CH] Change channel",
    },
    {
        AUGMA_ERR_TUNER_PREEMPTED,
        "他の接続にチューナーを譲りました",
        "%s が使用を開始したため、このテレビでの視聴を停止しました。",
        "[決定] 再接続を確認　[選局] 別チャンネル　[ホーム] 優先度設定",
        "Tuner Yielded to Another Client",
        "%s took the tuner, so playback on this TV stopped.",
        "[OK] Check reconnect  [CH] Switch channel  [HOME] Priority",
    },
    {
        AUGMA_ERR_STREAM_FORMAT,
        "このストリーム形式は再生できません",
        "選択したチャンネルのストリーム形式に現在のプレイヤーが対応していません (%s)。",
        "対応する放送波を選択するか、サーバー変換設定を確認",
        "Stream Format Unsupported",
        "Current player does not accept this stream format (%s).",
        "Select a supported band or check server transcoder settings",
    },
    {
        AUGMA_ERR_CH_NOT_FOUND,
        "指定したチャンネルが見つかりません",
        "入力されたチャンネル番号 (%s) は現在のチャンネル表に登録されていません。",
        "[番組表] で登録済みチャンネル一覧を確認してください",
        "Channel Not Found",
        "Channel number (%s) is not registered in the channel list.",
        "Press [EPG] to browse available channels",
    },
    {
        AUGMA_ERR_PLAYER_EXIT,
        "再生プロセスが予期せず終了しました",
        "映像プレイヤーがエラー終了し、自動再起動の上限に達しました (%s)。",
        "[決定] で再試行するか、[選局] で別のチャンネルを選局",
        "Playback Stopped Unexpectedly",
        "The media player exited unexpectedly after automatic retries (%s).",
        "Press [OK] to retry or [CH+/-] to switch channel",
    },
    {
        AUGMA_ERR_DEVICE_APPLY,
        "デバイス設定を適用できませんでした",
        "ハードウェア設定の書き込みに失敗しました (%s)。接続機器が対応していないモードの可能性があります。",
        "別の設定値を選択するか、HDMI ケーブル接続を確認",
        "Device Setting Failed",
        "Failed to apply hardware setting (%s). The display may not support this mode.",
        "Choose a different mode or verify HDMI connection",
    },
    {
        AUGMA_ERR_CAS_OFFLINE,
        "ACAS / スマートカードが認識されません",
        "限定受信モジュールまたはカードリーダーにアクセスできません (%s)。",
        "[ホーム] > スマートカード でカード状態を確認・再検出してください",
        "Smartcard / ACAS Offline",
        "Conditional access smartcard or reader is unavailable (%s).",
        "Open [HOME] > Smartcard to inspect status and re-probe",
    },
    {
        AUGMA_ERR_SCAN_FAILED,
        "チャンネルスキャンに失敗しました",
        "スキャン処理中にエラーが発生しました (%s)。チューナー空き状況とアンテナ信号を確認してください。",
        "[ホーム] > チューナー で対象放送波を確認し、再度スキャンを実行",
        "Channel Scan Failed",
        "An error occurred during channel scan (%s). Check tuner availability and antenna signal.",
        "Verify band in [HOME] > Tuner and start the scan again",
    },
    {
        AUGMA_ERR_CONFIG,
        "設定ファイルに問題があります",
        "構成の読み込みまたはバックエンド初期化に失敗しました (%s)。",
        "/etc/augma/config.json とプロファイル設定を確認してください",
        "Configuration Error",
        "Failed to load configuration or initialize backend (%s).",
        "Inspect /etc/augma/config.json and profile settings",
    },
    {
        AUGMA_ERR_PLUGIN_UNAVAILABLE,
        "プラグインを起動できません",
        "プラグインの起動に失敗しました (%s)。",
        "プラグインの状態を確認して再試行してください",
        "Plugin Unavailable",
        "The plugin could not be started (%s).",
        "Check the plugin and retry",
    },
    {
        AUGMA_ERR_DBCAST_PLUGIN_MISSING,
        "データ放送を利用できません",
        "有効なデータ放送プラグインがありません。",
        "プラグインをインストールするか、有効にしてください",
        "Data broadcast unavailable",
        "No data broadcast plugin is installed or enabled.",
        "Install or enable a data broadcast plugin",
    },
    {
        AUGMA_ERR_DBCAST_FEED_UNSUPPORTED,
        "データ放送を利用できません",
        "現在のプレーヤーはデータ放送に対応していません。",
        "対応するプレーヤーを選択してください",
        "Data broadcast unavailable",
        "The current player does not support data broadcast.",
        "Select a compatible player",
    },
    {
        AUGMA_ERR_DBCAST_UNAVAILABLE,
        "データ放送を起動できません",
        "データ放送レンダラーに接続できませんでした (%s)。",
        "サービス状態を確認してから［d］で再試行してください",
        "Data Broadcast Unavailable",
        "Could not connect to the data broadcast renderer (%s).",
        "Check service status and retry",
    },
    {
        AUGMA_ERR_DBCAST_CLOSED,
        "データ放送を終了しました",
        "レンダラーが終了したため通常画面に戻りました (%s)。",
        "必要に応じて再度データ放送を開いてください",
        "Data Broadcast Closed",
        "The data broadcast renderer exited; fullscreen video restored (%s).",
        "Open data broadcast again if needed",
    },
};

static char g_locale[8] = "ja";

void augma_error_set_locale(const char *locale) {
    if (locale && locale[0]) {
        augma_strlcpy(g_locale, locale, sizeof(g_locale));
    }
}

static void utf8_trim_incomplete(char *s) {
    size_t len = strlen(s);
    if (len == 0) return;
    size_t i = len;
    while (i > 0 && ((unsigned char)s[i - 1] & 0xC0) == 0x80) i--;
    if (i == 0) { s[0] = '\0'; return; }
    unsigned char lead = (unsigned char)s[i - 1];
    size_t expect = (lead < 0x80) ? 1 : (lead < 0xE0) ? 2 : (lead < 0xF0) ? 3 : 4;
    if (len - (i - 1) < expect) s[i - 1] = '\0';
}

void augma_error_set(AugmaError *e, const char *code, const char *detail_fmt, ...) {
    if (!e) return;
    memset(e, 0, sizeof(*e));
    if (!code) code = AUGMA_ERR_CONFIG;
    augma_strlcpy(e->code, code, sizeof(e->code));

    if (detail_fmt && detail_fmt[0]) {
        va_list ap;
        va_start(ap, detail_fmt);
        vsnprintf(e->detail, sizeof(e->detail), detail_fmt, ap);
        va_end(ap);
        utf8_trim_incomplete(e->detail);
    }

    const ErrorTemplate *tpl = NULL;
    for (size_t i = 0; i < sizeof(ERROR_TABLE) / sizeof(ERROR_TABLE[0]); i++) {
        if (strcmp(ERROR_TABLE[i].code, code) == 0) {
            tpl = &ERROR_TABLE[i];
            break;
        }
    }

    bool use_en = (strncmp(g_locale, "en", 2) == 0);
    const char *detail = e->detail[0] ? e->detail : "unknown";
    if (tpl) {
        const char *why_tpl = use_en ? tpl->why_en : tpl->why_ja;
        augma_strlcpy(e->what, use_en ? tpl->what_en : tpl->what_ja, sizeof(e->what));
        if (strstr(why_tpl, "%s")) {
            snprintf(e->why, sizeof(e->why), why_tpl, detail);
            utf8_trim_incomplete(e->why);
        } else {
            augma_strlcpy(e->why, why_tpl, sizeof(e->why));
        }
        augma_strlcpy(e->next, use_en ? tpl->next_en : tpl->next_ja, sizeof(e->next));
    } else {
        augma_strlcpy(e->what, use_en ? "System Error" : "システムエラー", sizeof(e->what));
        augma_strlcpy(e->why, detail, sizeof(e->why));
        augma_strlcpy(e->next, use_en ? "Press [OK] to retry or [BACK] to dismiss"
                                      : "[OK] で再試行するか、[BACK] で閉じる", sizeof(e->next));
    }
}

void augma_error_info(AugmaError *e, const char *code, const char *what,
                      const char *why, const char *next) {
    if (!e) return;
    memset(e, 0, sizeof(*e));
    augma_strlcpy(e->code, code ? code : "INFO", sizeof(e->code));
    augma_strlcpy(e->what, what ? what : "", sizeof(e->what));
    augma_strlcpy(e->why, why ? why : "", sizeof(e->why));
    augma_strlcpy(e->next, next ? next : "", sizeof(e->next));
}
