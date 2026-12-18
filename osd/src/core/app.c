#include "core/i18n.h"
#include "core/app.h"
#include "core/tuner_hotplug.h"
#include "plugin/process.h"
#include "broadcast_clock_service.h"
#include "core/endpoints.h"
#include "core/errors.h"
#include "core/log.h"
#include "augma-build-config.h"
#include <libintl.h>
#include <locale.h>
#include "core/registry.h"
#include "core/system.h"
#include "util/json_util.h"
#include <augma/protocol/sideband.h>
#ifdef AUGMA_HAVE_CAPTION
#include "caption/session.h"
#include "caption/media_event.h"
#endif
#include <math.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/vfs.h>
#endif

struct AugmaApp {
    AugmaConfig cfg;
    AugmaPersistedState state;
    const AugmaSystemOps *system_ops;

    AugmaLoop *loop;
    AugmaWorker *worker;
    AugmaHost host;

    AugmaKeymap *keymap;
    AugmaTheme *theme;
    AugmaTvBackend *tv;
    AugmaPlayerRouter *router;
    AugmaProcessPlugins *plugins;
    bool databroadcast_caption_subscribed;
    AugmaDevice *device;
    uint64_t ota_resume_service;
    bool ota_background;
    AugmaLogoCache *logos;
    AugmaSettingsRegistry *settings;
    AugmaCoreSettings *core_settings;
    AugmaClockService *broadcast_clock;
    AugmaStreamTap clock_taps[1];
    AugmaModel model;
    AugmaUi *ui;
#ifdef AUGMA_HAVE_CAPTION
    AugmaCaptionSession *caption;
    uint64_t caption_session_id;
    AugmaSettingsProvider caption_settings;
    AugmaSettingDesc caption_enabled_desc;
    AugmaSettingDesc caption_language_desc;
    AugmaSettingOption caption_options[8];
#endif

    AugmaViewDirtyCb dirty_cb;
    void *dirty_ud;

    int ui_timer_id;
    int poll_timer_id;
    int epg_timer_id;
    int retry_timer_id;
    int retry_attempt;
    bool volatile_visible;
    AugmaSettingCategory volatile_cat;
    bool first_refresh_done;
    bool scan_start_pending;
    bool startup_pending;
    bool startup_timed_out;
    bool skip_startup_autoplay;
    bool standby_active;
    int startup_timer_id;
    int setting_confirm_timer_id;
    bool setting_confirm_candidate;
    const AugmaSettingsProvider *setting_confirm_provider;
    char setting_confirm_id[64];
    AugmaSettingValue setting_confirm_previous;
    AugmaError startup_error;

    /* Preflight / 503 conflict tracking */
    uint64_t pending_tune_service;
    uint32_t preflight_seq;
    bool retried_503_preflight;
    bool had_live_playing;

    bool inline_worker;
    uint32_t tuner_poll_tick;
    bool tuner_refresh_pending;
    bool mirakc_sync_pending;
    bool mirakc_sync_saw_up;
    int64_t mirakc_sync_deadline_ms;
    bool tune_after_scan;
    int scan_last_added;
    int scan_last_locked;
    bool scan_result_pending_notify;
};

static bool root_is_overlayfs(void) {
#ifdef __linux__
    struct statfs fs;
    return statfs("/", &fs) == 0 && (unsigned long)fs.f_type == 0x794c7630UL;
#else
    return false;
#endif
}

static bool reset_remove(const char *path, bool preserve_logos) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR *dir = opendir(path);
    if (!dir) return false;
    struct dirent *entry;
    bool ok = true;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") ||
            (preserve_logos && !strcmp(entry->d_name, "logos"))) continue;
        char child[4096];
        snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        if (!reset_remove(child, false)) { ok = false; break; }
    }
    int saved_errno = errno;
    closedir(dir);
    errno = saved_errno;
    if (!ok) return false;
    return preserve_logos || rmdir(path) == 0;
}

static bool on_factory_reset(void *ud, char *error, size_t error_size) {
    AugmaApp *app = ud;
    augma_tuner_scan_cancel();
    bool scanning;
    do {
        augma_tuner_scan_status(&scanning, NULL, 0, NULL, NULL, NULL, NULL, 0);
        if (scanning) usleep(100000);
    } while (scanning);

    if (app->cfg.startup_mode_nvram &&
        !app->system_ops->set_startup_standby(NULL, app->cfg.state_dir, true)) {
        snprintf(error, error_size, _("app.startup.mode.init_failed"));
        return false;
    }

    pid_t stop = fork();
    if (stop == 0) {
        execl("/bin/systemctl", "systemctl", "stop", "mirakc.service", (char *)NULL);
        _exit(127);
    }
    int stop_status;
    if (stop < 0 || waitpid(stop, &stop_status, 0) < 0 ||
        !WIFEXITED(stop_status) || WEXITSTATUS(stop_status) != 0) {
        snprintf(error, error_size, _("app.mirakc.stop_failed"));
        return false;
    }

    pid_t restore = fork();
    if (restore == 0) {
        execl("/usr/lib/augma/restore-factory", "restore-factory",
              app->cfg.config_path, app->cfg.state_dir, (char *)NULL);
        _exit(127);
    }
    int restore_status;
    if (restore < 0 || waitpid(restore, &restore_status, 0) < 0 ||
        !WIFEXITED(restore_status) || WEXITSTATUS(restore_status) != 0) {
        snprintf(error, error_size, _("app.factory_restore.failed"));
        return false;
    }

    const char *paths[] = { "/etc/udev/rules.d/99-augma-tuners.rules", app->cfg.state_dir,
                            "/var/lib/augma/mirakc",
                            "/var/cache/mirakc/epg/services.json",
                            "/var/cache/mirakc/epg/clocks.json",
                            "/var/cache/mirakc/epg/schedules.json" };
    for (size_t i = 0; i < 6; i++) {
        if (!paths[i][0]) continue;
        if (!reset_remove(paths[i], i == 1)) {
            snprintf(error, error_size, "%.120s: %.100s", paths[i], strerror(errno));
            return false;
        }
    }
    pid_t pid = fork();
    if (pid == 0) {
        execl("/bin/systemctl", "systemctl", "reboot", "--no-block", (char *)NULL);
        _exit(127);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        snprintf(error, error_size, _("app.config.cleared_restart_failed"));
        return false;
    }
    augma_loop_quit(app->loop);
    return true;
}

static uint16_t volume_to_gain_q15(int32_t vol, bool muted) {
    if (muted || vol <= 0) return 0;
    if (vol >= 100) return 32768;
    double db = -45.0 * (1.0 - (double)vol / 100.0);
    double lin = pow(10.0, db / 20.0);
    long q = lround(lin * 32768.0);
    if (q < 1) q = 1;
    if (q > 32768) q = 32768;
    return (uint16_t)q;
}

static void apply_audio_volume(AugmaApp *app, int32_t volume, bool muted, bool persist) {
    if (!app) return;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    app->model.audio_volume = volume;
    app->model.audio_muted = muted;
    if (app->core_settings) {
        augma_core_settings_set_audio(app->core_settings, volume, muted);
    }
    if (app->router) {
        uint16_t gain = volume_to_gain_q15(volume, muted);
        augma_player_router_set_volume(app->router, (uint8_t)volume, muted, gain);
    }
    if (persist && !app->inline_worker) {
        app->state.volume = volume;
        app->state.muted = muted;
        augma_state_save(app->cfg.state_dir, &app->state);
    }
}

static void mark_dirty(AugmaApp *app) {
    if (!app) return;
    if (app->ui && app->plugins) {
        AugmaScreen screen = augma_ui_screen(app->ui);
        augma_process_plugins_set_osd_visible(app->plugins,
            app->model.databroadcast_active ||
            (screen != SCREEN_IDLE && screen != SCREEN_STANDBY && screen != SCREEN_SPLASH));
    }
    augma_ui_bump_serial(app->ui);
    if (app->dirty_cb) app->dirty_cb(app->dirty_ud);
}

static void reschedule_ui_timer(AugmaApp *app);
static void schedule_tv_retry(AugmaApp *app);

static void format_startup_retry_hint(const AugmaApp *app, char *out, size_t n) {
    const char *ok = (app && app->cfg.remote.labels.ok[0]) ? app->cfg.remote.labels.ok : _("app.remote.ok");
    const char *back = (app && app->cfg.remote.labels.back[0]) ? app->cfg.remote.labels.back : _("app.remote.back");
    snprintf(out, n, _("app.retry.cancel_tune"), ok, back);
}

static void format_no_signal_hint(const AugmaApp *app, char *out, size_t n) {
    const char *ok = (app && app->cfg.remote.labels.ok[0]) ? app->cfg.remote.labels.ok : _("app.remote.ok");
    const char *ch = (app && app->cfg.remote.labels.ch_step[0]) ? app->cfg.remote.labels.ch_step : _("app.remote.channel");
    if (app && strncmp(app->cfg.locale, "en", 2) == 0) {
        snprintf(out, n, "[%s] Retry  [%s] Change channel", ok, ch);
    } else {
        snprintf(out, n, _("app.retry.change_channel"), ok, ch);
    }
}

static void format_stream_eof_hint(const AugmaApp *app, char *out, size_t n) {
    const char *ok = (app && app->cfg.remote.labels.ok[0]) ? app->cfg.remote.labels.ok : _("app.remote.ok");
    const char *ch = (app && app->cfg.remote.labels.ch_step[0]) ? app->cfg.remote.labels.ch_step : _("app.remote.channel");
    if (app && strncmp(app->cfg.locale, "en", 2) == 0) {
        snprintf(out, n, "[%s] Reconnect  [%s] Change channel", ok, ch);
    } else {
        snprintf(out, n, _("app.reconnect.change_channel"), ok, ch);
    }
}

static void format_scrambled_hint(const AugmaApp *app, char *out, size_t n) {
    const char *menu = (app && app->cfg.remote.labels.menu[0])    ? app->cfg.remote.labels.menu    : _("app.remote.home");
    const char *ch   = (app && app->cfg.remote.labels.ch_step[0]) ? app->cfg.remote.labels.ch_step : _("app.remote.channel");
    if (app && strncmp(app->cfg.locale, "en", 2) == 0) {
        snprintf(out, n, "[%s] Switch channel  [%s] Check smartcard", ch, menu);
    } else {
        snprintf(out, n, _("app.change_channel.check_card"), ch, menu);
    }
}

static bool is_cas_card_offline(const AugmaApp *app) {
    if (!app || !app->device) return false;
    AugmaBadge badges[AUGMA_MAX_BADGES];
    size_t n = augma_device_badges(app->device, badges, AUGMA_MAX_BADGES);
    for (size_t i = 0; i < n; i++) {
        if (strcmp(badges[i].label, "ACAS --") == 0) return true;
    }
    return false;
}

static void format_preempted_hint(const AugmaApp *app, char *out, size_t n) {
    const char *ok   = (app && app->cfg.remote.labels.ok[0])      ? app->cfg.remote.labels.ok      : _("app.remote.ok");
    const char *ch   = (app && app->cfg.remote.labels.ch_step[0]) ? app->cfg.remote.labels.ch_step : _("app.remote.channel");
    const char *menu = (app && app->cfg.remote.labels.menu[0])    ? app->cfg.remote.labels.menu    : _("app.remote.home");
    if (app && strncmp(app->cfg.locale, "en", 2) == 0) {
        snprintf(out, n, "[%s] Check reconnect  [%s] Switch channel  [%s] Priority", ok, ch, menu);
    } else {
        snprintf(out, n, _("app.reconnect.priority"), ok, ch, menu);
    }
}

static void reset_video_rect(AugmaApp *app) {
    if (!app) return;
    AugmaVideoRectMsg reset = { .mode = AUGMA_VRECT_RESET };
    bool changed = (app->model.video_rect.mode != AUGMA_VRECT_RESET);
    app->model.video_rect = reset;
    if (app->router) {
        augma_player_router_set_video_rect(app->router, &reset);
    }
    if (changed) mark_dirty(app);
}

static void close_databroadcast(AugmaApp *app) {
    if (!app) return;
    bool was_active = app->model.databroadcast_active || augma_process_plugins_active(app->plugins);
    augma_process_plugins_close(app->plugins);
    app->model.databroadcast_active = false;
    app->databroadcast_caption_subscribed = false;
    reset_video_rect(app);
    if (was_active) mark_dirty(app);
}

static void on_db_ready(void *ud) {
    (void)ud;
    AUGMA_DEBUG("databroadcast", "host ready");
}

static bool plugin_attach_feed(void *ud, int fd) {
    AugmaApp *app = ud;
    return augma_player_router_attach_feed(app->router, fd);
}

static void plugin_detach_feed(void *ud) {
    AugmaApp *app = ud;
    augma_player_router_detach_feed(app->router);
}

static void on_db_video_rect(void *ud, const AugmaVideoRectMsg *rect) {
    AugmaApp *app = ud;
    if (!app || !rect) return;
    app->model.video_rect = *rect;
    if (app->router) {
        augma_player_router_set_video_rect(app->router, rect);
    }
    mark_dirty(app);
}

static void on_db_caption_subscription(void *ud, bool subscribed) {
    AugmaApp *app = ud;
    app->databroadcast_caption_subscribed = subscribed;
    mark_dirty(app);
    reschedule_ui_timer(app);
}

static void on_db_exited(void *ud, AugmaPluginExitReason reason, bool unexpected) {
    AugmaApp *app = ud;
    if (!app) return;
    app->model.databroadcast_active = false;
    app->databroadcast_caption_subscribed = false;
    reset_video_rect(app);
    if (unexpected) {
        AugmaError err;
        const char *why = (reason == AUGMA_PLUGIN_EXIT_FEED_EOF) ? "feed EOF" : "renderer exited";
        augma_error_set(&err, AUGMA_ERR_DBCAST_CLOSED, "%s", why);
        augma_ui_show_alert(app->ui, &err, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
    }
    mark_dirty(app);
}

static bool open_databroadcast(AugmaApp *app) {
    if (!app) return false;

    if (!augma_process_plugins_can_activate(app->plugins, "data")) {
        AugmaError info;
        augma_error_set(&info, AUGMA_ERR_DBCAST_PLUGIN_MISSING, NULL);
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return false;
    }

    if (augma_process_plugins_needs_feed(app->plugins, "data") &&
        !(augma_player_router_caps(app->router) & AUGMA_CAP_DBCAST_FEED)) {
        AugmaError info;
        augma_error_set(&info, AUGMA_ERR_DBCAST_FEED_UNSUPPORTED, NULL);
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return false;
    }

    const AugmaService *svc = augma_model_find_service(&app->model, app->model.current_service);
    AugmaStreamFormat fmt = augma_player_router_stream_format(app->router);
    if (!svc || fmt == AUGMA_FMT_UNKNOWN || app->model.live_state != LIVE_PLAYING) {
        AugmaError info;
        augma_error_info(&info, "DATA", _("app.data_broadcast.title"),
                         _("app.data_broadcast.check_channel_retry"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return false;
    }

    const AugmaProgram *program = NULL;
    augma_model_programs(&app->model, svc->id, augma_wall_ms(), &program, 1);

    AugmaPluginSession open_msg;
    memset(&open_msg, 0, sizeof(open_msg));
    open_msg.stream_format = (fmt == AUGMA_FMT_TLV) ? AUGMA_PLUGIN_STREAM_TLV : AUGMA_PLUGIN_STREAM_TS;
    open_msg.input_source = AUGMA_PLUGIN_SOURCE_ONAIR;
    open_msg.service_id = svc->service_id;
    open_msg.network_id = svc->network_id;
    if (svc->stream_id) {
        open_msg.has_tsid = 1;
        open_msg.transport_stream_id = (uint32_t)svc->stream_id;
    }
    if (program) {
        open_msg.has_program = 1;
        open_msg.event_id = program->event_id;
        open_msg.start_time_ms = program->start_ms;
        open_msg.duration_ms = program->duration_ms;
        augma_strlcpy(open_msg.title, program->title, sizeof(open_msg.title));
        augma_strlcpy(open_msg.synopsis, program->synopsis, sizeof(open_msg.synopsis));
    }

    AugmaError err = {0};
    if (!augma_process_plugins_open(app->plugins, "data", &open_msg, &err)) {
        if ((app->cfg.remote.caps & AUGMA_RCAP_DATA) && app->cfg.remote.labels.data[0]) {
            snprintf(err.next, sizeof(err.next),
                     _("app.service.retry_with_key"),
                     app->cfg.remote.labels.data);
        } else {
            augma_strlcpy(err.next, _("app.service.retry"), sizeof(err.next));
        }
        augma_ui_show_alert(app->ui, &err, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return false;
    }

    app->model.databroadcast_active = true;
    augma_ui_dismiss_overlay(app->ui, &app->model, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
    return true;
}

static void startup_ready(AugmaApp *app) {
    if (!app->startup_pending || augma_ui_is_scan_wizard_open(app->ui)) return;
    app->startup_pending = false;
    if (app->startup_timer_id > 0) augma_loop_cancel_timer(app->loop, app->startup_timer_id);
    app->startup_timer_id = 0;
    if (app->retry_timer_id > 0) augma_loop_cancel_timer(app->loop, app->retry_timer_id);
    app->retry_timer_id = 0;
    augma_ui_clear_error_alert(app->ui);
    augma_ui_hold_splash(app->ui, false, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
}

static void startup_timeout(void *ud) {
    AugmaApp *app = ud;
    app->startup_timer_id = 0;
    if (!app->startup_pending || augma_ui_is_scan_wizard_open(app->ui)) return;
    app->startup_timed_out = true;
    format_startup_retry_hint(app, app->startup_error.next, sizeof(app->startup_error.next));
    augma_ui_show_alert(app->ui, &app->startup_error, true, (int64_t)augma_monotonic_ms());
    mark_dirty(app);
}

static void on_ui_timer(void *ud) {
    AugmaApp *app = ud;
    app->ui_timer_id = 0;
    augma_ui_tick(app->ui, &app->model, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
}

static void reschedule_ui_timer(AugmaApp *app) {
    if (!app || !app->loop) return;
    if (app->ui_timer_id > 0) {
        augma_loop_cancel_timer(app->loop, app->ui_timer_id);
        app->ui_timer_id = 0;
    }
    int64_t dl = augma_ui_next_deadline(app->ui);
    if (dl >= 0) {
        int64_t now = (int64_t)augma_monotonic_ms();
        uint32_t wait = (dl > now) ? (uint32_t)(dl - now) : 1;
        app->ui_timer_id = augma_loop_add_timer(app->loop, wait, false, on_ui_timer, app);
    }
}

#ifdef AUGMA_HAVE_CAPTION
static const AugmaSettingDesc caption_desc = {
    .id = "caption.enabled", .label = NI_("app.caption.enabled.label"), .category = AUGMA_CAT_PLUGIN,
    .type = AUGMA_SET_TOGGLE, .order = 10,
};
static size_t caption_count(void *self) { (void)self; return 2; }
static const AugmaSettingDesc *caption_describe(void *self, size_t i) {
    AugmaApp *app = self;
    if (i == 0) {
        app->caption_enabled_desc = caption_desc;
        augma_strlcpy(app->caption_enabled_desc.label, _(caption_desc.label), sizeof(app->caption_enabled_desc.label));
        return &app->caption_enabled_desc;
    }
    if (i != 1) return NULL;
    int selected;
    size_t n = app->caption ? augma_caption_session_tracks(app->caption, app->caption_options, 8, &selected) : 0;
    app->caption_language_desc = (AugmaSettingDesc){ .id = "caption.language", .label = NI_("app.caption.language.label"),
        .category = AUGMA_CAT_PLUGIN, .type = AUGMA_SET_ENUM, .order = 20,
        .options = app->caption_options, .n_options = n, .flags = n ? 0 : AUGMA_SETTING_F_HIDDEN };
    augma_strlcpy(app->caption_language_desc.label, _("app.caption.language.label"), sizeof(app->caption_language_desc.label));
    return &app->caption_language_desc;
}
static bool caption_get(void *self, const char *id, AugmaSettingValue *v) {
    AugmaApp *app = self;
    memset(v, 0, sizeof(*v));
    if (!strcmp(id, "caption.enabled")) { v->i = app->state.caption_enabled; return true; }
    if (!strcmp(id, "caption.language") && app->caption) {
        augma_caption_session_tracks(app->caption, app->caption_options, 8, &v->i); return true;
    }
    return false;
}
static void caption_set(void *self, const char *id, const AugmaSettingValue *v,
                        AugmaSettingResultCb cb, void *ud) {
    AugmaApp *app = self;
    if (!strcmp(id, "caption.language")) {
        bool ok = app->caption && v->i >= 0 && augma_caption_session_select(app->caption, (size_t)v->i);
        if (ok && (size_t)v->i < app->caption_language_desc.n_options) {
            const char *language = app->caption_options[v->i].label;
            augma_strlcpy(app->state.caption_language, strlen(language) == 3 ? language : "", sizeof(app->state.caption_language));
            augma_caption_session_prefer_language(app->caption, app->state.caption_language);
            ok = augma_state_save(app->cfg.state_dir, &app->state);
        }
        mark_dirty(app);
        if (cb) cb(ud, id, ok, NULL, ok ? _("app.caption.language.changed") : _("app.caption.language.change_failed"));
        return;
    }
    app->state.caption_enabled = v->i != 0;
    if (app->caption) augma_caption_session_enable(app->caption, app->state.caption_enabled);
    bool saved = augma_state_save(app->cfg.state_dir, &app->state);
    mark_dirty(app);
    if (cb) cb(ud, id, saved, NULL, saved ? _("app.caption.settings.saved") : _("app.caption.settings.save_failed"));
}
#endif

static void rebuild_settings(AugmaApp *app) {
    augma_settings_registry_clear(app->settings);
    if (app->plugins) augma_settings_registry_add(app->settings, augma_process_plugins_settings(app->plugins));
#ifdef AUGMA_HAVE_CAPTION
    app->caption_settings = (AugmaSettingsProvider){ .name = "caption", .self = app,
        .count = caption_count, .describe = caption_describe, .get = caption_get, .set = caption_set };
    augma_settings_registry_add(app->settings, &app->caption_settings);
#endif
    if (app->broadcast_clock)
        augma_settings_registry_add(app->settings, augma_clock_service_settings(app->broadcast_clock));
    if (app->core_settings) {
        augma_settings_registry_add(app->settings, augma_core_settings_provider(app->core_settings));
    }
    if (app->tv && app->tv->ops->settings) {
        const AugmaSettingsProvider *p = app->tv->ops->settings(app->tv);
        if (p) augma_settings_registry_add(app->settings, p);
    }
    if (app->router) {
        size_t nr = augma_player_router_count(app->router);
        for (size_t i = 0; i < nr; i++) {
            const AugmaPlayerRoute *rt = augma_player_router_at(app->router, i);
            if (rt && rt->player && rt->player->ops->settings) {
                const AugmaSettingsProvider *p = rt->player->ops->settings(rt->player);
                if (p) augma_settings_registry_add(app->settings, p);
            }
        }
    }
    if (app->device) {
        size_t nm = augma_device_module_count(app->device);
        for (size_t i = 0; i < nm; i++) {
            AugmaDeviceModule *m = augma_device_module_at(app->device, i);
            if (m && m->ops->settings) {
                const AugmaSettingsProvider *p = m->ops->settings(m);
                if (p) augma_settings_registry_add(app->settings, p);
            }
        }
        const AugmaSettingsProvider *fb = augma_device_fallback_settings(app->device);
        if (fb) augma_settings_registry_add(app->settings, fb);
    }
    augma_settings_registry_rebuild(app->settings);
}

#ifdef AUGMA_HAVE_CAPTION
static size_t prepare_caption(AugmaHost *host, uint16_t service_id, AugmaStreamTap *taps, size_t capacity) {
    return augma_app_prepare_caption(host->app, service_id, taps, capacity);
}
static void begin_media_events(AugmaHost *host, uint16_t service_id) {
    AugmaStreamTap tap;
    augma_app_prepare_caption(host->app, service_id, &tap, 1);
}
#endif

static void media_event(AugmaHost *host, uint32_t type, const void *payload, size_t size) {
    AugmaApp *app = host->app;
    if (type == AUGMA_SB_CLOCK && size == sizeof(int64_t) && app->broadcast_clock) {
        int64_t seconds;
        memcpy(&seconds, payload, sizeof(seconds));
        augma_clock_service_sample(app->broadcast_clock, seconds);
    }
    if (type == AUGMA_SB_TS && app->broadcast_clock) {
        const AugmaStreamTap *tap = augma_clock_service_tap(app->broadcast_clock);
        tap->on_bytes(tap->ud, payload, size, AUGMA_FMT_TS);
    }
#ifdef AUGMA_HAVE_CAPTION
    if (type == AUGMA_SB_RESET && size == sizeof(uint16_t)) {
        uint16_t sid;
        memcpy(&sid, payload, sizeof(sid));
        begin_media_events(host, sid);
        mark_dirty(app);
        return;
    }
    if (type == AUGMA_SB_TLV_AU && getenv("AUGMA_CAPTION_TRACE") && size >= sizeof(AugmaSbAu)) {
        AugmaSbAu event;
        int64_t master;
        memcpy(&event, payload, sizeof(event));
        if (event.timescale && augma_player_router_clock(app->router, &master))
            fprintf(stderr, "CAPTION_TRACE arrival master_ms=%lld document_ms=%lld track=%llu\n",
                    (long long)(master / 1000), (long long)(event.pts * 1000 / event.timescale),
                    (unsigned long long)event.id);
    } else if (type == AUGMA_SB_B24 && getenv("AUGMA_CAPTION_TRACE") && size >= sizeof(AugmaSbB24)) {
        AugmaSbB24 event;
        int64_t master = 0;
        memcpy(&event, payload, sizeof(event));
        bool have_clk = augma_player_router_clock(app->router, &master);
        fprintf(stderr, "CAPTION_TRACE b24_arrival master_ms=%lld pts_ms=%lld bytes=%zu has_clock=%d\n",
                have_clk ? (long long)(master / 1000) : -1LL, (long long)event.pts_ms,
                size - sizeof(event), have_clk ? 1 : 0);
    }
    augma_caption_media_event(app->caption, type, payload, size);
    if ((type == AUGMA_SB_TLV_AU || type == AUGMA_SB_B24 || type == AUGMA_SB_TS) &&
        app->caption && app->state.caption_enabled)
        mark_dirty(app);
#endif
}

static void start_tune_preflight(AugmaApp *app, uint64_t service_id);
static void start_eof_preempt_check(AugmaApp *app, uint64_t service_id);

static void begin_mirakc_sync(AugmaApp *app, int timeout_ms) {
    if (!app) return;
    app->mirakc_sync_pending = true;
    app->mirakc_sync_saw_up = false;
    app->mirakc_sync_deadline_ms = (int64_t)augma_monotonic_ms() + timeout_ms;
}

static bool is_scan_running_now(void) {
    bool scanning = false;
    augma_tuner_scan_status(&scanning, NULL, 0, NULL, NULL, NULL, NULL, 0);
    return scanning;
}

static void intent_tune(void *ud, uint64_t service_id);

static void finish_mirakc_sync(AugmaApp *app) {
    if (!app) return;
    app->mirakc_sync_pending = false;
    app->mirakc_sync_saw_up = false;
    augma_ui_set_scan_wizard_sync(app->ui, false, _("app.scan.sync.complete"), 100, 0);
    if (app->scan_result_pending_notify && !augma_ui_is_scan_wizard_open(app->ui)) {
        app->scan_result_pending_notify = false;
        AugmaError info;
        char msg[224];
        size_t total_svcs = augma_model_service_count(&app->model);
        if (app->scan_last_added > 0) {
            snprintf(msg, sizeof(msg),
                     _("app.scan.sync.added"),
                     app->scan_last_added, app->scan_last_locked, total_svcs);
        } else {
            snprintf(msg, sizeof(msg),
                     _("app.scan.sync.complete_empty"),
                     app->scan_last_locked, total_svcs);
        }
        augma_error_info(&info, "SCAN_DONE", _("app.scan.complete"), msg, "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
    }
    if (app->tune_after_scan) {
        app->tune_after_scan = false;
        if (!augma_ui_is_scan_wizard_open(app->ui) &&
            app->cfg.autoplay && app->model.current_service != 0 && !app->standby_active) {
            intent_tune(app, app->model.current_service);
        }
    }
    if (app->scan_start_pending) {
        const AugmaService *service = augma_model_find_service(&app->model, app->model.current_service);
        if (!service || !augma_model_service_playable(&app->model, service)) {
            service = NULL;
            for (size_t i = 0; i < augma_model_service_count(&app->model); i++) {
                const AugmaService *cand = augma_model_service_at(&app->model, i);
                if (cand && augma_model_service_playable(&app->model, cand)) {
                    service = cand;
                    break;
                }
            }
        }
        if (service) {
            app->scan_start_pending = false;
            app->first_refresh_done = true;
            app->model.tv_loaded = true;
            app->model.tv_failed = false;
            app->model.current_service = service->id;
            rebuild_settings(app);
            intent_tune(app, service->id);
        }
    }
    mark_dirty(app);
}

static void open_scan_wizard(AugmaApp *app, const char *band, bool auto_start);

static void on_host_emit(AugmaHost *h, AugmaEventType ev, const void *payload) {
    AugmaApp *app = h ? h->app : NULL;
    if (!app) return;

    switch (ev) {
    case AUGMA_EV_DEVICE_WARNING:
        if (payload) {
            augma_ui_show_alert(app->ui, payload, true, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
            mark_dirty(app);
        }
        break;
    case AUGMA_EV_RECEIVER_VOLUME:
        augma_ui_show_receiver_volume(app->ui, *(const int *)payload, augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        break;
    case AUGMA_EV_AUDIO_MONO:
        if (payload) {
            unsigned int mode = *(const unsigned int *)payload;
            const char *text = mode == 1 ? _("app.audio.main") : mode == 2 ? _("app.audio.sub") : _("app.audio.main_sub");
            AugmaError info;
            augma_error_info(&info, "AUDIO_MONO", _("app.audio.switch"), text, "");
            augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
            mark_dirty(app);
        }
        break;
    case AUGMA_EV_AUDIO_TRACK:
        if (payload) {
            const AugmaAudioTrackStatus *track = payload;
            char detail[80];
            if (track->count > 1)
                snprintf(detail, sizeof(detail), _("app.audio.track_position"), track->index, track->count);
            else
                snprintf(detail, sizeof(detail), "%s", track->count ? _("app.audio.no_switch") : _("app.audio.info_loading"));
            AugmaError info;
            augma_error_info(&info, "AUDIO_TRACK", _("app.audio.switch"), detail, "");
            augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
            mark_dirty(app);
        }
        break;
    case AUGMA_EV_CHANNELS_CHANGED:
        app->model.tv_loaded = true;
        if (app->model.tv_failed && !app->startup_pending) {
            app->model.tv_failed = false;
            augma_ui_clear_error_alert(app->ui);
        }
        mark_dirty(app);
        break;
    case AUGMA_EV_PROGRAMS_CHANGED:
        mark_dirty(app);
        break;
    case AUGMA_EV_STATUS_CHANGED:
        if (app->mirakc_sync_pending && app->mirakc_sync_saw_up && app->tv) {
            char scan_ch[96] = {0};
            int scan_pct = 100, scan_eta_s = 0;
            if (app->tv->ops->scan_info &&
                app->tv->ops->scan_info(app->tv, scan_ch, sizeof(scan_ch), &scan_pct, &scan_eta_s)) {
                augma_ui_set_scan_wizard_sync(app->ui, true,
                                              scan_ch[0] ? scan_ch : _("app.mirakc.services.syncing"),
                                              scan_pct, scan_eta_s);
            } else {
                finish_mirakc_sync(app);
            }
        }
        mark_dirty(app);
        break;
    case AUGMA_EV_OTA_AVAILABLE: {
        AugmaError info;
        augma_error_info(&info, "OTA_AVAILABLE", _("app.system_update.title"), _("app.system_update.available"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        break;
    }
    case AUGMA_EV_SETTINGS_CHANGED:
        rebuild_settings(app);
        mark_dirty(app);
        break;
    case AUGMA_EV_PLAYER_STATE:
        if (payload) {
            if (augma_ui_is_scan_wizard_open(app->ui)) {
                app->model.live_state = LIVE_IDLE;
                break;
            }
            const AugmaPlayerStatus *ps = payload;
            if (ps->state == AUGMA_PLAYER_PLAYING) {
                startup_ready(app);
                app->model.live_state = LIVE_PLAYING;
                const AugmaService *service = augma_model_find_service(&app->model, app->model.current_service);
                if (service) augma_process_plugins_play(app->plugins, service->network_id, service->service_id);
                app->had_live_playing = true;
                app->retried_503_preflight = false;
                augma_ui_clear_error_alert(app->ui);
            } else if (ps->state == AUGMA_PLAYER_STALLED) {
                app->model.live_state = LIVE_STALLED;
            } else if (ps->state == AUGMA_PLAYER_STARTING) {
                app->model.live_state = LIVE_TUNING;
            } else if (ps->state == AUGMA_PLAYER_FAILED) {
                app->model.live_state = LIVE_FAILED;
                augma_process_plugins_stop(app->plugins);
                close_databroadcast(app);
#ifdef AUGMA_HAVE_CAPTION
                augma_caption_session_free(app->caption);
                app->caption = NULL;
#endif
            } else {
                app->model.live_state = LIVE_IDLE;
                augma_process_plugins_stop(app->plugins);
            }
            mark_dirty(app);
        }
        break;
    case AUGMA_EV_ERROR:
        if (payload) {
            if (augma_ui_is_scan_wizard_open(app->ui)) break;
            const AugmaError *err = payload;
            if ((is_scan_running_now() || app->mirakc_sync_pending) &&
                (strcmp(err->code, AUGMA_ERR_TUNER_UNREACHABLE) == 0 ||
                 strcmp(err->code, AUGMA_ERR_STREAM_EOF) == 0 ||
                 strcmp(err->code, AUGMA_ERR_NO_TUNER_AVAILABLE) == 0)) {
                break;
            }
            bool channel_level_err =
                strcmp(err->code, AUGMA_ERR_SCRAMBLED) == 0 ||
                strcmp(err->code, AUGMA_ERR_CAS_OFFLINE) == 0 ||
                strcmp(err->code, AUGMA_ERR_NO_SIGNAL) == 0 ||
                strcmp(err->code, AUGMA_ERR_NO_TUNER_AVAILABLE) == 0 ||
                strcmp(err->code, AUGMA_ERR_STREAM_OPEN) == 0;
            if (app->startup_pending && strcmp(err->code, AUGMA_ERR_CH_NOT_FOUND) == 0) {
                open_scan_wizard(app, NULL, false);
                break;
            }
            if (app->startup_pending && channel_level_err) {
                /* Channel tuned/failed at playback stage: leave splash immediately
                 * and do not keep auto-retrying (which causes the alert to flicker). */
                startup_ready(app);
            } else if (app->startup_pending) {
                app->startup_error = *err;
                format_startup_retry_hint(app, app->startup_error.next, sizeof(app->startup_error.next));
                if (app->startup_timed_out && !augma_ui_is_menu_open(app->ui)) {
                    augma_ui_show_alert(app->ui, &app->startup_error, true, (int64_t)augma_monotonic_ms());
                    mark_dirty(app);
                }
                schedule_tv_retry(app);
                break;
            }
            if ((strcmp(err->code, AUGMA_ERR_STREAM_EOF) == 0 ||
                 (strcmp(err->code, AUGMA_ERR_NO_TUNER_AVAILABLE) == 0 && app->had_live_playing)) &&
                app->model.current_service && app->tv && app->tv->ops->preflight) {
                start_eof_preempt_check(app, app->model.current_service);
                break;
            }
            if (strcmp(err->code, AUGMA_ERR_NO_TUNER_AVAILABLE) == 0 &&
                !app->retried_503_preflight && app->model.current_service &&
                app->cfg.tv_preflight && app->tv && app->tv->ops->preflight) {
                app->retried_503_preflight = true;
                start_tune_preflight(app, app->model.current_service);
                break;
            }
            if (!augma_ui_is_menu_open(app->ui)) {
                AugmaError copy = *err;
                if (strcmp(copy.code, AUGMA_ERR_NO_SIGNAL) == 0) {
                    format_no_signal_hint(app, copy.next, sizeof(copy.next));
                } else if (strcmp(copy.code, AUGMA_ERR_SCRAMBLED) == 0) {
                    if (is_cas_card_offline(app)) {
                        augma_error_set(&copy, AUGMA_ERR_CAS_OFFLINE, "ACAS --");
                    } else {
                        format_scrambled_hint(app, copy.next, sizeof(copy.next));
                    }
                } else if (strcmp(copy.code, AUGMA_ERR_STREAM_EOF) == 0) {
                    format_stream_eof_hint(app, copy.next, sizeof(copy.next));
                }
                augma_ui_show_alert(app->ui, &copy, true, (int64_t)augma_monotonic_ms());
                reschedule_ui_timer(app);
                mark_dirty(app);
            }
        }
        break;
    }
}

static bool app_is_service_playable(void *ud, const AugmaService *s) {
    AugmaApp *app = ud;
    if (!app || !s) return true;
    if (!app->router || !app->tv) return true;
    return augma_player_router_resolve(app->router, app->tv, s, NULL, NULL, NULL) >= 0;
}

static size_t app_player_badges(void *ud, AugmaBadge *out, size_t max) {
    AugmaApp *app = ud;
    if (!app || !app->router) return 0;
    return augma_player_router_badges(app->router, out, max);
}

static void *app_service_logo(void *ud, const AugmaService *s) {
    AugmaApp *app = ud;
    if (!app || !app->logos || !app->tv || !s) return NULL;
    return augma_logo_cache_get(app->logos, app->tv, s);
}

static void execute_tune_now(AugmaApp *app, uint64_t service_id, const AugmaTuneOptions *opt) {
    const AugmaService *s = augma_model_find_service(&app->model, service_id);
    if (!s) return;
    augma_process_plugins_stop(app->plugins);
    close_databroadcast(app);
    augma_ui_clear_error_alert(app->ui);
#ifdef AUGMA_HAVE_CAPTION
    augma_caption_session_free(app->caption);
    app->caption = NULL;
#endif
    app->model.current_service = s->id;
    app->model.live_state = LIVE_TUNING;
    app->had_live_playing = false;
    app->state.last_service = s->id;
    augma_state_save(app->cfg.state_dir, &app->state);
    if (app->router && app->tv) {
        augma_player_router_play(app->router, app->tv, s, opt);
    }
    if (app->tv && app->tv->ops->fetch_programs) {
        app->tv->ops->fetch_programs(app->tv, s->id, NULL, NULL);
    }
    mark_dirty(app);
}

typedef struct {
    AugmaApp *app;
    uint64_t service_id;
    uint32_t seq;
} PreflightCtx;

static void on_preflight_done(void *ud, const AugmaTunePreflight *pf, const AugmaError *err) {
    (void)err;
    PreflightCtx *ctx = ud;
    AugmaApp *app = ctx->app;
    uint64_t sid = ctx->service_id;
    uint32_t seq = ctx->seq;
    free(ctx);

    if (!app || seq != app->preflight_seq) return;
    if (pf && pf->conflict) {
        augma_ui_show_conflict(app->ui, sid, pf, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return;
    }
    execute_tune_now(app, sid, NULL);
}

static void start_tune_preflight(AugmaApp *app, uint64_t service_id) {
    const AugmaService *s = augma_model_find_service(&app->model, service_id);
    if (!s) return;
    app->pending_tune_service = service_id;
    app->preflight_seq++;
    PreflightCtx *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        execute_tune_now(app, service_id, NULL);
        return;
    }
    ctx->app = app;
    ctx->service_id = service_id;
    ctx->seq = app->preflight_seq;
    app->tv->ops->preflight(app->tv, s, on_preflight_done, ctx);
}

static void on_eof_preempt_done(void *ud, const AugmaTunePreflight *pf, const AugmaError *err) {
    (void)err;
    PreflightCtx *ctx = ud;
    AugmaApp *app = ctx->app;
    uint32_t seq = ctx->seq;
    free(ctx);

    if (!app || seq != app->preflight_seq) return;
    if (augma_ui_is_menu_open(app->ui)) return;

    AugmaError out;
    if (pf && pf->conflict && pf->n_holders > 0) {
        const AugmaTunerHolder *h = &pf->holders[0];
        const char *who = h->agents[0] ? h->agents : _("app.external_client");
        const char *what_svc = h->service_text[0] ? h->service_text : h->tuner_name;
        if (strncmp(app->cfg.locale, "en", 2) == 0) {
            augma_error_set(&out, AUGMA_ERR_TUNER_PREEMPTED,
                            "%s (priority %d, %s)", who, (int)h->max_priority, what_svc);
        } else {
            augma_error_set(&out, AUGMA_ERR_TUNER_PREEMPTED,
                            _("app.external_client.priority"), who, (int)h->max_priority, what_svc);
        }
        format_preempted_hint(app, out.next, sizeof(out.next));
    } else {
        augma_error_set(&out, AUGMA_ERR_STREAM_EOF, "live stream ended");
        format_stream_eof_hint(app, out.next, sizeof(out.next));
    }
    augma_ui_show_alert(app->ui, &out, true, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
}

static void start_eof_preempt_check(AugmaApp *app, uint64_t service_id) {
    const AugmaService *s = augma_model_find_service(&app->model, service_id);
    if (!s || !app->tv || !app->tv->ops->preflight) return;
    app->preflight_seq++;
    PreflightCtx *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return;
    ctx->app = app;
    ctx->service_id = service_id;
    ctx->seq = app->preflight_seq;
    app->tv->ops->preflight(app->tv, s, on_eof_preempt_done, ctx);
}

static void intent_tune(void *ud, uint64_t service_id) {
    AugmaApp *app = ud;
    if (augma_ui_is_scan_wizard_open(app->ui)) return;
    const AugmaService *s = augma_model_find_service(&app->model, service_id);
    if (!s) return;
    app->retried_503_preflight = false;
    execute_tune_now(app, service_id, NULL);
}

static void intent_tune_force(void *ud, uint64_t service_id, int32_t priority) {
    AugmaApp *app = ud;
    if (augma_ui_is_scan_wizard_open(app->ui)) return;
    app->preflight_seq++;
    app->retried_503_preflight = true;
    AugmaTuneOptions opt = { .priority = priority, .has_priority = true };
    execute_tune_now(app, service_id, &opt);
}

static void intent_standby(void *ud, bool on) {
    AugmaApp *app = ud;
    app->standby_active = on;
    if (!on) augma_device_standby(app->device, false);
    if (on) {
        augma_process_plugins_stop(app->plugins);
        close_databroadcast(app);
        if (app->router) augma_player_router_stop(app->router, NULL, NULL);
#ifdef AUGMA_HAVE_CAPTION
        augma_caption_session_free(app->caption);
        app->caption = NULL;
#endif
        app->model.live_state = LIVE_IDLE;
        app->had_live_playing = false;
        augma_device_standby(app->device, true);
    } else if (app->model.current_service && app->cfg.autoplay) {
        intent_tune(app, app->model.current_service);
    }
    mark_dirty(app);
}

static void intent_want_programs(void *ud, uint64_t service_id) {
    AugmaApp *app = ud;
    if (app->tv && app->tv->ops->fetch_programs && service_id) {
        app->tv->ops->fetch_programs(app->tv, service_id, NULL, NULL);
    }
}

static void intent_want_program_window(void *ud, const uint64_t *services, size_t count) {
    AugmaApp *app = ud;
    if (app->tv && app->tv->ops->fetch_program_window)
        app->tv->ops->fetch_program_window(app->tv, services, count);
    else if (app->tv && app->tv->ops->fetch_programs)
        for (size_t i = 0; i < count; i++)
            app->tv->ops->fetch_programs(app->tv, services[i], NULL, NULL);
}

static void intent_confirm_setting(void *ud, bool keep);

static void setting_confirm_timeout(void *ud) {
    AugmaApp *app = ud;
    app->setting_confirm_timer_id = 0;
    intent_confirm_setting(app, false);
}

static void on_setting_done(void *ud, const char *id, bool ok,
                            const AugmaError *err, const char *message) {
    AugmaApp *app = ud;
    if (ok && !strncmp(id, "plugin.", 7)) {
        app->model.databroadcast_supported = augma_process_plugins_can_activate(app->plugins, "data");
        if (!app->model.databroadcast_supported) close_databroadcast(app);
        augma_core_settings_set_remote(app->core_settings, &app->cfg.remote, app->model.databroadcast_supported);
    }
    bool ota_ready = strcmp(id, "ota.ready") == 0;
    if (ota_ready) id = "ota.apply";
    if (strcmp(id, "ota.apply") == 0 && app->ota_background) {
        app->ota_background = false;
        if (ok && ota_ready) {
            AugmaError info;
            augma_error_info(&info, "OTA_READY", _("app.system_update.title"), _("app.system_update.installed_restart_pending"), "");
            augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
        }
    }
    if (app->setting_confirm_candidate) {
        app->setting_confirm_candidate = false;
        if (ok) {
            app->setting_confirm_timer_id = augma_loop_add_timer(app->loop, 15000, false,
                                                                  setting_confirm_timeout, app);
            augma_ui_confirm_setting(app->ui, true, (int64_t)augma_monotonic_ms());
        } else {
            app->setting_confirm_provider = NULL;
        }
    }
    const AugmaSettingEntry *e = augma_settings_find(app->settings, id);
    if (e && e->desc) {
        app->model.inline_status_cat = e->desc->category;
    }
    app->model.inline_status.visible = true;
    app->model.inline_status.progress_pct = -1;
    if (ok) {
        app->model.inline_status.style = AUGMA_BADGE_OK;
        app->model.inline_status.code[0] = '\0';
        snprintf(app->model.inline_status.text, sizeof(app->model.inline_status.text),
                 "✓ %s", (message && message[0]) ? message : _("app.settings.applied"));
        if (e && e->desc && e->desc->hotkey == ACT_OUTPUT_RESET) {
            AugmaError info;
            char next_hint[128];
            const char *l_menu = app->cfg.remote.labels.menu[0] ? app->cfg.remote.labels.menu : _("app.remote.home");
            snprintf(next_hint, sizeof(next_hint), _("app.hdmi.adjust_hint"), l_menu);
            augma_error_info(&info, "HDMI_RESET", _("app.hdmi.reset.title"),
                             (message && message[0]) ? message : _("app.hdmi.reset.done"),
                             next_hint);
            augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
        }
    } else {
        app->model.inline_status.style = AUGMA_BADGE_ERR;
        augma_strlcpy(app->model.inline_status.code,
                      err ? err->code : AUGMA_ERR_DEVICE_APPLY,
                      sizeof(app->model.inline_status.code));
        snprintf(app->model.inline_status.text, sizeof(app->model.inline_status.text),
                 "✕ %.120s", (err && err->why[0]) ? err->why
                           : (message && message[0]) ? message : _("app.settings.apply_failed"));
        if (err) {
            augma_ui_show_alert(app->ui, err, true, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
        } else if (augma_ui_screen(app->ui) == SCREEN_QUICK_TOOLS) {
            AugmaError failure;
            augma_error_info(&failure, AUGMA_ERR_DEVICE_APPLY, _("app.settings.change_failed"),
                             message ? message : _("app.settings.apply_failed_detail"), _("app.retry.prompt"));
            augma_ui_show_alert(app->ui, &failure, true, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
        }
    }
    mark_dirty(app);
}

static void intent_setting_set(void *ud, const char *id, const AugmaSettingValue *v) {
    AugmaApp *app = ud;
    const AugmaSettingEntry *e = augma_settings_find(app->settings, id);
    if (!e || !e->provider || !e->provider->set) return;
    if ((e->desc->flags & AUGMA_SETTING_F_CONFIRM_APPLIED) && e->provider->get) {
        AugmaSettingValue previous;
        if (e->provider->get(e->provider->self, id, &previous) && previous.i != v->i) {
            app->setting_confirm_candidate = true;
            app->setting_confirm_provider = e->provider;
            app->setting_confirm_previous = previous;
            augma_strlcpy(app->setting_confirm_id, id, sizeof(app->setting_confirm_id));
        }
    }
    e->provider->set(e->provider->self, id, v, on_setting_done, app);
}

static void intent_confirm_setting(void *ud, bool keep) {
    AugmaApp *app = ud;
    const AugmaSettingsProvider *provider = app->setting_confirm_provider;
    if (!provider) return;
    if (app->setting_confirm_timer_id > 0)
        augma_loop_cancel_timer(app->loop, app->setting_confirm_timer_id);
    app->setting_confirm_timer_id = 0;
    app->setting_confirm_provider = NULL;
    augma_ui_confirm_setting(app->ui, false, (int64_t)augma_monotonic_ms());
    if (!keep)
        provider->set(provider->self, app->setting_confirm_id,
                      &app->setting_confirm_previous, on_setting_done, app);
    mark_dirty(app);
}

static void do_tv_refresh(AugmaApp *app);

static void refresh_wizard_tuners(AugmaApp *app) {
    if (!app || !app->ui) return;
    AugmaTunerEntry entries[8];
    size_t n = augma_tuner_list_entries(app->cfg.tv_endpoint, entries, 8);
    augma_ui_set_scan_wizard_tuners(app->ui, entries, n);
}

static void ban_player_for_scan(AugmaApp *app) {
    if (!app) return;
    startup_ready(app);
    app->preflight_seq++;
    if (app->router) augma_player_router_stop(app->router, NULL, NULL);
    app->model.live_state = LIVE_IDLE;
    if (app->ui) augma_ui_clear_error_alert(app->ui);
}

static void open_scan_wizard(AugmaApp *app, const char *band, bool auto_start) {
    if (!app || !app->ui) return;
    ban_player_for_scan(app);
    char summary[256];
    augma_tuner_format_summary(app->cfg.tv_endpoint, summary, sizeof(summary));
    refresh_wizard_tuners(app);
    augma_ui_show_scan_wizard(app->ui, summary, band,
                              (int64_t)augma_monotonic_ms());
    if (auto_start && !is_scan_running_now()) {
        augma_tuner_scan_bands_async(app->cfg.tv_endpoint,
                                     (band && band[0]) ? band : "ALL", -1);
    }
    if (is_scan_running_now()) {
        bool scanning = false;
        int pct = 0, eta_s = 0, locked = 0;
        char cur_ch[48] = {0}, found_list[160] = {0};
        AugmaScanChannelEntry entries[64];
        augma_tuner_scan_status(&scanning, cur_ch, sizeof(cur_ch),
                                &pct, &eta_s, &locked,
                                found_list, sizeof(found_list));
        size_t n_ent = augma_tuner_scan_get_items(entries, 64);
        augma_ui_update_scan_wizard(app->ui, true, false, pct, eta_s, locked, 0,
                                    cur_ch[0] ? cur_ch : _("app.scan.preparing"), entries, n_ent);
        augma_ui_enter_scan_wizard_tab(app->ui, &app->model, 1);
    } else if (app->mirakc_sync_pending) {
        augma_ui_set_scan_wizard_sync(app->ui, true, _("app.scan.syncing"), 100, 0);
        augma_ui_enter_scan_wizard_tab(app->ui, &app->model, 1);
    }
    mark_dirty(app);
}

static void intent_scan_wizard_start(void *ud, const char *band, int adapter_idx) {
    AugmaApp *app = ud;
    if (!app) return;
    ban_player_for_scan(app);
    app->tune_after_scan = false;
    app->scan_result_pending_notify = false;
    const char *target = (band && band[0]) ? band : "ALL";
    if (augma_tuner_scan_bands_async(app->cfg.tv_endpoint, target, adapter_idx)) {
        augma_ui_update_scan_wizard(app->ui, true, false, 0, 15, 0, 0,
                                    _("app.mirakc.stopping"), NULL, 0);
        mark_dirty(app);
    } else {
        char reason[160] = {0};
        augma_tuner_scan_phase(reason, sizeof(reason));
        const char *msg = reason[0] ? reason : _("app.tuner.none_available");
        augma_ui_set_scan_wizard_error(app->ui, msg);
        AugmaError err;
        augma_error_info(&err, "NO_TUNER", _("app.tuner.not_detected"), msg,
                         _("app.tuner.check_step1"));
        augma_ui_show_alert(app->ui, &err, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
    }
}

static void intent_scan_wizard_toggle_tuner(void *ud, const char *tuner_name) {
    AugmaApp *app = ud;
    if (!app) return;
    if (augma_tuner_toggle_enabled(app->cfg.tv_endpoint, tuner_name)) {
        refresh_wizard_tuners(app);
        begin_mirakc_sync(app, 25000);
        app->tuner_refresh_pending = true;
        mark_dirty(app);
    }
}

static bool app_is_service_hidden(void *ud, uint64_t service_id) {
    AugmaApp *app = ud;
    if (!app || !service_id) return false;
    for (size_t i = 0; i < app->state.n_hidden_services; i++) {
        if (app->state.hidden_services[i] == service_id) return true;
    }
    return false;
}

static size_t app_get_hidden_count(void *ud) {
    AugmaApp *app = ud;
    return app ? app->state.n_hidden_services : 0;
}

static void app_unhide_all_channels(void *ud) {
    AugmaApp *app = ud;
    if (!app) return;
    app->state.n_hidden_services = 0;
    augma_state_save(app->cfg.state_dir, &app->state);
    mark_dirty(app);
}

static void intent_scan_wizard_toggle_hide(void *ud, uint64_t service_id) {
    AugmaApp *app = ud;
    if (!app || !service_id) return;
    for (size_t i = 0; i < app->state.n_hidden_services; i++) {
        if (app->state.hidden_services[i] == service_id) {
            memmove(&app->state.hidden_services[i],
                    &app->state.hidden_services[i + 1],
                    (app->state.n_hidden_services - i - 1) * sizeof(uint64_t));
            app->state.n_hidden_services--;
            augma_state_save(app->cfg.state_dir, &app->state);
            mark_dirty(app);
            return;
        }
    }
    if (app->state.n_hidden_services < AUGMA_MAX_HIDDEN_SERVICES) {
        app->state.hidden_services[app->state.n_hidden_services++] = service_id;
        augma_state_save(app->cfg.state_dir, &app->state);
        mark_dirty(app);
    }
}

static void intent_scan_wizard_toggle_pin(void *ud, const char *tuner_name) {
    AugmaApp *app = ud;
    if (!app) return;
    if (augma_tuner_toggle_udev_pin(app->cfg.tv_endpoint, tuner_name)) {
        refresh_wizard_tuners(app);
        mark_dirty(app);
    }
}

static void intent_scan_wizard_stop(void *ud) {
    AugmaApp *app = ud;
    if (!app) return;
    augma_tuner_scan_cancel();
    augma_ui_update_scan_wizard(app->ui, true, false, 0, 0, 0, 0,
                                _("app.scan.cancel_recovering"), NULL, 0);
    mark_dirty(app);
}

static void intent_scan_wizard_close(void *ud) {
    AugmaApp *app = ud;
    if (!app) return;
    if (is_scan_running_now() || app->mirakc_sync_pending) {
        if (app->cfg.autoplay && app->model.current_service != 0 && !app->standby_active) {
            app->tune_after_scan = true;
        }
        app->scan_result_pending_notify = true;
        AugmaError info;
        augma_error_info(&info, "SCAN_BG", _("app.scan.background_sync"),
                         _("app.scan.background_sync_detail"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
    } else if (app->cfg.autoplay && app->model.current_service != 0 && !app->standby_active) {
        intent_tune(app, app->model.current_service);
    }
    mark_dirty(app);
}

static void intent_scan_wizard_start_tv(void *ud) {
    AugmaApp *app = ud;
    app->scan_start_pending = true;
    if (is_scan_running_now() || app->mirakc_sync_pending) {
        AugmaError info;
        augma_error_info(&info, "SCAN_SYNC_WAIT", _("app.scan.sync_waiting"),
                         _("app.scan.sync_autoplay"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
    }
    if (!is_scan_running_now()) {
        do_tv_refresh(app);
    }
    mark_dirty(app);
}

static void intent_ota_close(void *ud);

static void on_ota_background_done(void *ud, const char *id, bool ok,
                                   const AugmaError *err, const char *message) {
    AugmaApp *app = ud;
    if (!ok) { on_setting_done(ud, id, ok, err, message); return; }
    app->ota_background = true;
    augma_ui_ota_background(app->ui, (int64_t)augma_monotonic_ms());
    intent_ota_close(app);
    const AugmaSettingEntry *ota = augma_settings_find(app->settings, "ota.apply");
    AugmaSettingValue value = {0};
    if (ota && ota->provider && ota->provider->get &&
        ota->provider->get(ota->provider->self, "ota.progress", &value) &&
        value.action_state != AUGMA_ACTION_PENDING) {
        on_setting_done(app, value.i ? "ota.ready" : "ota.apply", value.action_state == AUGMA_ACTION_DONE, NULL, value.text);
    }
    mark_dirty(app);
}

static void intent_setting_invoke(void *ud, const char *id) {
    AugmaApp *app = ud;
    if (strcmp(id, "tv.scan.run") == 0) {
        open_scan_wizard(app, NULL, false);
        return;
    }
    if (strcmp(id, "ota.background") == 0) {
        const AugmaSettingEntry *ota = augma_settings_find(app->settings, "ota.apply");
        if (ota && ota->provider && ota->provider->invoke)
            ota->provider->invoke(ota->provider->self, id, on_ota_background_done, app);
        return;
    }
    const AugmaSettingEntry *e = augma_settings_find(app->settings, id);
    if (!e || !e->provider || !e->provider->invoke) return;
    if (strcmp(id, "ota.apply") == 0) {
        app->ota_resume_service = app->model.live_state == LIVE_PLAYING ? app->model.current_service : 0;
        augma_process_plugins_stop(app->plugins);
        close_databroadcast(app);
        if (app->router) augma_player_router_stop(app->router, NULL, NULL);
        app->model.live_state = LIVE_IDLE;
        augma_ui_show_ota(app->ui, (int64_t)augma_monotonic_ms());
        mark_dirty(app);
    }
    e->provider->invoke(e->provider->self, id, on_setting_done, app);
    if (strcmp(id, "procinfo.debug_unlock") == 0) {
        augma_settings_registry_rebuild(app->settings);
    }
}

static void intent_ota_close(void *ud) {
    AugmaApp *app = ud;
    if (app->ota_resume_service) {
        uint64_t service = app->ota_resume_service;
        app->ota_resume_service = 0;
        intent_tune(app, service);
    }
}

static void intent_settings_visible(void *ud, AugmaSettingCategory cat, bool visible) {
    AugmaApp *app = ud;
    app->volatile_visible = visible;
    app->volatile_cat = cat;
    if (visible) {
        if (cat == AUGMA_CAT_SOURCES && augma_endpoints_load(&app->cfg))
            augma_core_settings_sources(app->core_settings, &app->cfg);
#ifdef AUGMA_HAVE_CAPTION
        if (cat == AUGMA_CAT_PLUGIN) rebuild_settings(app);
#endif
        augma_settings_refresh_category(app->settings, cat);
    }
}

static void schedule_tv_retry(AugmaApp *app);
static void on_retry_timer(void *ud);
static void do_tv_refresh(AugmaApp *app);

static void on_tv_refresh_done(void *ud, bool ok, const AugmaError *err) {
    AugmaApp *app = ud;
    int64_t now = (int64_t)augma_monotonic_ms();

    if (app->mirakc_sync_pending) {
        if (!ok) {
            if (now < app->mirakc_sync_deadline_ms) {
                augma_ui_set_scan_wizard_sync(app->ui, true, _("app.mirakc.restart_wait"), 100, 0);
                if (app->retry_timer_id > 0) augma_loop_cancel_timer(app->loop, app->retry_timer_id);
                app->retry_timer_id = augma_loop_add_timer(app->loop, 1000, false, on_retry_timer, app);
                mark_dirty(app);
                return;
            }
            app->mirakc_sync_pending = false;
            augma_ui_set_scan_wizard_sync(app->ui, false, NULL, 100, 0);
        } else {
            app->mirakc_sync_saw_up = true;
            app->retry_attempt = 0;
            app->model.tv_loaded = true;
            app->model.tv_failed = false;
            augma_ui_clear_error_alert(app->ui);
            rebuild_settings(app);

            char scan_ch[96] = {0};
            int scan_pct = 100, scan_eta_s = 0;
            if (app->tv && app->tv->ops->scan_info &&
                app->tv->ops->scan_info(app->tv, scan_ch, sizeof(scan_ch), &scan_pct, &scan_eta_s) &&
                now < app->mirakc_sync_deadline_ms) {
                augma_ui_set_scan_wizard_sync(app->ui, true,
                                              scan_ch[0] ? scan_ch : _("app.mirakc.services.syncing"),
                                              scan_pct, scan_eta_s);
                mark_dirty(app);
                return;
            }
            finish_mirakc_sync(app);
            if (!app->first_refresh_done && augma_model_service_count(&app->model) == 0) {
                if (!augma_ui_is_scan_wizard_open(app->ui)) {
                    open_scan_wizard(app, NULL, false);
                }
                return;
            }
        }
    }

    if (app->scan_start_pending && ok) {
        char channel[96] = {0};
        int pct = 0, eta = 0;
        bool server_scanning = (app->tv && app->tv->ops->scan_info &&
                                app->tv->ops->scan_info(app->tv, channel, sizeof(channel), &pct, &eta));
        const AugmaService *service = augma_model_find_service(&app->model, app->model.current_service);
        if (!service || !augma_model_service_playable(&app->model, service)) {
            service = NULL;
            for (size_t i = 0; i < augma_model_service_count(&app->model); i++) {
                const AugmaService *candidate = augma_model_service_at(&app->model, i);
                if (candidate && augma_model_service_playable(&app->model, candidate)) {
                    service = candidate;
                    break;
                }
            }
        }
        if (service && !server_scanning) {
            app->scan_start_pending = false;
            app->first_refresh_done = true;
            app->model.tv_loaded = true;
            app->model.tv_failed = false;
            app->model.current_service = service->id;
            rebuild_settings(app);
            intent_tune(app, service->id);
            mark_dirty(app);
            return;
        }
        if (server_scanning) {
            if (app->retry_timer_id > 0) augma_loop_cancel_timer(app->loop, app->retry_timer_id);
            app->retry_timer_id = augma_loop_add_timer(app->loop, 2000, false, on_retry_timer, app);
            return;
        }
        app->scan_start_pending = false;
    }
    if (ok && !app->first_refresh_done && augma_model_service_count(&app->model) == 0) {
        char scan_ch[96] = {0};
        int scan_pct = 0, scan_eta_s = 0;
        if (app->tv && app->tv->ops->scan_info &&
            app->tv->ops->scan_info(app->tv, scan_ch, sizeof(scan_ch), &scan_pct, &scan_eta_s)) {
            char body[160], next_msg[160];
            snprintf(body, sizeof(body), _("app.scan.progress"), scan_ch, scan_pct);
            if (scan_eta_s > 0) {
                snprintf(next_msg, sizeof(next_msg),
                         _("app.scan.remaining_autoplay"),
                         scan_eta_s / 60, scan_eta_s % 60);
            } else {
                snprintf(next_msg, sizeof(next_msg),
                         _("app.scan.epg_wait"));
            }
            augma_error_info(&app->startup_error, "SETUP_SCAN",
                             _("app.setup.scan_in_progress"), body, next_msg);
            if (!augma_ui_is_menu_open(app->ui) && !augma_ui_is_scan_wizard_open(app->ui)) {
                augma_ui_show_alert(app->ui, &app->startup_error, false, (int64_t)augma_monotonic_ms());
                mark_dirty(app);
            }
            if (app->loop) {
                if (app->retry_timer_id > 0) augma_loop_cancel_timer(app->loop, app->retry_timer_id);
                app->retry_timer_id = augma_loop_add_timer(app->loop, 5000, false, on_retry_timer, app);
            }
            return;
        }
        if (!augma_ui_is_scan_wizard_open(app->ui)) {
            open_scan_wizard(app, NULL, false);
        }
        return;
    }
    if (ok) {
        app->retry_attempt = 0;
        app->model.tv_loaded = true;
        app->model.tv_failed = false;
        if (!app->startup_pending &&
            app->model.live_state != LIVE_FAILED &&
            app->model.live_state != LIVE_TUNING) {
            augma_ui_clear_error_alert(app->ui);
        }
        rebuild_settings(app);

        if (!app->first_refresh_done) {
            app->first_refresh_done = true;
            bool autoplay = app->cfg.autoplay && !app->skip_startup_autoplay && !app->standby_active;
            app->skip_startup_autoplay = false;
            uint64_t want = app->state.last_service;
            const AugmaService *s = augma_model_find_service(&app->model, want);
            if (!s || !augma_model_service_playable(&app->model, s)) {
                size_t n = augma_model_service_count(&app->model);
                for (size_t i = 0; i < n; i++) {
                    const AugmaService *cand = augma_model_service_at(&app->model, i);
                    if (cand && augma_model_service_playable(&app->model, cand)) {
                        s = cand;
                        break;
                    }
                }
            }
            if (s) {
                app->model.current_service = s->id;
                if (autoplay) {
                    intent_tune(app, s->id);
                } else if (app->tv && app->tv->ops->fetch_programs) {
                    app->tv->ops->fetch_programs(app->tv, s->id, NULL, NULL);
                    startup_ready(app);
                }
            }
        } else if (!augma_ui_is_scan_wizard_open(app->ui) &&
                   app->startup_pending && app->cfg.autoplay && app->model.current_service &&
                   app->model.live_state == LIVE_FAILED) {
            intent_tune(app, app->model.current_service);
        }
        mark_dirty(app);
    } else {
        app->model.tv_failed = true;
        if (err && app->startup_pending && strcmp(err->code, AUGMA_ERR_CH_NOT_FOUND) == 0) {
            open_scan_wizard(app, NULL, false);
            return;
        }
        if (is_scan_running_now()) {
            schedule_tv_retry(app);
            mark_dirty(app);
            return;
        }
        if (err && app->startup_pending) {
            app->startup_error = *err;
            format_startup_retry_hint(app, app->startup_error.next, sizeof(app->startup_error.next));
            if (app->startup_timed_out && !augma_ui_is_scan_wizard_open(app->ui)) {
                augma_ui_show_alert(app->ui, &app->startup_error, true, (int64_t)augma_monotonic_ms());
            }
        } else if (err) {
            if (!augma_ui_is_menu_open(app->ui) && !augma_ui_is_scan_wizard_open(app->ui)) {
                augma_ui_show_alert(app->ui, err, true, (int64_t)augma_monotonic_ms());
                reschedule_ui_timer(app);
            }
        }
        schedule_tv_retry(app);
        mark_dirty(app);
    }
}

static void on_retry_timer(void *ud) {
    AugmaApp *app = ud;
    app->retry_timer_id = 0;
    do_tv_refresh(app);
}

static void schedule_tv_retry(AugmaApp *app) {
    if (!app->loop) return;
    static const uint32_t BACKOFF_MS[] = { 2000, 5000, 15000, 30000 };
    int idx = app->retry_attempt < 4 ? app->retry_attempt : 3;
    app->retry_attempt++;
    if (app->retry_timer_id > 0) augma_loop_cancel_timer(app->loop, app->retry_timer_id);
    app->retry_timer_id = augma_loop_add_timer(app->loop, BACKOFF_MS[idx], false, on_retry_timer, app);
}

static void do_tv_refresh(AugmaApp *app) {
    if (app->tv && app->tv->ops->refresh) {
        app->tv->ops->refresh(app->tv, on_tv_refresh_done, app);
    }
}

static void intent_cancel_startup(void *ud) {
    AugmaApp *app = ud;
    close_databroadcast(app);
    app->skip_startup_autoplay = !app->first_refresh_done;
    app->preflight_seq++;
    app->pending_tune_service = 0;
    startup_ready(app);
    augma_player_router_stop(app->router, NULL, NULL);
}

static void intent_retry(void *ud) {
    AugmaApp *app = ud;
    app->retry_attempt = 0;
    if (app->retry_timer_id > 0) {
        augma_loop_cancel_timer(app->loop, app->retry_timer_id);
        app->retry_timer_id = 0;
    }
    do_tv_refresh(app);
    if (!app->startup_pending && app->model.current_service &&
        (app->model.live_state == LIVE_FAILED || app->model.live_state == LIVE_TUNING)) {
        intent_tune(app, app->model.current_service);
    }
}

static void intent_audio_next(void *ud) {
    AugmaApp *app = ud;
    if (!augma_player_router_audio_next(app->router)) {
        AugmaError info;
        augma_error_info(&info, "AUDIO_UNAVAILABLE", _("app.audio.switch"), _("app.audio.unavailable"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
    }
}

static bool on_open_databroadcast_setting(void *ud) {
    return open_databroadcast((AugmaApp *)ud);
}

static void intent_volume_step(void *ud, int32_t delta) {
    AugmaApp *app = ud;
    int32_t next = app->model.audio_volume + delta;
    if (next < 0) next = 0;
    if (next > 100) next = 100;
    bool next_muted = (delta != 0) ? false : app->model.audio_muted;
    apply_audio_volume(app, next, next_muted, true);
    AUGMA_INFO("audio", "volume=%d%% muted=%d", (int)app->model.audio_volume,
               app->model.audio_muted ? 1 : 0);
}

static void intent_volume_toggle_mute(void *ud) {
    AugmaApp *app = ud;
    apply_audio_volume(app, app->model.audio_volume, !app->model.audio_muted, true);
    AUGMA_INFO("audio", "volume=%d%% muted=%d", (int)app->model.audio_volume,
               app->model.audio_muted ? 1 : 0);
}

static void on_volume_changed(void *ud, int32_t volume) {
    AugmaApp *app = ud;
    bool next_muted = (volume > 0) ? false : app->model.audio_muted;
    apply_audio_volume(app, volume, next_muted, true);
    mark_dirty(app);
}

static void on_mute_changed(void *ud, bool muted) {
    AugmaApp *app = ud;
    apply_audio_volume(app, app->model.audio_volume, muted, true);
    mark_dirty(app);
}

static void on_theme_changed(void *ud, const char *theme_name) {
    AugmaApp *app = ud;
    const AugmaThemeOps *ops = augma_theme_find(theme_name);
    if (!ops) return;
    AugmaThemeEnv env = {
        .font_family = app->cfg.font_ui,
        .locale = app->cfg.locale,
        .assets_dir = NULL,
    };
    AugmaTheme *nt = ops->create(&env);
    if (!nt) return;
    if (app->theme && app->theme->ops->destroy) app->theme->ops->destroy(app->theme);
    app->theme = nt;
    if (nt->ops->prewarm) {
        AugmaView tools, settings_view;
        augma_ui_build_tools_view(app->ui, &app->model, &tools);
        augma_ui_build_settings_view(app->ui, &app->model, &settings_view);
        nt->ops->prewarm(nt, &tools, &settings_view, app->settings);
    }
    augma_strlcpy(app->state.theme, theme_name, sizeof(app->state.theme));
    augma_state_save(app->cfg.state_dir, &app->state);
    mark_dirty(app);
}

static void on_color_scheme_changed(void *ud, AugmaColorScheme scheme) {
    AugmaApp *app = ud;
    app->cfg.color_scheme = scheme;
    app->model.color_scheme = scheme;
    augma_strlcpy(app->state.color_scheme,
                  scheme == AUGMA_SCHEME_DARK ? "dark" : "light",
                  sizeof(app->state.color_scheme));
    augma_state_save(app->cfg.state_dir, &app->state);
    mark_dirty(app);
}

static void on_os_telemetry_changed(void *ud, bool enabled) {
    AugmaApp *app = ud;
    app->model.os_telemetry = enabled;
    mark_dirty(app);
}

static void on_open_about(void *ud) {
    AugmaApp *app = ud;
    augma_ui_show_about(app->ui, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
}

static void on_banner_timeout_changed(void *ud, int32_t timeout_ms) {
    AugmaApp *app = ud;
    app->cfg.banner_timeout_ms = timeout_ms;
    AugmaUiConfig uic = {
        .splash_timeout_ms = app->cfg.splash_timeout_ms,
        .banner_timeout_ms = app->cfg.banner_timeout_ms,
        .zap_timeout_ms = app->cfg.zap_timeout_ms,
        .direct_timeout_ms = app->cfg.direct_timeout_ms,
        .alert_timeout_ms = app->cfg.alert_timeout_ms,
        .volume_timeout_ms = app->cfg.volume_timeout_ms,
        .repeat_hz = app->cfg.repeat_hz,
        .transitions = app->cfg.transitions,
        .power_action = app->cfg.power_action,
        .zap_mode = app->cfg.zap_mode,
        .zap_mode_explicit = app->cfg.zap_mode_explicit,
        .color_bands = { app->cfg.color_bands[0], app->cfg.color_bands[1],
                         app->cfg.color_bands[2], app->cfg.color_bands[3] },
    };
    augma_ui_set_config(app->ui, &uic);
    app->state.banner_timeout_ms = timeout_ms;
    augma_state_save(app->cfg.state_dir, &app->state);
}

static void on_startup_changed(void *ud, bool autoplay, bool standby) {
    AugmaApp *app = ud;
    app->cfg.autoplay = autoplay;
    augma_strlcpy(app->cfg.power_action, standby ? "standby" : "none", sizeof(app->cfg.power_action));
    app->state.autoplay = autoplay;
    augma_strlcpy(app->state.power_action, app->cfg.power_action, sizeof(app->state.power_action));
    augma_state_save(app->cfg.state_dir, &app->state);
}

static bool on_startup_mode_changed(void *ud, bool standby) {
    AugmaApp *app = ud;
    if (!app->system_ops || !app->system_ops->set_startup_standby) return false;
    if (!app->system_ops->set_startup_standby(NULL, app->cfg.state_dir, standby)) return false;
    app->state.startup_standby = standby;
    app->cfg.startup_standby = standby;
    return true;
}

static void recreate_tv_backend(AugmaApp *app, const char *adapter, const char *endpoint) {
    if (app->tv && app->tv->ops->destroy) {
        app->tv->ops->destroy(app->tv);
        app->tv = NULL;
    }
    const AugmaTvBackendOps *ops = augma_find_tv_backend(adapter);
    if (!ops) {
        AUGMA_ERR("tv", "unknown backend: %s", adapter);
        app->model.tv = NULL;
        app->model.tv_failed = true;
        rebuild_settings(app);
        return;
    }

    struct json_object *tv_cfg = augma_json_merge(app->cfg.tv_json, NULL);
    json_object_object_add(tv_cfg, "adapter", json_object_new_string(ops->name));
    json_object_object_add(tv_cfg, "priority", json_object_new_int(app->cfg.tv_priority));
    json_object_object_add(tv_cfg, "max_force_priority",
                           json_object_new_int(app->cfg.tv_max_force_priority));
    if (endpoint && endpoint[0]) {
        json_object_object_add(tv_cfg, "endpoint", json_object_new_string(endpoint));
        for (size_t i = 0; i < app->cfg.n_endpoints; i++) {
            if (strcmp(app->cfg.endpoints[i].name, endpoint) == 0) {
                json_object_object_add(tv_cfg, "url", json_object_new_string(app->cfg.endpoints[i].url));
                json_object_object_add(tv_cfg, "remote_direct", json_object_new_boolean(strcmp(endpoint, "local") != 0));
                if (strcmp(endpoint, "local") != 0)
                    json_object_object_add(tv_cfg, "remote_bs4k_tlv", json_object_new_boolean(app->cfg.endpoints[i].stream_tlv));
                break;
            }
        }
    } else if (app->cfg.n_endpoints > 0) {
        json_object_object_add(tv_cfg, "url", json_object_new_string(app->cfg.endpoints[0].url));
    }

    AugmaError err = {0};
    app->tv = ops->create(&app->host, tv_cfg, &err);
    json_object_put(tv_cfg);
    app->model.tv = app->tv;
    rebuild_settings(app);
}

static void on_tv_changed(void *ud, const char *adapter, const char *endpoint) {
    AugmaApp *app = ud;
    if (app->logos) augma_logo_cache_clear(app->logos);
    close_databroadcast(app);
    app->preflight_seq++;
    if (app->model.current_service) app->state.last_service = app->model.current_service;
    app->first_refresh_done = false;
    if (app->router) augma_player_router_stop(app->router, NULL, NULL);
    app->model.live_state = LIVE_IDLE;
    app->had_live_playing = false;
    augma_strlcpy(app->cfg.tv_adapter, adapter, sizeof(app->cfg.tv_adapter));
    if (endpoint && endpoint[0]) augma_strlcpy(app->cfg.tv_endpoint, endpoint, sizeof(app->cfg.tv_endpoint));
    augma_strlcpy(app->state.tv_adapter, app->cfg.tv_adapter, sizeof(app->state.tv_adapter));
    augma_strlcpy(app->state.tv_endpoint, app->cfg.tv_endpoint, sizeof(app->state.tv_endpoint));
    augma_state_save(app->cfg.state_dir, &app->state);
    recreate_tv_backend(app, app->cfg.tv_adapter, app->cfg.tv_endpoint);
    do_tv_refresh(app);
}

static void on_tv_priority_mode_changed(void *ud, const char *mode) {
    AugmaApp *app = ud;
    if (!app || !mode || !mode[0]) return;
    bool is_remote = (strcmp(mode, "remote") == 0);
    const char *norm = is_remote ? "remote" : "local";
    int32_t prio = is_remote ? 0 : 1;

    augma_strlcpy(app->cfg.tv_priority_mode, norm, sizeof(app->cfg.tv_priority_mode));
    app->cfg.tv_priority = prio;
    augma_strlcpy(app->state.tv_priority_mode, norm, sizeof(app->state.tv_priority_mode));
    augma_state_save(app->cfg.state_dir, &app->state);
    if (app->tv && app->tv->ops->set_priority) {
        app->tv->ops->set_priority(app->tv, prio);
    }
    AUGMA_INFO("tuner", "priority_mode=%s (X-Mirakurun-Priority=%d)", norm, (int)prio);

    if (app->model.current_service && !app->standby_active &&
        (app->model.live_state == LIVE_PLAYING || app->model.live_state == LIVE_TUNING)) {
        execute_tune_now(app, app->model.current_service, NULL);
    }
}

static bool on_endpoints_changed(void *ud, const AugmaTvEndpoint *items, size_t count, const char *selected) {
    AugmaApp *app = ud;
    bool active_found = false, active_changed = false;
    for (size_t i = 0; i < count; i++) {
        if (!strcmp(items[i].name, app->cfg.tv_endpoint)) {
            active_found = true;
            for (size_t k = 0; k < app->cfg.n_endpoints; k++)
                if (!strcmp(app->cfg.endpoints[k].name, items[i].name))
                    active_changed = strcmp(app->cfg.endpoints[k].url, items[i].url) ||
                                     app->cfg.endpoints[k].stream_tlv != items[i].stream_tlv;
        }
    }
    AugmaConfig cfg = app->cfg;
    memcpy(cfg.endpoints, items, count * sizeof(*items));
    cfg.n_endpoints = count;
    if (!augma_endpoints_save(&cfg)) return false;
    memcpy(app->cfg.endpoints, items, count * sizeof(*items));
    app->cfg.n_endpoints = count;
    (void)selected;
    if (!active_found) on_tv_changed(app, app->cfg.tv_adapter, "local");
    else if (active_changed) on_tv_changed(app, app->cfg.tv_adapter, app->cfg.tv_endpoint);
    return true;
}

static bool on_local_config_upsert(void *ud, const char *kind, const char *name,
                                   const char *value, const char *types,
                                   char *error, size_t error_size) {
    AugmaApp *app = ud;
    bool ok = augma_tuner_config_upsert(kind, name, value, types, error, error_size);
    if (ok) {
        begin_mirakc_sync(app, 25000);
        app->tuner_refresh_pending = true;
    }
    return ok;
}

static void on_poll_timer(void *ud) {
    AugmaApp *app = ud;
    if (app->device) augma_device_poll(app->device);
    if (app->volatile_visible) {
        augma_settings_refresh_category(app->settings, app->volatile_cat);
    }
    if (!app->inline_worker) {
        bool scanning = false;
        int pct = 0, eta_s = 0, locked = 0;
        char cur_ch[48], found_list[160];
        augma_tuner_scan_status(&scanning, cur_ch, sizeof(cur_ch),
                                &pct, &eta_s, &locked,
                                found_list, sizeof(found_list));
        if (scanning && augma_ui_is_scan_wizard_open(app->ui)) {
            AugmaScanChannelEntry entries[64];
            size_t n_ent = augma_tuner_scan_get_items(entries, 64);
            augma_ui_update_scan_wizard(app->ui, true, false,
                                        pct, eta_s, locked, 0,
                                        cur_ch, entries, n_ent);
            mark_dirty(app);
        }
        int added_chs = 0, locked_chs = 0;
        if (augma_tuner_scan_poll_result(&added_chs, &locked_chs)) {
            app->scan_last_added = added_chs;
            app->scan_last_locked = locked_chs;
            begin_mirakc_sync(app, 45000);
            app->tuner_refresh_pending = true;

            if (added_chs < 0) {
                char err_detail[160] = {0};
                augma_tuner_scan_phase(err_detail, sizeof(err_detail));
                const char *msg = err_detail[0] ? err_detail : (cur_ch[0] ? cur_ch : "unknown");
                AugmaError error;
                augma_error_set(&error, AUGMA_ERR_SCAN_FAILED, "%s", msg);
                augma_ui_set_scan_wizard_error(app->ui, msg);
                augma_ui_show_alert(app->ui, &error, false, (int64_t)augma_monotonic_ms());
                reschedule_ui_timer(app);
            } else {
                AugmaScanChannelEntry entries[64];
                size_t n_ent = augma_tuner_scan_get_items(entries, 64);
                augma_tuner_scan_status(&scanning, cur_ch, sizeof(cur_ch),
                                        &pct, &eta_s, &locked,
                                        found_list, sizeof(found_list));
                augma_ui_update_scan_wizard(app->ui, false, false,
                                            100, 0, locked_chs, added_chs,
                                            _("app.scan.syncing"), entries, n_ent);
                augma_ui_set_scan_wizard_sync(app->ui, true, _("app.scan.syncing"), 100, 0);
                if (!augma_ui_is_scan_wizard_open(app->ui)) {
                    app->scan_result_pending_notify = true;
                    AugmaError info;
                    char msg[224];
                    snprintf(msg, sizeof(msg),
                             _("app.scan.complete_syncing"),
                             locked_chs, added_chs);
                    augma_error_info(&info, "SCAN_SYNC", _("app.scan.title"), msg, "");
                    augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
                    reschedule_ui_timer(app);
                }
            }
            mark_dirty(app);
        }
        if (app->tuner_refresh_pending && !scanning) {
            app->tuner_refresh_pending = false;
            do_tv_refresh(app);
        } else if (!scanning && !app->mirakc_sync_pending && ++app->tuner_poll_tick >= 3) {
            app->tuner_poll_tick = 0;
            char added_names[160];
            if (augma_tuner_hotplug_sync(app->cfg.tv_endpoint,
                                         added_names, sizeof(added_names)) > 0) {
                AugmaError info;
                char msg[224];
                snprintf(msg, sizeof(msg),
                         _("app.tuner.added"), added_names);
                augma_error_info(&info, "TUNER_ADDED", _("app.tuner.add.title"), msg, "");
                augma_ui_show_alert(app->ui, &info, false,
                                    (int64_t)augma_monotonic_ms());
                reschedule_ui_timer(app);
                begin_mirakc_sync(app, 25000);
                if (augma_tuner_scan_gr_async(app->cfg.tv_endpoint, true, false, -1)) {
                    open_scan_wizard(app, "GR", false);
                }
                refresh_wizard_tuners(app);
                app->tuner_refresh_pending = true;
                mark_dirty(app);
            }
        }
    }
}

static void on_epg_timer(void *ud) {
    AugmaApp *app = ud;
    if (is_scan_running_now() || app->mirakc_sync_pending) return;
    if (app->tv && app->tv->ops->fetch_programs && app->model.current_service) {
        app->tv->ops->fetch_programs(app->tv, app->model.current_service, NULL, NULL);
    }
}

AugmaApp *augma_app_new(const AugmaConfig *cfg, bool inline_worker) {
    AugmaApp *app = calloc(1, sizeof(*app));
    if (!app) return NULL;
    app->inline_worker = inline_worker;
    app->state.banner_timeout_ms = -1;
    app->state.volume = -1;
    app->cfg = *cfg;
    if (cfg->tv_json) app->cfg.tv_json = json_object_get(cfg->tv_json);
    if (cfg->players_json) app->cfg.players_json = json_object_get(cfg->players_json);
    if (cfg->device_modules_json) app->cfg.device_modules_json = json_object_get(cfg->device_modules_json);

    app->system_ops = augma_find_system_ops(app->cfg.startup_mode_nvram ? "xcode6" : "posix");
    if (!app->system_ops) app->system_ops = &augma_system_posix;

    if (!inline_worker) {
        augma_endpoints_load(&app->cfg);
        augma_state_load(app->cfg.state_dir, &app->state);
        app->cfg.startup_standby = app->system_ops->get_startup_standby(
            NULL, app->cfg.state_dir, app->state.startup_standby);
        if (app->state.theme[0]) augma_strlcpy(app->cfg.theme, app->state.theme, sizeof(app->cfg.theme));
        if (strcmp(app->state.color_scheme, "dark") == 0) app->cfg.color_scheme = AUGMA_SCHEME_DARK;
        else if (strcmp(app->state.color_scheme, "light") == 0) app->cfg.color_scheme = AUGMA_SCHEME_LIGHT;
        if (app->state.banner_timeout_ms >= 0) app->cfg.banner_timeout_ms = app->state.banner_timeout_ms;
        if (app->state.autoplay >= 0) app->cfg.autoplay = app->state.autoplay != 0;
        if (app->state.power_action[0]) augma_strlcpy(app->cfg.power_action, app->state.power_action, sizeof(app->cfg.power_action));
        if (app->state.tv_adapter[0]) augma_strlcpy(app->cfg.tv_adapter, app->state.tv_adapter, sizeof(app->cfg.tv_adapter));
        if (app->state.tv_endpoint[0]) augma_strlcpy(app->cfg.tv_endpoint, app->state.tv_endpoint, sizeof(app->cfg.tv_endpoint));
        if (strcmp(app->state.tv_priority_mode, "local") == 0 ||
            strcmp(app->state.tv_priority_mode, "remote") == 0) {
            augma_strlcpy(app->cfg.tv_priority_mode, app->state.tv_priority_mode,
                          sizeof(app->cfg.tv_priority_mode));
            app->cfg.tv_priority = (strcmp(app->cfg.tv_priority_mode, "remote") == 0) ? 0 : 1;
        }
    }

    char message_locale[sizeof(app->cfg.locale) + 4];
    snprintf(message_locale, sizeof(message_locale), "%s:ja", app->cfg.locale);
    for (char *p = message_locale; *p; p++) if (*p == '-') *p = '_';
    setenv("LANGUAGE", message_locale, 1);
    setlocale(LC_MESSAGES, "ja_JP.UTF-8");
    bindtextdomain("augma", inline_worker ? AUGMA_BUILD_LOCALEDIR : AUGMA_LOCALEDIR);
    bind_textdomain_codeset("augma", "UTF-8");
    augma_error_set_locale(app->cfg.locale);
    app->loop = augma_loop_new();
    app->worker = inline_worker ? augma_worker_new_inline(app->loop) : augma_worker_new(app->loop);
    app->host = (AugmaHost){
        .startup_standby = app->cfg.startup_standby,
        .root_overlayfs = root_is_overlayfs(),
        .loop = app->loop,
        .worker = app->worker,
        .window_worker = inline_worker ? augma_worker_new_inline(app->loop) : augma_worker_new(app->loop),
        .state_dir = app->cfg.state_dir,
        .locale = app->cfg.locale,
        .emit = on_host_emit,
        .app = app,
#ifdef AUGMA_HAVE_CAPTION
        .prepare_stream = prepare_caption,
        .begin_media_events = begin_media_events,
#endif
        .media_event = media_event,
    };

    if (!inline_worker) {
        app->broadcast_clock = augma_clock_service_new(app->cfg.state_dir, app->system_ops);
        if (app->broadcast_clock) {
            app->clock_taps[0] = *augma_clock_service_tap(app->broadcast_clock);
            app->host.stream_taps = app->clock_taps;
            app->host.n_stream_taps = 1;
        }
    }

    app->keymap = augma_keymap_load(app->cfg.keymap);
    augma_remote_derive_from_keymap(&app->cfg.remote, app->keymap);

    const AugmaThemeOps *tops = augma_theme_find(app->cfg.theme);
    if (!tops) tops = augma_theme_at(0);
    AugmaThemeEnv tenv = {
        .font_family = app->cfg.font_ui,
        .locale = app->cfg.locale,
        .assets_dir = NULL,
    };
    app->theme = tops->create(&tenv);

    app->settings = augma_settings_registry_new();
    AugmaCoreSettingsCallbacks cbs = {
        .ud = app,
        .on_theme_changed = on_theme_changed,
        .on_color_scheme_changed = on_color_scheme_changed,
        .on_banner_timeout_changed = on_banner_timeout_changed,
        .on_startup_changed = on_startup_changed,
        .on_startup_mode_changed = on_startup_mode_changed,
        .on_tv_changed = on_tv_changed,
        .on_tv_priority_mode_changed = on_tv_priority_mode_changed,
        .on_endpoints_changed = on_endpoints_changed,
        .on_os_telemetry_changed = on_os_telemetry_changed,
        .on_open_about = on_open_about,
        .on_volume_changed = on_volume_changed,
        .on_mute_changed = on_mute_changed,
        .on_audio_next = intent_audio_next,
        .on_open_databroadcast = on_open_databroadcast_setting,
        .on_factory_reset = on_factory_reset,
        .on_local_config_upsert = on_local_config_upsert,
        .factory_reset_available = app->host.root_overlayfs,
        .get_hidden_count = app_get_hidden_count,
        .on_unhide_all_channels = app_unhide_all_channels,
    };
    app->core_settings = augma_core_settings_new(&app->cfg, &cbs);

    AugmaError err = {0};
    app->router = augma_player_router_create(&app->host, app->cfg.players_json, &err);
    AugmaPluginSessionCallbacks db_cbs = {
        .ud = app,
        .on_ready = on_db_ready,
        .on_video_rect = on_db_video_rect,
        .on_caption_subscription = on_db_caption_subscription,
        .on_exited = on_db_exited,
        .attach_feed = plugin_attach_feed,
        .detach_feed = plugin_detach_feed,
    };
    if (!app->inline_worker) app->plugins = augma_process_plugins_new(app->loop, app->cfg.state_dir, app->cfg.locale, &db_cbs);
    app->device = augma_device_create(&app->host, app->cfg.device_modules_json, &err);
    app->logos = augma_logo_cache_new(&app->host, app->cfg.state_dir);

    int32_t init_vol = (app->state.volume >= 0 && app->state.volume <= 100) ? app->state.volume : 100;
    bool init_muted = (app->state.volume >= 0) ? app->state.muted : false;
    apply_audio_volume(app, init_vol, init_muted, false);

    app->model.device = app->device;
    app->model.settings = app->settings;
    app->model.locale = app->cfg.locale;
    app->model.color_scheme = app->cfg.color_scheme;
    app->model.remote = app->cfg.remote;
    app->model.databroadcast_supported = augma_process_plugins_can_activate(app->plugins, "data");
    app->model.video_rect.mode = AUGMA_VRECT_RESET;
    app->model.route_ud = app;
    app->model.is_service_playable = app_is_service_playable;
    app->model.is_service_hidden = app_is_service_hidden;
    app->model.player_badges = app_player_badges;
    app->model.service_logo = app_service_logo;

    augma_core_settings_set_remote(app->core_settings, &app->cfg.remote, app->model.databroadcast_supported);

    if (app->router) {
        size_t nr = augma_player_router_count(app->router);
        char pbuf[96] = {0};
        for (size_t i = 0; i < nr; i++) {
            const AugmaPlayerRoute *rt = augma_player_router_at(app->router, i);
            if (!rt || !rt->player) continue;
            if (pbuf[0]) strncat(pbuf, " + ", sizeof(pbuf) - strlen(pbuf) - 1);
            strncat(pbuf, rt->player->ops->name, sizeof(pbuf) - strlen(pbuf) - 1);
            const char *fstr = NULL;
            if ((rt->formats & AUGMA_FMT_TLV) && (rt->formats & AUGMA_FMT_TS)) fstr = "TLV/TS";
            else if (rt->formats & AUGMA_FMT_TLV) fstr = "MMT/TLV";
            else if (rt->formats & AUGMA_FMT_TS) fstr = "MPEG-TS";
            if (fstr) {
                strncat(pbuf, " (", sizeof(pbuf) - strlen(pbuf) - 1);
                strncat(pbuf, fstr, sizeof(pbuf) - strlen(pbuf) - 1);
                strncat(pbuf, ")", sizeof(pbuf) - strlen(pbuf) - 1);
            }
        }
        augma_strlcpy(app->model.about_player, pbuf, sizeof(app->model.about_player));
    }

    recreate_tv_backend(app, app->cfg.tv_adapter, app->cfg.tv_endpoint);

    AugmaUiConfig uic = {
        .splash_timeout_ms = app->cfg.splash_timeout_ms,
        .banner_timeout_ms = app->cfg.banner_timeout_ms,
        .zap_timeout_ms = app->cfg.zap_timeout_ms,
        .direct_timeout_ms = app->cfg.direct_timeout_ms,
        .alert_timeout_ms = app->cfg.alert_timeout_ms,
        .volume_timeout_ms = app->cfg.volume_timeout_ms,
        .repeat_hz = app->cfg.repeat_hz,
        .transitions = app->cfg.transitions,
        .power_action = app->cfg.power_action,
        .zap_mode = app->cfg.zap_mode,
        .zap_mode_explicit = app->cfg.zap_mode_explicit,
        .color_bands = { app->cfg.color_bands[0], app->cfg.color_bands[1],
                         app->cfg.color_bands[2], app->cfg.color_bands[3] },
    };
    AugmaUiIntents intents = {
        .tune = intent_tune,
        .tune_force = intent_tune_force,
        .standby = intent_standby,
        .confirm_setting = intent_confirm_setting,
        .want_programs = intent_want_programs,
        .want_program_window = intent_want_program_window,
        .setting_set = intent_setting_set,
        .setting_invoke = intent_setting_invoke,
        .ota_close = intent_ota_close,
        .settings_visible = intent_settings_visible,
        .retry = intent_retry,
        .cancel_startup = intent_cancel_startup,
        .volume_step = intent_volume_step,
        .volume_toggle_mute = intent_volume_toggle_mute,
        .audio_next = intent_audio_next,
        .scan_wizard_start = intent_scan_wizard_start,
        .scan_wizard_stop = intent_scan_wizard_stop,
        .scan_wizard_toggle_tuner = intent_scan_wizard_toggle_tuner,
        .scan_wizard_toggle_pin = intent_scan_wizard_toggle_pin,
        .scan_wizard_toggle_hide = intent_scan_wizard_toggle_hide,
        .scan_wizard_close = intent_scan_wizard_close,
        .scan_wizard_start_tv = intent_scan_wizard_start_tv,
    };
    app->ui = augma_ui_new(&uic, &intents, app);
    if (app->theme->ops->prewarm) {
        AugmaView tools, settings_view;
        augma_ui_build_tools_view(app->ui, &app->model, &tools);
        augma_ui_build_settings_view(app->ui, &app->model, &settings_view);
        app->theme->ops->prewarm(app->theme, &tools, &settings_view, app->settings);
    }
    return app;
}

void augma_app_free(AugmaApp *app) {
    if (!app) return;
    augma_app_stop(app);
    if (app->host.window_worker) { augma_worker_free(app->host.window_worker); app->host.window_worker = NULL; }
    if (app->worker) { augma_worker_free(app->worker); app->worker = NULL; }
    if (app->ui) augma_ui_free(app->ui);
    if (app->tv && app->tv->ops->destroy) app->tv->ops->destroy(app->tv);
    augma_process_plugins_free(app->plugins);
    if (app->router) augma_player_router_destroy(app->router);
#ifdef AUGMA_HAVE_CAPTION
    augma_caption_session_free(app->caption);
#endif
    if (app->broadcast_clock) augma_clock_service_release(app->broadcast_clock);
    if (app->device) augma_device_destroy(app->device);
    if (app->logos) augma_logo_cache_free(app->logos);
    if (app->core_settings) augma_core_settings_free(app->core_settings);
    if (app->settings) augma_settings_registry_free(app->settings);
    if (app->theme && app->theme->ops->destroy) app->theme->ops->destroy(app->theme);
    if (app->keymap) augma_keymap_free(app->keymap);
    if (app->loop) augma_loop_free(app->loop);
    augma_config_free(&app->cfg);
    free(app);
}

void augma_app_set_dirty_cb(AugmaApp *app, AugmaViewDirtyCb cb, void *ud) {
    if (!app) return;
    app->dirty_cb = cb;
    app->dirty_ud = ud;
}

void augma_app_set_renderer_info(AugmaApp *app, const char *info) {
    if (app && app->core_settings) {
        augma_core_settings_set_renderer_info(app->core_settings, info);
    }
}

void augma_app_start(AugmaApp *app) {
    if (!app) return;
    if (app->cfg.startup_standby) {
        augma_ui_start_standby(app->ui, (int64_t)augma_monotonic_ms());
        intent_standby(app, true);
    } else {
        app->startup_pending = true;
        augma_error_set(&app->startup_error, AUGMA_ERR_TUNER_UNREACHABLE, "%s", app->cfg.tv_endpoint);
        if (app->loop) app->startup_timer_id = augma_loop_add_timer(app->loop, 15000, false, startup_timeout, app);
        augma_ui_show_splash(app->ui, (int64_t)augma_monotonic_ms());
        augma_ui_hold_splash(app->ui, true, (int64_t)augma_monotonic_ms());
    }
    reschedule_ui_timer(app);
    if (!app->inline_worker) {
        (void)augma_tuner_hotplug_sync(app->cfg.tv_endpoint, NULL, 0);
        if (augma_tuner_scan_gr_async(app->cfg.tv_endpoint, true, false, -1)) {
            open_scan_wizard(app, "GR", false);
        }
    }
    if (!is_scan_running_now()) {
        do_tv_refresh(app);
    }
    if (app->loop) {
        app->poll_timer_id = augma_loop_add_timer(app->loop, 1000, true, on_poll_timer, app);
        uint32_t epg_ms = (uint32_t)(app->cfg.epg_refresh_s > 10 ? app->cfg.epg_refresh_s : 120) * 1000U;
        app->epg_timer_id = augma_loop_add_timer(app->loop, epg_ms, true, on_epg_timer, app);
    }
}

void augma_app_stop(AugmaApp *app) {
    if (!app) return;
    if (app->setting_confirm_provider) intent_confirm_setting(app, false);
    close_databroadcast(app);
    augma_process_plugins_stop(app->plugins);
    if (app->loop) {
        if (app->startup_timer_id > 0) { augma_loop_cancel_timer(app->loop, app->startup_timer_id); app->startup_timer_id = 0; }
        if (app->ui_timer_id > 0) { augma_loop_cancel_timer(app->loop, app->ui_timer_id); app->ui_timer_id = 0; }
        if (app->poll_timer_id > 0) { augma_loop_cancel_timer(app->loop, app->poll_timer_id); app->poll_timer_id = 0; }
        if (app->epg_timer_id > 0) { augma_loop_cancel_timer(app->loop, app->epg_timer_id); app->epg_timer_id = 0; }
        if (app->retry_timer_id > 0) { augma_loop_cancel_timer(app->loop, app->retry_timer_id); app->retry_timer_id = 0; }
    }
    if (app->router) augma_player_router_stop(app->router, NULL, NULL);
#ifdef AUGMA_HAVE_CAPTION
    augma_caption_session_free(app->caption);
    app->caption = NULL;
    mark_dirty(app);
#endif
}

static bool is_tier1_always_osd_action(AugmaAction a) {
    switch (a) {
    case ACT_POWER:
    case ACT_STANDBY:
    case ACT_OUTPUT_RESET:
    case ACT_VOL_UP:
    case ACT_VOL_DOWN:
    case ACT_MUTE:
    case ACT_AUDIO_TRACK:
    case ACT_SUBTITLE:
        return true;
    default:
        return false;
    }
}

static bool is_tier4_channel_action(AugmaAction a) {
    switch (a) {
    case ACT_CH_UP:
    case ACT_CH_DOWN:
    case ACT_BAND_GR:
    case ACT_BAND_BS:
    case ACT_BAND_CS:
    case ACT_BAND_BS4K:
    case ACT_BAND_NEXT:
        return true;
    default:
        return false;
    }
}

bool augma_app_handle_text_key(AugmaApp *app, uint32_t evdev_key, bool shift) {
    if (!app || !app->ui) return false;
    if (!augma_ui_handle_text_key(app->ui, evdev_key, shift)) return false;
    reschedule_ui_timer(app);
    mark_dirty(app);
    return true;
}

void augma_app_handle_action(AugmaApp *app, AugmaAction a, bool is_repeat) {
    if (!app || a == ACT_NONE) return;

    app->model.audio_switch_supported = (augma_player_router_caps(app->router) & AUGMA_CAP_AUDIO_NEXT) != 0;

    AugmaScreen scr = augma_ui_screen(app->ui);
    AugmaAction eff = (a == ACT_DISPLAY) ? ACT_INFO : a;

#ifdef AUGMA_HAVE_CAPTION
    if (a == ACT_SUBTITLE && !is_repeat &&
        !augma_ui_is_confirming_setting(app->ui) &&
        scr != SCREEN_STANDBY && scr != SCREEN_SPLASH) {
        app->state.caption_enabled = !app->state.caption_enabled;
        if (app->caption) augma_caption_session_enable(app->caption, app->state.caption_enabled);
        augma_state_save(app->cfg.state_dir, &app->state);
        AugmaError info;
        augma_error_info(&info, "CAPTION", _("app.caption.title"), app->state.caption_enabled ? _("app.toggle.on") : _("app.toggle.off"), "");
        augma_ui_show_alert(app->ui, &info, false, (int64_t)augma_monotonic_ms());
        reschedule_ui_timer(app);
        mark_dirty(app);
        return;
    }
#endif

    /* 5-tier key priority when Data Broadcast is active (#8 §3.6, #11, #18) */
    if (app->model.databroadcast_active) {
        /* Tier 1: Always OSD (power/volume/audio/subtitle/output_reset, or modal confirm/standby/splash) */
        if (is_tier1_always_osd_action(a) ||
            augma_ui_is_confirming_setting(app->ui) ||
            scr == SCREEN_STANDBY || scr == SCREEN_SPLASH) {
            goto route_osd;
        }

        /* Tier 2: OSD Menus over DB */
        if (a == ACT_MENU || a == ACT_TOOLS || a == ACT_EPG || augma_ui_is_menu_open(app->ui)) {
            goto route_osd;
        }

        /* Tier 3: Info Banner over DB (ACT_INFO / ACT_DISPLAY) */
        if (scr == SCREEN_INFO_BANNER) {
            if (eff == ACT_INFO || a == ACT_BACK) {
                goto route_osd;
            }
            if (is_tier4_channel_action(a)) {
                goto route_osd;
            }
            if (a == ACT_EXIT) {
                augma_ui_dismiss_overlay(app->ui, &app->model, (int64_t)augma_monotonic_ms());
                close_databroadcast(app);
                reschedule_ui_timer(app);
                return;
            }
            /* Dismiss banner and forward DB keys directly to DB instead of zapping */
            augma_ui_dismiss_overlay(app->ui, &app->model, (int64_t)augma_monotonic_ms());
            reschedule_ui_timer(app);
        } else if (eff == ACT_INFO) {
            goto route_osd;
        }

        /* Tier 4: Channel / Band keys in SCREEN_IDLE always tune in OSD (closing DB) */
        if (is_tier4_channel_action(a)) {
            goto route_osd;
        }

        /* Tier 5: DB keys in SCREEN_IDLE */
        if (a == ACT_EXIT) {
            if (!is_repeat) close_databroadcast(app);
            return;
        }

        AugmaPluginKey db_key;
        if (augma_action_to_plugin_key(a, &db_key)) {
            bool allow_repeat = (a == ACT_UP || a == ACT_DOWN || a == ACT_LEFT || a == ACT_RIGHT);
            if (!is_repeat || allow_repeat) {
                augma_process_plugins_key(app->plugins, db_key);
            }
            return;
        }

        /* Suppress OSD's IDLE numeric/direct-input zapping while DB is active */
        return;
    }

    /* Data Broadcast inactive: ACT_DATA launches DB from live view / banner / zap */
    if (a == ACT_DATA && !is_repeat &&
        !augma_ui_is_confirming_setting(app->ui) &&
        !augma_ui_is_menu_open(app->ui) &&
        scr != SCREEN_STANDBY && scr != SCREEN_SPLASH) {
        open_databroadcast(app);
        return;
    }

route_osd:
    augma_ui_action(app->ui, &app->model, a, is_repeat, (int64_t)augma_monotonic_ms());
    reschedule_ui_timer(app);
    mark_dirty(app);
}

#ifdef AUGMA_HAVE_CAPTION
size_t augma_app_prepare_caption(AugmaApp *app, uint16_t service_id, AugmaStreamTap *taps, size_t capacity) {
    if (!capacity) return 0;
    AugmaCaptionSession *s = augma_caption_session_new();
    if (!s) return 0;
    augma_caption_session_service(s, service_id);
    augma_caption_session_prefer_language(s, app->state.caption_language);
    augma_caption_session_enable(s, app->state.caption_enabled);
    augma_caption_session_free(app->caption);
    app->caption = s;
    app->caption_session_id++;
    taps[0] = *augma_caption_session_tap(s);
    mark_dirty(app);
    return 1;
}

bool augma_app_caption_active(AugmaApp *app) {
    return app && app->caption && app->state.caption_enabled && !app->databroadcast_caption_subscribed &&
           app->model.video_rect.mode != AUGMA_VRECT_HIDDEN;
}

int64_t augma_app_caption_next_ms(AugmaApp *app) {
    int64_t pts;
    if (!augma_app_caption_active(app) || !augma_player_router_clock(app->router, &pts)) return -1;
    return augma_caption_session_next_ms(app->caption, pts / 1000);
}

void augma_app_caption_paint(AugmaApp *app, cairo_t *cr) {
    int64_t pts;
    if (!augma_app_caption_active(app) || !augma_player_router_clock(app->router, &pts)) return;
    augma_caption_session_paint(app->caption, cr, pts / 1000);
}

bool augma_app_caption_bounds(AugmaApp *app, AugmaRect *rect, uint64_t *session_id, uint64_t *revision) {
    int64_t pts;
    int x, y, w, h;
    if (!rect || !augma_app_caption_active(app) || !augma_player_router_clock(app->router, &pts) ||
        !augma_caption_session_bounds(app->caption, pts / 1000, &x, &y, &w, &h, revision) || !w || !h) {
        return false;
    }
    *rect = (AugmaRect){ x, y, w, h };
    *session_id = app->caption_session_id;
    return true;
}
#endif

void augma_app_build_view(AugmaApp *app, AugmaView *out) {
    if (!app || !out) return;
    augma_ui_build_view(app->ui, &app->model, augma_wall_ms(), (int64_t)augma_monotonic_ms(), out);
}

AugmaLoop *augma_app_loop(AugmaApp *app) { return app ? app->loop : NULL; }
AugmaTheme *augma_app_theme(AugmaApp *app) { return app ? app->theme : NULL; }
AugmaKeymap *augma_app_keymap(AugmaApp *app) { return app ? app->keymap : NULL; }
AugmaUi *augma_app_ui(AugmaApp *app) { return app ? app->ui : NULL; }
AugmaModel *augma_app_model(AugmaApp *app) { return app ? &app->model : NULL; }
AugmaTvBackend *augma_app_tv(AugmaApp *app) { return app ? app->tv : NULL; }
AugmaLogoCache *augma_app_logos(AugmaApp *app) { return app ? app->logos : NULL; }
const AugmaConfig *augma_app_config(AugmaApp *app) { return app ? &app->cfg : NULL; }
