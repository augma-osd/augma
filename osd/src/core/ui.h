#pragma once
#include "core/model.h"
#include "core/tuner_hotplug.h"
#include "core/types.h"
#include "core/view.h"

typedef struct {
    void (*tune)(void *ud, uint64_t service);
    void (*tune_force)(void *ud, uint64_t service, int32_t priority);
    void (*standby)(void *ud, bool on);
    void (*confirm_setting)(void *ud, bool keep);
    void (*want_programs)(void *ud, uint64_t service);
    void (*want_program_window)(void *ud, const uint64_t *services, size_t count);
    void (*setting_set)(void *ud, const char *id, const AugmaSettingValue *v);
    void (*setting_invoke)(void *ud, const char *id);
    void (*ota_close)(void *ud);
    void (*settings_visible)(void *ud, AugmaSettingCategory cat, bool visible);
    void (*retry)(void *ud);
    void (*cancel_startup)(void *ud);
    void (*volume_step)(void *ud, int32_t delta);
    void (*volume_toggle_mute)(void *ud);
    void (*audio_next)(void *ud);
    void (*scan_wizard_start)(void *ud, const char *band, int adapter_idx);
    void (*scan_wizard_stop)(void *ud);
    void (*scan_wizard_toggle_tuner)(void *ud, const char *tuner_name);
    void (*scan_wizard_toggle_pin)(void *ud, const char *tuner_name);
    void (*scan_wizard_toggle_hide)(void *ud, uint64_t service_id);
    void (*scan_wizard_close)(void *ud);
    void (*scan_wizard_start_tv)(void *ud);
} AugmaUiIntents;

typedef struct {
    int32_t splash_timeout_ms;   /* 1500; 0 = disabled */
    int32_t banner_timeout_ms;   /* 4000; 0 = never auto-hide */
    int32_t zap_timeout_ms;      /* numeric-only profiles: 1800 */
    int32_t direct_timeout_ms;   /* 3桁入力 per-digit timeout: 3500 */
    int32_t alert_timeout_ms;    /* 3500 for info; errors stay until BACK/OK or next success */
    int32_t volume_timeout_ms;   /* 2500 for volume OSD */
    int32_t repeat_hz;           /* 12 */
    bool transitions;            /* true = 160ms fade-in; false = instant crisp appear (embedded) */
    const char *power_action;    /* "standby" | "none" */
    const char *zap_mode;        /* "jp12" | "digits" */
    bool zap_mode_explicit;
    const char *color_bands[4];  /* BLUE, RED, GREEN, YELLOW */
} AugmaUiConfig;

typedef struct AugmaUi AugmaUi;

AugmaUi *augma_ui_new(const AugmaUiConfig *cfg, const AugmaUiIntents *in, void *ud);
void     augma_ui_free(AugmaUi *ui);
void     augma_ui_set_config(AugmaUi *ui, const AugmaUiConfig *cfg);

void     augma_ui_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, bool is_repeat, int64_t now_ms);
bool     augma_ui_handle_text_key(AugmaUi *ui, uint32_t evdev_key, bool shift);
void     augma_ui_tick(AugmaUi *ui, const AugmaModel *m, int64_t now_ms);
int64_t  augma_ui_next_deadline(const AugmaUi *ui);
void     augma_ui_show_alert(AugmaUi *ui, const AugmaError *e, bool is_error, int64_t now_ms);
void     augma_ui_clear_error_alert(AugmaUi *ui);
void     augma_ui_show_volume(AugmaUi *ui, int64_t now_ms);
void     augma_ui_show_receiver_volume(AugmaUi *ui, int status, int64_t now_ms);
void     augma_ui_show_banner(AugmaUi *ui, int64_t now_ms);
void     augma_ui_show_splash(AugmaUi *ui, int64_t now_ms);
void     augma_ui_start_standby(AugmaUi *ui, int64_t now_ms);
void     augma_ui_confirm_setting(AugmaUi *ui, bool pending, int64_t now_ms);
void     augma_ui_hold_splash(AugmaUi *ui, bool hold, int64_t now_ms);
void     augma_ui_show_about(AugmaUi *ui, int64_t now_ms);
void     augma_ui_show_ota(AugmaUi *ui, int64_t now_ms);
void     augma_ui_ota_background(AugmaUi *ui, int64_t now_ms);
void     augma_ui_show_conflict(AugmaUi *ui, uint64_t target_service,
                                const AugmaTunePreflight *pf,
                                int64_t now_ms);
void     augma_ui_show_scan_wizard(AugmaUi *ui, const char *tuner_summary,
                                   const char *band, int64_t now_ms);
void     augma_ui_enter_scan_wizard_tab(AugmaUi *ui, const AugmaModel *m, size_t tab);
void     augma_ui_update_scan_wizard(AugmaUi *ui, bool scanning, bool completed,
                                     int32_t pct, int32_t eta_s,
                                     int32_t locked_count, int32_t added_count,
                                     const char *current_ch,
                                     const AugmaScanChannelEntry *items,
                                     size_t n_items);
void     augma_ui_set_scan_wizard_sync(AugmaUi *ui, bool syncing,
                                       const char *status_text,
                                       int32_t pct, int32_t eta_s);
void     augma_ui_set_scan_wizard_error(AugmaUi *ui, const char *error_msg);
void     augma_ui_set_scan_wizard_tuners(AugmaUi *ui,
                                         const AugmaTunerEntry *tuners,
                                         size_t n_tuners);
bool     augma_ui_is_scan_wizard_open(const AugmaUi *ui);
void     augma_ui_set_easter_egg(AugmaUi *ui, bool on);
void     augma_ui_build_view(const AugmaUi *ui, const AugmaModel *m, int64_t wall_ms,
                             int64_t mono_ms, AugmaView *out);
void     augma_ui_build_tools_view(const AugmaUi *ui, const AugmaModel *m, AugmaView *out);
void     augma_ui_build_settings_view(const AugmaUi *ui, const AugmaModel *m, AugmaView *out);
void     augma_ui_bump_serial(AugmaUi *ui);
bool     augma_ui_is_menu_open(const AugmaUi *ui);
AugmaScreen augma_ui_screen(const AugmaUi *ui);
bool     augma_ui_is_confirming_setting(const AugmaUi *ui);
void     augma_ui_dismiss_overlay(AugmaUi *ui, const AugmaModel *m, int64_t now_ms);
