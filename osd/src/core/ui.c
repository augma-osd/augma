#include "core/i18n.h"
#include "core/ui.h"
#include "augma-build-config.h"
#include "core/errors.h"
#include "core/loop.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRAWER_VISIBLE_ROWS 6
#define SETTINGS_VISIBLE_ROWS 5
#define TOOLS_VISIBLE_ROWS 5
#define TOOLS_MAX_ITEMS 36

struct AugmaUi {
    AugmaUiConfig cfg;
    AugmaUiIntents intents;
    void *ud;

    AugmaScreen screen;
    AugmaScreen prev_screen;
    uint32_t serial;
    int64_t screen_enter_ms;
    int64_t screen_deadline_ms; /* -1 = none */
    bool splash_held;
    int64_t last_repeat_ms;
    size_t tools_cursor;
    size_t tools_scroll;
    int64_t sleep_deadline_ms;

    /* Active band memory (for band switch & last-watched per band) */
    char current_band[8];
    struct { char band[8]; uint64_t service; } band_last[8];
    size_t n_band_last;

    /* Drawer state */
    char drawer_tabs[6][8];
    size_t drawer_n_tabs;
    size_t drawer_tab;
    size_t drawer_cursor;
    size_t drawer_scroll;

    /* Settings state */
    size_t set_cat_idx;
    bool set_rail_focused;
    bool set_sources_open;
    int set_local_editor;
    size_t set_parent_cursor;
    size_t set_parent_scroll;
    bool set_logout_focused;
    size_t set_row_cursor;
    size_t set_row_scroll;
    char set_armed_id[64];
    bool set_value_editing;
    int32_t set_edit_value;
    bool set_cat_notified;
    AugmaSettingCategory set_notified_cat;
    bool text_editing;
    char text_value[256];
    char text_id[64];
    size_t text_key;
    bool text_qwerty;
    bool qr_active;
    bool about_card_open;
    char qr_title[64];
    char qr_text[256];
    int debug_right_taps;
    char debug_hint[96];
    int64_t debug_hint_deadline_ms;

    /* Numeric zap state (12-key + 3-digit) */
    bool zap_direct_mode;
    char zap_band[8];
    char zap_digits[4];
    size_t zap_n_digits;

    /* Independent alert overlay */
    bool alert_visible;
    bool setting_confirmation;
    bool toggle_confirm;
    char toggle_confirm_id[64];
    AugmaSettingValue toggle_confirm_val;
    bool alert_is_error;
    AugmaError alert_err;
    int64_t alert_deadline_ms; /* -1 = persistent */

    /* Independent volume OSD overlay */
    bool vol_visible;
    bool receiver_volume;
    int receiver_status;
    int64_t vol_deadline_ms;   /* -1 = none */

    /* SCREEN_ABOUT Easter Egg (1-1-0-7 / BLUE-RED-GREEN-YELLOW) */
    bool easter_egg_unlocked;
    AugmaAction egg_ring[4];
    size_t egg_len;

    /* SCREEN_TUNER_CONFLICT state (BLUEPRINT §6.4b) */
    uint64_t conflict_target_service;
    AugmaTunePreflight conflict_pf;
    size_t conflict_cursor;

    /* SCREEN_SCAN_WIZARD state */
    size_t scan_wiz_tab;
    bool scan_wiz_scanning;
    bool scan_wiz_syncing;
    bool scan_wiz_completed;
    bool scan_wiz_has_error;
    char scan_wiz_error_msg[128];
    char scan_wiz_tuner_summary[256];
    char scan_wiz_band[16];
    int32_t scan_wiz_pct;
    int32_t scan_wiz_eta_s;
    int32_t scan_wiz_locked;
    int32_t scan_wiz_added;
    char scan_wiz_cur_ch[48];
    AugmaScanChannelEntry scan_wiz_items[64];
    size_t scan_wiz_n_items;
    size_t scan_wiz_scroll;
    size_t scan_wiz_ch_cursor;
    AugmaTunerEntry scan_wiz_tuners[8];
    size_t scan_wiz_n_tuners;
    size_t scan_wiz_tuner_cursor;
    size_t scan_wiz_hdmi_cursor;
    size_t scan_wiz_cursor;
    bool scan_wiz_nav_focused;
    bool scan_wiz_action_open;
    size_t scan_wiz_action_cursor;
};

static bool scan_wiz_types_has_band(const char *types, const char *band) {
    if (!types || !band || !band[0]) return false;
    size_t blen = strlen(band);
    const char *p = types;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
        if ((size_t)(p - start) == blen && strncmp(start, band, blen) == 0) return true;
    }
    return false;
}

static size_t scan_wiz_available_bands(const AugmaUi *ui, const AugmaModel *m,
                                       char out_bands[][16], size_t max_out,
                                       char *indiv_summary, size_t sum_cap,
                                       char *indiv_csv, size_t csv_cap) {
    static const char *const CANON[4] = { "GR", "BS", "CS", "BS4K" };
    char indiv[4][16];
    size_t n_indiv = 0;

    if (indiv_summary && sum_cap > 0) indiv_summary[0] = '\0';
    if (indiv_csv && csv_cap > 0) indiv_csv[0] = '\0';

    for (size_t c = 0; c < 4; c++) {
        bool avail = false;
        if (ui && ui->scan_wiz_n_tuners > 0) {
            for (size_t i = 0; i < ui->scan_wiz_n_tuners; i++) {
                const AugmaTunerEntry *t = &ui->scan_wiz_tuners[i];
                if (t->online && t->enabled && scan_wiz_types_has_band(t->types, CANON[c])) {
                    avail = true;
                    break;
                }
            }
        } else if (m && augma_model_service_count(m) > 0) {
            for (size_t i = 0; i < augma_model_service_count(m); i++) {
                const AugmaService *s = augma_model_service_at(m, i);
                if (s && strcmp(s->type, CANON[c]) == 0) { avail = true; break; }
            }
        } else {
            avail = true;
        }
        if (avail && n_indiv < 4) {
            augma_strlcpy(indiv[n_indiv], CANON[c], sizeof(indiv[n_indiv]));
            if (indiv_summary && sum_cap > 0) {
                size_t cur = strlen(indiv_summary);
                snprintf(indiv_summary + cur, sum_cap - cur, "%s%s", n_indiv > 0 ? "/" : "", CANON[c]);
            }
            if (indiv_csv && csv_cap > 0) {
                size_t cur = strlen(indiv_csv);
                snprintf(indiv_csv + cur, csv_cap - cur, "%s%s", n_indiv > 0 ? "," : "", CANON[c]);
            }
            n_indiv++;
        }
    }

    if (ui && ui->scan_wiz_n_tuners == 0 && n_indiv == 0) {
        for (size_t c = 0; c < 4; c++) {
            augma_strlcpy(indiv[c], CANON[c], sizeof(indiv[c]));
            if (indiv_summary && sum_cap > 0) {
                size_t cur = strlen(indiv_summary);
                snprintf(indiv_summary + cur, sum_cap - cur, "%s%s", c > 0 ? "/" : "", CANON[c]);
            }
            if (indiv_csv && csv_cap > 0) {
                size_t cur = strlen(indiv_csv);
                snprintf(indiv_csv + cur, csv_cap - cur, "%s%s", c > 0 ? "," : "", CANON[c]);
            }
        }
        n_indiv = 4;
    }

    size_t count = 0;
    if (n_indiv >= 2 && count < max_out) {
        augma_strlcpy(out_bands[count++], "ALL", 16);
    }
    for (size_t i = 0; i < n_indiv && count < max_out; i++) {
        augma_strlcpy(out_bands[count++], indiv[i], 16);
    }
    return count;
}

static void scan_wiz_sync_band_selection(AugmaUi *ui, const AugmaModel *m) {
    if (!ui) return;
    char bands[6][16];
    size_t nb = scan_wiz_available_bands(ui, m, bands, 6, NULL, 0, NULL, 0);
    if (nb == 0) {
        ui->scan_wiz_band[0] = '\0';
        return;
    }
    for (size_t i = 0; i < nb; i++) {
        if (strcmp(ui->scan_wiz_band, bands[i]) == 0) return;
    }
    augma_strlcpy(ui->scan_wiz_band, bands[0], sizeof(ui->scan_wiz_band));
}

static const char *effective_zap_mode(const AugmaUi *ui, const AugmaModel *m) {
    if (!ui->cfg.zap_mode_explicit && m && m->remote.numpad == AUGMA_NUMPAD_DIGITS10) {
        return "digits";
    }
    return (ui->cfg.zap_mode && ui->cfg.zap_mode[0]) ? ui->cfg.zap_mode : "jp12";
}

static const char *effective_color_band(const AugmaUi *ui, int idx) {
    static const char *const DEF[4] = { "GR", "BS", "CS", "BS4K" };
    if (idx < 0 || idx >= 4) return "";
    return (ui->cfg.color_bands[idx] && ui->cfg.color_bands[idx][0])
        ? ui->cfg.color_bands[idx] : DEF[idx];
}

static const char *active_band(const AugmaUi *ui, const AugmaModel *m) {
    if (m && m->current_service) {
        const AugmaService *cur = augma_model_find_service(m, m->current_service);
        if (cur && cur->type[0]) return cur->type;
    }
    if (ui->current_band[0]) return ui->current_band;
    if (m && augma_model_service_count(m) > 0) {
        const AugmaService *s = augma_model_service_at(m, 0);
        if (s && s->type[0]) return s->type;
    }
    return "GR";
}

static void remember_band_service(AugmaUi *ui, const AugmaService *s) {
    if (!s || !s->type[0]) return;
    augma_strlcpy(ui->current_band, s->type, sizeof(ui->current_band));
    for (size_t i = 0; i < ui->n_band_last; i++) {
        if (strcmp(ui->band_last[i].band, s->type) == 0) {
            ui->band_last[i].service = s->id;
            return;
        }
    }
    if (ui->n_band_last < 8) {
        augma_strlcpy(ui->band_last[ui->n_band_last].band, s->type, 8);
        ui->band_last[ui->n_band_last].service = s->id;
        ui->n_band_last++;
    }
}

static void copy_program(AugmaViewProgram *dst, const AugmaProgram *src) {
    memset(dst, 0, sizeof(*dst));
    if (!src) return;
    dst->valid = true;
    dst->start_ms = src->start_ms;
    dst->duration_ms = src->duration_ms;
    augma_strlcpy(dst->title, src->title, sizeof(dst->title));
    augma_strlcpy(dst->synopsis, src->synopsis, sizeof(dst->synopsis));
}

static bool is_uhd_service(const AugmaService *s) {
    if (!s) return false;
    return s->service_type == 0xAD || strcmp(s->type, "BS4K") == 0 || strcmp(s->type, "CS4K") == 0;
}

static void populate_view_channel(AugmaViewChannel *dst, const AugmaModel *m,
                                  const AugmaService *s, int64_t wall_ms) {
    memset(dst, 0, sizeof(*dst));
    if (!s) return;
    augma_strlcpy(dst->network, s->type, sizeof(dst->network));
    augma_model_format_number(s, dst->number_text);
    if (s->remote_key >= 1 && s->remote_key <= 12) {
        bool show_rk = true;
        if (m) {
            if (m->remote.numpad == AUGMA_NUMPAD_NONE) show_rk = false;
            else if (m->remote.numpad == AUGMA_NUMPAD_DIGITS10 && s->remote_key > 10) show_rk = false;
        }
        if (show_rk) {
            snprintf(dst->remote_key_text, sizeof(dst->remote_key_text), "%u", (unsigned)s->remote_key);
        }
    }
    augma_strlcpy(dst->name, s->name, sizeof(dst->name));
    dst->is_uhd = is_uhd_service(s);
    dst->is_playing = (m && m->current_service == s->id);
    dst->playable = augma_model_service_playable(m, s);
    dst->logo = augma_model_service_logo(m, s);

    const AugmaProgram *progs[1] = {NULL};
    if (augma_model_programs(m, s->id, wall_ms, progs, 1) > 0 && progs[0] && progs[0]->start_ms <= wall_ms) {
        copy_program(&dst->now, progs[0]);
    }
}

static void rebuild_drawer_tabs(AugmaUi *ui, const AugmaModel *m) {
    ui->drawer_n_tabs = 0;
    augma_strlcpy(ui->drawer_tabs[ui->drawer_n_tabs++], "ALL", 8);
    /* Always include the 4 ARIB color-key bands in order (青 GR, 赤 BS, 緑 CS, 黄 BS4K) */
    for (int i = 0; i < 4 && ui->drawer_n_tabs < 6; i++) {
        const char *b = effective_color_band(ui, i);
        if (!b || !b[0]) continue;
        bool exists = false;
        for (size_t t = 0; t < ui->drawer_n_tabs; t++) {
            if (strcmp(ui->drawer_tabs[t], b) == 0) { exists = true; break; }
        }
        if (!exists) augma_strlcpy(ui->drawer_tabs[ui->drawer_n_tabs++], b, 8);
    }
    size_t n = augma_model_service_count(m);
    for (size_t i = 0; i < n && ui->drawer_n_tabs < 6; i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (!s || !s->type[0]) continue;
        if (augma_service_is_8k(s) && !augma_model_service_playable(m, s)) continue;
        bool exists = false;
        for (size_t t = 0; t < ui->drawer_n_tabs; t++) {
            if (strcmp(ui->drawer_tabs[t], s->type) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            augma_strlcpy(ui->drawer_tabs[ui->drawer_n_tabs++], s->type, 8);
        }
    }
    if (ui->drawer_tab >= ui->drawer_n_tabs) ui->drawer_tab = 0;
}

static bool should_skip_subservice(const AugmaModel *m, const AugmaService *cand, int64_t wall_ms);

static size_t filtered_services(const AugmaUi *ui, const AugmaModel *m,
                                const AugmaService **out, size_t max_out, int64_t wall_ms) {
    const char *tab = (ui->drawer_tab < ui->drawer_n_tabs) ? ui->drawer_tabs[ui->drawer_tab] : "ALL";
    bool all = (strcmp(tab, "ALL") == 0);
    size_t n = augma_model_service_count(m);
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (!s) continue;
        if (augma_model_service_hidden(m, s->id)) continue;
        if (!all && strcmp(s->type, tab) != 0) continue;
        if (augma_service_is_8k(s) && !augma_model_service_playable(m, s)) continue;
        if (should_skip_subservice(m, s, wall_ms)) continue;
        if (out && count < max_out) out[count] = s;
        count++;
    }
    return count;
}

static void notify_settings_visibility(AugmaUi *ui, const AugmaModel *m, bool visible) {
    if (!ui->intents.settings_visible) return;
    if (!visible) {
        if (ui->set_cat_notified) {
            ui->set_cat_notified = false;
            ui->intents.settings_visible(ui->ud, ui->set_notified_cat, false);
        }
        return;
    }
    if (!m || !m->settings || augma_settings_category_count(m->settings) == 0) return;
    if (ui->set_cat_idx >= augma_settings_category_count(m->settings)) ui->set_cat_idx = 0;
    AugmaSettingCategory cat = ui->set_local_editor == 1 ? AUGMA_CAT_LOCAL_CHANNEL :
        ui->set_local_editor == 2 ? AUGMA_CAT_LOCAL_TUNER : ui->set_sources_open ? AUGMA_CAT_SOURCES :
        augma_settings_category_at(m->settings, ui->set_cat_idx);
    if (ui->set_cat_notified && ui->set_notified_cat == cat) return;
    if (ui->set_cat_notified) {
        ui->intents.settings_visible(ui->ud, ui->set_notified_cat, false);
    }
    ui->set_cat_notified = true;
    ui->set_notified_cat = cat;
    ui->intents.settings_visible(ui->ud, cat, true);
}

static bool is_menu_screen(AugmaScreen s) {
    return s == SCREEN_CHANNEL_DRAWER || s == SCREEN_SETTINGS ||
           s == SCREEN_ABOUT || s == SCREEN_TUNER_CONFLICT || s == SCREEN_QUICK_TOOLS;
}

static size_t tools_items(const AugmaModel *m, const char **ids) {
    size_t n = 0;
    if (m && m->settings && augma_settings_find(m->settings, "caption.enabled"))
        ids[n++] = "caption.enabled";
    if (m && m->audio_switch_supported)
        ids[n++] = "core.audio.cycle";
    if (m && m->settings && augma_settings_find(m->settings, "xcode6.hdmi.hdr_mode"))
        ids[n++] = "xcode6.hdmi.hdr_mode";
    if (m && m->settings) {
        for (size_t c = 0; c < augma_settings_category_count(m->settings); c++) {
            AugmaSettingCategory cat = augma_settings_category_at(m->settings, c);
            for (size_t i = 0; i < augma_settings_item_count(m->settings, cat) && n < TOOLS_MAX_ITEMS - 1; i++) {
                const AugmaSettingEntry *e = augma_settings_item_at(m->settings, cat, i);
                if ((e->desc->flags & AUGMA_SETTING_F_QUICK_TOOLS) &&
                    !(e->desc->flags & AUGMA_SETTING_F_READONLY) &&
                    (e->desc->type == AUGMA_SET_TOGGLE || e->desc->type == AUGMA_SET_ENUM))
                    ids[n++] = e->desc->id;
            }
        }
    }
    ids[n++] = "sleep";
    return n;
}

static void set_screen(AugmaUi *ui, const AugmaModel *m, AugmaScreen next, int64_t now_ms, int32_t timeout_ms) {
    if (ui->screen == SCREEN_SETTINGS && next != SCREEN_SETTINGS) {
        notify_settings_visibility(ui, m, false);
        ui->set_armed_id[0] = '\0';
    }
    if (ui->screen != next && is_menu_screen(next)) {
        ui->alert_visible = false;
        ui->alert_deadline_ms = -1;
    }
    if (ui->screen != next && ui->screen != SCREEN_NUMERIC_ZAP) {
        ui->prev_screen = ui->screen;
    }
    ui->screen = next;
    ui->screen_enter_ms = now_ms;
    ui->screen_deadline_ms = (timeout_ms > 0) ? (now_ms + timeout_ms) : -1;
    ui->serial++;
    if (next == SCREEN_SETTINGS) {
        notify_settings_visibility(ui, m, true);
    }
}

static void enter_banner(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    set_screen(ui, m, SCREEN_INFO_BANNER, now_ms, ui->cfg.banner_timeout_ms);
    if (m && m->current_service && ui->intents.want_programs) {
        ui->intents.want_programs(ui->ud, m->current_service);
    }
}

static void request_drawer_programs(AugmaUi *ui, const AugmaService **list, size_t total) {
    if (!ui->intents.want_program_window || ui->drawer_cursor >= total) return;
    uint64_t services[DRAWER_VISIBLE_ROWS];
    size_t count = 0;
    services[count++] = list[ui->drawer_cursor]->id;
    size_t end = ui->drawer_scroll + DRAWER_VISIBLE_ROWS;
    if (end > total) end = total;
    for (size_t i = ui->drawer_scroll; i < end; i++) {
        if (i != ui->drawer_cursor) services[count++] = list[i]->id;
    }
    ui->intents.want_program_window(ui->ud, services, count);
}

static void enter_drawer(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    rebuild_drawer_tabs(ui, m);
    ui->drawer_tab = 0;
    const char *band = active_band(ui, m);
    for (size_t i = 0; i < ui->drawer_n_tabs; i++) {
        if (strcmp(ui->drawer_tabs[i], band) == 0) {
            ui->drawer_tab = i;
            break;
        }
    }
    ui->drawer_cursor = 0;
    ui->drawer_scroll = 0;

    const AugmaService *list[256];
    size_t total = filtered_services(ui, m, list, 256, augma_wall_ms());
    if (m && m->current_service) {
        for (size_t i = 0; i < total; i++) {
            if (list[i]->id == m->current_service) {
                ui->drawer_cursor = i;
                break;
            }
        }
    }
    if (ui->drawer_cursor >= DRAWER_VISIBLE_ROWS) {
        ui->drawer_scroll = ui->drawer_cursor - DRAWER_VISIBLE_ROWS + 1;
    }
    set_screen(ui, m, SCREEN_CHANNEL_DRAWER, now_ms, 0);
    request_drawer_programs(ui, list, total);
}

static void enter_settings(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    ui->set_cat_idx = 0;
    ui->set_sources_open = false;
    ui->set_local_editor = 0;
    ui->set_rail_focused = true;
    ui->about_card_open = false;
    ui->set_logout_focused = false;
    ui->set_value_editing = false;
    ui->text_editing = false;
    ui->set_row_cursor = 0;
    ui->set_row_scroll = 0;
    ui->set_armed_id[0] = '\0';
    set_screen(ui, m, SCREEN_SETTINGS, now_ms, 0);
}

static void tune_service(AugmaUi *ui, const AugmaModel *m, const AugmaService *target, int64_t now_ms) {
    if (!target) return;
    if (!augma_model_service_playable(m, target)) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_STREAM_FORMAT, "%s %03u", target->type, target->number);
        augma_ui_show_alert(ui, &err, true, now_ms);
        return;
    }
    remember_band_service(ui, target);
    if (ui->intents.tune) ui->intents.tune(ui->ud, target->id);
    enter_banner(ui, m, now_ms);
}

static bool programs_match_for_skip(const AugmaProgram *a, const AugmaProgram *b) {
    if (!a || !b) return false;
    if (a->event_id != 0 && b->event_id != 0 && a->event_id == b->event_id) {
        return true;
    }
    if (a->start_ms > 0 && a->start_ms == b->start_ms &&
        a->title[0] && b->title[0] && strcmp(a->title, b->title) == 0) {
        return true;
    }
    return false;
}

static bool should_skip_subservice(const AugmaModel *m, const AugmaService *cand, int64_t wall_ms) {
    if (!m || !cand || !cand->channel[0]) return false;
    const AugmaProgram *cand_p[1] = { NULL };
    augma_model_programs(m, cand->id, wall_ms, cand_p, 1);
    if (cand_p[0] && cand_p[0]->start_ms > wall_ms) cand_p[0] = NULL;
    size_t n = augma_model_service_count(m);
    for (size_t i = 0; i < n; i++) {
        const AugmaService *other = augma_model_service_at(m, i);
        if (!other) continue;
        if (other->id == cand->id) break;
        if (strcmp(other->type, cand->type) != 0 ||
            strcmp(other->channel, cand->channel) != 0 ||
            other->network_id != cand->network_id ||
            (cand->remote_key && other->remote_key != cand->remote_key) ||
            (!cand->remote_key && other->number / 10 != cand->number / 10)) {
            continue;
        }
        if (!cand_p[0]) return true;

        const AugmaProgram *other_p[1] = { NULL };
        if (augma_model_programs(m, other->id, wall_ms, other_p, 1) > 0 && other_p[0] &&
            other_p[0]->start_ms <= wall_ms) {
            if (programs_match_for_skip(cand_p[0], other_p[0])) {
                return true;
            }
        }
    }
    return false;
}

static void tune_adjacent(AugmaUi *ui, const AugmaModel *m, int dir, int64_t now_ms) {
    size_t n = augma_model_service_count(m);
    if (n == 0) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_CH_NOT_FOUND, "empty channel list");
        augma_ui_show_alert(ui, &err, true, now_ms);
        return;
    }
    size_t cur = 0;
    bool found = false;
    if (m && m->current_service) {
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (s && s->id == m->current_service) {
                cur = i;
                found = true;
                break;
            }
        }
    }
    int64_t wall_ms = augma_wall_ms();
    const char *band = active_band(ui, m);
    for (size_t step = 1; step <= n; step++) {
        size_t idx = found
            ? (size_t)(((int)cur + dir * (int)step + (int)n * (int)step) % (int)n)
            : (step - 1);
        const AugmaService *cand = augma_model_service_at(m, idx);
        if (!cand || !augma_model_service_playable(m, cand)) continue;
        if (strcmp(cand->type, band) != 0) continue;
        if (should_skip_subservice(m, cand, wall_ms)) continue;
        if (!found || idx != cur) tune_service(ui, m, cand, now_ms);
        return;
    }
}

static void switch_to_band(AugmaUi *ui, const AugmaModel *m, const char *band, int64_t now_ms) {
    if (!band || !band[0]) return;
    const AugmaService *target = NULL;
    for (size_t i = 0; i < ui->n_band_last; i++) {
        if (strcmp(ui->band_last[i].band, band) == 0 && ui->band_last[i].service) {
            const AugmaService *s = augma_model_find_service(m, ui->band_last[i].service);
            if (s && augma_model_service_playable(m, s)) {
                target = s;
                break;
            }
        }
    }
    if (!target) {
        size_t n = augma_model_service_count(m);
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (s && strcmp(s->type, band) == 0 && augma_model_service_playable(m, s)) {
                target = s;
                break;
            }
        }
    }
    if (!target) {
        size_t n = augma_model_service_count(m);
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (s && strcmp(s->type, band) == 0) {
                target = s;
                break;
            }
        }
    }
    if (!target) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_CH_NOT_FOUND, "%s", band);
        augma_ui_show_alert(ui, &err, false, now_ms);
        return;
    }
    tune_service(ui, m, target, now_ms);
}

static void cycle_next_band(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    char bands[6][8];
    size_t nb = 0;
    size_t n = augma_model_service_count(m);
    for (size_t i = 0; i < n && nb < 6; i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (!s || !s->type[0]) continue;
        if (augma_service_is_8k(s) && !augma_model_service_playable(m, s)) continue;
        bool seen = false;
        for (size_t b = 0; b < nb; b++) {
            if (strcmp(bands[b], s->type) == 0) { seen = true; break; }
        }
        if (!seen) augma_strlcpy(bands[nb++], s->type, 8);
    }
    if (nb == 0) return;
    const char *cur = active_band(ui, m);
    size_t next = 0;
    for (size_t b = 0; b < nb; b++) {
        if (strcmp(bands[b], cur) == 0) {
            next = (b + 1) % nb;
            break;
        }
    }
    switch_to_band(ui, m, bands[next], now_ms);
}

static const AugmaService *find_onetouch_in_band(const AugmaModel *m, const char *band, uint8_t rk) {
    if (!m || rk < 1 || rk > 12) return NULL;
    size_t n = augma_model_service_count(m);
    if (band && band[0]) {
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (s && strcmp(s->type, band) == 0 && s->remote_key == rk) return s;
        }
    }
    return NULL;
}

static const AugmaService *find_by_number(const AugmaModel *m, const char *band,
                                          const char *digits, size_t n_digits, bool allow_prefix) {
    if (!m || !digits || n_digits == 0) return NULL;
    size_t n = augma_model_service_count(m);
    int num = atoi(digits);

    if (band && band[0]) {
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (s && strcmp(s->type, band) == 0 && s->number == (uint16_t)num) return s;
        }
        if (allow_prefix && n_digits < 3) {
            for (size_t i = 0; i < n; i++) {
                const AugmaService *s = augma_model_service_at(m, i);
                if (!s || strcmp(s->type, band) != 0) continue;
                char buf[8];
                augma_model_format_number(s, buf);
                if (strncmp(buf, digits, n_digits) == 0) return s;
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (s && s->number == (uint16_t)num) return s;
    }

    if (allow_prefix && n_digits < 3) {
        for (size_t i = 0; i < n; i++) {
            const AugmaService *s = augma_model_service_at(m, i);
            if (!s) continue;
            char buf[8];
            augma_model_format_number(s, buf);
            if (strncmp(buf, digits, n_digits) == 0) return s;
        }
    }
    return NULL;
}

static bool is_digit_action(AugmaAction a, int *digit_out, uint8_t *rk_out) {
    if (a >= ACT_DIGIT_0 && a <= ACT_DIGIT_9) {
        int d = (int)(a - ACT_DIGIT_0);
        if (digit_out) *digit_out = d;
        if (rk_out) *rk_out = (uint8_t)(d == 0 ? 10 : d);
        return true;
    }
    if (a == ACT_DIGIT_11) {
        if (digit_out) *digit_out = -1;
        if (rk_out) *rk_out = 11;
        return true;
    }
    if (a == ACT_DIGIT_12) {
        if (digit_out) *digit_out = -1;
        if (rk_out) *rk_out = 12;
        return true;
    }
    return false;
}

static void commit_zap(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    const AugmaService *target = find_by_number(m, ui->zap_band, ui->zap_digits, ui->zap_n_digits, false);

    if (!target) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_CH_NOT_FOUND, "%s %s", ui->zap_band, ui->zap_digits);
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        augma_ui_show_alert(ui, &err, false, now_ms);
        return;
    }

    if (!augma_model_service_playable(m, target)) {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_STREAM_FORMAT, "%s %03u", target->type, target->number);
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        augma_ui_show_alert(ui, &err, true, now_ms);
        return;
    }
    tune_service(ui, m, target, now_ms);
}

static void handle_zap_input(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms) {
    const char *zm = effective_zap_mode(ui, m);
    int32_t zap_to = ui->cfg.zap_timeout_ms > 0 ? ui->cfg.zap_timeout_ms : 1800;
    int32_t dir_to = ui->cfg.direct_timeout_ms > 0 ? ui->cfg.direct_timeout_ms : 3500;

    if (a == ACT_DIRECT_INPUT) {
        ui->zap_direct_mode = true;
        augma_strlcpy(ui->zap_band, active_band(ui, m), sizeof(ui->zap_band));
        ui->zap_digits[0] = '\0';
        ui->zap_n_digits = 0;
        set_screen(ui, m, SCREEN_NUMERIC_ZAP, now_ms, dir_to);
        return;
    }

    int d = -1;
    uint8_t rk = 0;
    if (!is_digit_action(a, &d, &rk)) return;

    if (ui->screen == SCREEN_NUMERIC_ZAP && ui->zap_direct_mode) {
        if (rk == 11 || rk == 12 || d < 0) return; /* ignored in direct 3-digit mode */
        if (ui->zap_n_digits < 3) {
            ui->zap_digits[ui->zap_n_digits++] = (char)('0' + d);
            ui->zap_digits[ui->zap_n_digits] = '\0';
        }
        set_screen(ui, m, SCREEN_NUMERIC_ZAP, now_ms, dir_to);
        if (ui->zap_n_digits >= 3) commit_zap(ui, m, now_ms);
        return;
    }

    /* digits mode */
    if (strcmp(zm, "digits") == 0) {
        if (rk == 11 || rk == 12 || d < 0) return;
        if (ui->screen != SCREEN_NUMERIC_ZAP) {
            ui->zap_direct_mode = true;
            augma_strlcpy(ui->zap_band, active_band(ui, m), sizeof(ui->zap_band));
            ui->zap_digits[0] = '\0';
            ui->zap_n_digits = 0;
        }
        if (ui->zap_n_digits < 3) {
            ui->zap_digits[ui->zap_n_digits++] = (char)('0' + d);
            ui->zap_digits[ui->zap_n_digits] = '\0';
        }
        set_screen(ui, m, SCREEN_NUMERIC_ZAP, now_ms, zap_to);
        if (ui->zap_n_digits >= 3) commit_zap(ui, m, now_ms);
        return;
    }

    const char *band = active_band(ui, m);
    const AugmaService *target = find_onetouch_in_band(m, band, rk);
    if (target) tune_service(ui, m, target, now_ms);
    else {
        AugmaError err;
        augma_error_set(&err, AUGMA_ERR_CH_NOT_FOUND, "%s [%u]", band, (unsigned)rk);
        augma_ui_show_alert(ui, &err, false, now_ms);
    }
}

static void invoke_hotkey_actions(AugmaUi *ui, const AugmaModel *m, AugmaAction a) {
    if (!m || !m->settings || !ui->intents.setting_invoke) return;
    size_t nc = augma_settings_category_count(m->settings);
    for (size_t c = 0; c < nc; c++) {
        AugmaSettingCategory cat = augma_settings_category_at(m->settings, c);
        size_t ni = augma_settings_item_count(m->settings, cat);
        for (size_t i = 0; i < ni; i++) {
            const AugmaSettingEntry *e = augma_settings_item_at(m->settings, cat, i);
            if (e && e->desc && e->desc->type == AUGMA_SET_ACTION &&
                e->desc->hotkey == (int32_t)a) {
                ui->intents.setting_invoke(ui->ud, e->desc->id);
            }
        }
    }
}

static void select_drawer_band_by_name(AugmaUi *ui, const AugmaModel *m, const char *band, int64_t now_ms) {
    if (ui->screen != SCREEN_CHANNEL_DRAWER) {
        enter_drawer(ui, m, now_ms);
    }
    for (size_t t = 0; t < ui->drawer_n_tabs; t++) {
        if (strcmp(ui->drawer_tabs[t], band) == 0) {
            ui->drawer_tab = t;
            ui->drawer_cursor = 0;
            ui->drawer_scroll = 0;
            ui->serial++;
            const AugmaService *list[256];
            size_t total = filtered_services(ui, m, list, 256, augma_wall_ms());
            if (total > 0 && ui->intents.want_programs) {
                ui->intents.want_programs(ui->ud, list[0]->id);
            }
            return;
        }
    }
}

AugmaUi *augma_ui_new(const AugmaUiConfig *cfg, const AugmaUiIntents *in, void *ud) {
    AugmaUi *ui = calloc(1, sizeof(*ui));
    if (!ui) return NULL;
    if (cfg) ui->cfg = *cfg;
    if (in) ui->intents = *in;
    ui->ud = ud;
    ui->screen = SCREEN_IDLE;
    ui->prev_screen = SCREEN_IDLE;
    ui->screen_deadline_ms = -1;
    ui->alert_deadline_ms = -1;
    ui->vol_deadline_ms = -1;
    ui->serial = 1;
    return ui;
}

void augma_ui_start_standby(AugmaUi *ui, int64_t now_ms) {
    set_screen(ui, NULL, SCREEN_STANDBY, now_ms, 0);
}

void augma_ui_confirm_setting(AugmaUi *ui, bool pending, int64_t now_ms) {
    if (pending) {
        AugmaError e;
        augma_error_info(&e, "HDMI_CONFIRM", _("ui.hdmi.confirm_title"),
                         _("ui.hdmi.confirm_body"),
                         _("ui.hdmi.confirm_actions"));
        augma_ui_show_alert(ui, &e, true, now_ms);
        ui->setting_confirmation = true;
        ui->alert_deadline_ms = -1;
    } else {
        ui->setting_confirmation = false;
        ui->alert_visible = false;
        ui->alert_deadline_ms = -1;
        ui->serial++;
    }
}

void augma_ui_show_splash(AugmaUi *ui, int64_t now_ms) {
    if (!ui) return;
    int32_t to = ui->cfg.splash_timeout_ms > 0 ? ui->cfg.splash_timeout_ms : 1500;
    set_screen(ui, NULL, SCREEN_SPLASH, now_ms, to);
}

void augma_ui_hold_splash(AugmaUi *ui, bool hold, int64_t now_ms) {
    if (!ui) return;
    ui->splash_held = hold;
    if (!hold && ui->screen == SCREEN_SPLASH && ui->screen_deadline_ms < 0) {
        set_screen(ui, NULL, SCREEN_IDLE, now_ms, 0);
    }
}

void augma_ui_show_about(AugmaUi *ui, int64_t now_ms) {
    if (!ui) return;
    ui->egg_len = 0;
    set_screen(ui, NULL, SCREEN_ABOUT, now_ms, 0);
}

void augma_ui_show_ota(AugmaUi *ui, int64_t now_ms) {
    set_screen(ui, NULL, SCREEN_OTA, now_ms, 0);
}

void augma_ui_ota_background(AugmaUi *ui, int64_t now_ms) {
    set_screen(ui, NULL, SCREEN_IDLE, now_ms, 0);
}

void augma_ui_show_conflict(AugmaUi *ui, uint64_t target_service,
                            const AugmaTunePreflight *pf, int64_t now_ms) {
    if (!ui || !pf) return;
    ui->conflict_target_service = target_service;
    ui->conflict_pf = *pf;
    /* Default focus: row 0 (force) if allowed, else row 1 (jump to holder) */
    ui->conflict_cursor = pf->force_allowed ? 0 : 1;
    set_screen(ui, NULL, SCREEN_TUNER_CONFLICT, now_ms, 0);
}

void augma_ui_show_scan_wizard(AugmaUi *ui, const char *tuner_summary,
                               const char *band, int64_t now_ms) {
    if (!ui) return;
    augma_strlcpy(ui->scan_wiz_tuner_summary,
                  (tuner_summary && tuner_summary[0]) ? tuner_summary : _("ui.tuner.local"),
                  sizeof(ui->scan_wiz_tuner_summary));
    if (band && band[0]) {
        augma_strlcpy(ui->scan_wiz_band, band, sizeof(ui->scan_wiz_band));
    } else {
        ui->scan_wiz_band[0] = '\0';
    }
    scan_wiz_sync_band_selection(ui, NULL);
    ui->scan_wiz_tab = 0;
    ui->scan_wiz_cursor = 0;
    ui->scan_wiz_nav_focused = (ui->scan_wiz_n_tuners == 0);
    ui->scan_wiz_action_open = false;
    ui->scan_wiz_action_cursor = 0;
    ui->scan_wiz_hdmi_cursor = 0;
    ui->scan_wiz_scroll = 0;
    ui->scan_wiz_ch_cursor = 0;
    if (!ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
        ui->scan_wiz_n_items = 0;
        ui->scan_wiz_has_error = false;
        ui->scan_wiz_error_msg[0] = '\0';
    }
    set_screen(ui, NULL, SCREEN_SCAN_WIZARD, now_ms, 0);
}

void augma_ui_set_scan_wizard_tuners(AugmaUi *ui,
                                     const AugmaTunerEntry *tuners,
                                     size_t n_tuners) {
    if (!ui) return;
    size_t c = n_tuners < 8 ? n_tuners : 8;
    if (tuners && c > 0) memcpy(ui->scan_wiz_tuners, tuners, c * sizeof(AugmaTunerEntry));
    ui->scan_wiz_n_tuners = c;
    if (ui->scan_wiz_tuner_cursor >= c) ui->scan_wiz_tuner_cursor = 0;
    if (!ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
        scan_wiz_sync_band_selection(ui, NULL);
    }
    if (ui->scan_wiz_tab == 0 && c == 0) {
        ui->scan_wiz_nav_focused = true;
        ui->scan_wiz_action_open = false;
    }
    ui->serial++;
}

void augma_ui_update_scan_wizard(AugmaUi *ui, bool scanning, bool completed,
                                 int32_t pct, int32_t eta_s,
                                 int32_t locked_count, int32_t added_count,
                                 const char *current_ch,
                                 const AugmaScanChannelEntry *items,
                                 size_t n_items) {
    if (!ui) return;
    bool was_scanning = ui->scan_wiz_scanning;
    ui->scan_wiz_scanning = scanning;
    if (scanning) {
        ui->scan_wiz_syncing = false;
        ui->scan_wiz_has_error = false;
        ui->scan_wiz_error_msg[0] = '\0';
    }
    ui->scan_wiz_completed = completed;
    ui->scan_wiz_pct = pct;
    ui->scan_wiz_eta_s = eta_s;
    ui->scan_wiz_locked = locked_count;
    ui->scan_wiz_added = added_count;
    augma_strlcpy(ui->scan_wiz_cur_ch, current_ch ? current_ch : "", sizeof(ui->scan_wiz_cur_ch));
    if (items) {
        size_t copy_n = n_items < 64 ? n_items : 64;
        if (copy_n > 0) memcpy(ui->scan_wiz_items, items, copy_n * sizeof(AugmaScanChannelEntry));
        ui->scan_wiz_n_items = copy_n;
        if (ui->scan_wiz_scroll + 12 > copy_n) {
            ui->scan_wiz_scroll = copy_n > 12 ? copy_n - 12 : 0;
        }
    }
    if (ui->scan_wiz_tab == 1) {
        if (scanning) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 0; /* STOP */
            ui->scan_wiz_action_open = false;
        } else if (was_scanning && completed && !ui->scan_wiz_syncing) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 3; /* NEXT: HDMI */
            ui->scan_wiz_action_open = false;
        }
    }
    ui->serial++;
}

void augma_ui_set_scan_wizard_sync(AugmaUi *ui, bool syncing,
                                   const char *status_text,
                                   int32_t pct, int32_t eta_s) {
    if (!ui) return;
    bool was_syncing = ui->scan_wiz_syncing;
    ui->scan_wiz_syncing = syncing;
    if (syncing) {
        ui->scan_wiz_scanning = false;
        ui->scan_wiz_has_error = false;
        ui->scan_wiz_error_msg[0] = '\0';
        if (status_text && status_text[0]) {
            augma_strlcpy(ui->scan_wiz_cur_ch, status_text, sizeof(ui->scan_wiz_cur_ch));
        }
        if (pct >= 0) ui->scan_wiz_pct = pct;
        if (eta_s >= 0) ui->scan_wiz_eta_s = eta_s;
        if (ui->scan_wiz_tab == 1) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 0;
            ui->scan_wiz_action_open = false;
        }
    } else if (was_syncing) {
        ui->scan_wiz_completed = true;
        ui->scan_wiz_pct = 100;
        ui->scan_wiz_eta_s = 0;
        if (status_text && status_text[0]) {
            augma_strlcpy(ui->scan_wiz_cur_ch, status_text, sizeof(ui->scan_wiz_cur_ch));
        }
        if (ui->scan_wiz_tab == 1) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 3; /* NEXT: HDMI */
        }
    }
    ui->serial++;
}

void augma_ui_set_scan_wizard_error(AugmaUi *ui, const char *error_msg) {
    if (!ui) return;
    ui->scan_wiz_scanning = false;
    ui->scan_wiz_syncing = false;
    ui->scan_wiz_completed = false;
    ui->scan_wiz_has_error = true;
    augma_strlcpy(ui->scan_wiz_error_msg,
                  (error_msg && error_msg[0]) ? error_msg : _("ui.scan.failed"),
                  sizeof(ui->scan_wiz_error_msg));
    if (ui->scan_wiz_tab == 1) {
        ui->scan_wiz_nav_focused = true;
        ui->scan_wiz_cursor = 0; /* START/RETRY */
        ui->scan_wiz_action_open = false;
    }
    ui->serial++;
}

bool augma_ui_is_scan_wizard_open(const AugmaUi *ui) {
    return ui && ui->screen == SCREEN_SCAN_WIZARD;
}

void augma_ui_set_easter_egg(AugmaUi *ui, bool on) {
    if (!ui) return;
    ui->easter_egg_unlocked = on;
    ui->serial++;
}

void augma_ui_free(AugmaUi *ui) {
    free(ui);
}

void augma_ui_set_config(AugmaUi *ui, const AugmaUiConfig *cfg) {
    if (!ui || !cfg) return;
    ui->cfg = *cfg;
    ui->serial++;
}

void augma_ui_bump_serial(AugmaUi *ui) {
    if (ui) ui->serial++;
}

bool augma_ui_is_menu_open(const AugmaUi *ui) {
    return ui && is_menu_screen(ui->screen);
}

AugmaScreen augma_ui_screen(const AugmaUi *ui) {
    return ui ? ui->screen : SCREEN_IDLE;
}

bool augma_ui_is_confirming_setting(const AugmaUi *ui) {
    return ui && ui->setting_confirmation;
}

void augma_ui_dismiss_overlay(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    if (!ui) return;
    if (ui->screen == SCREEN_INFO_BANNER || ui->screen == SCREEN_NUMERIC_ZAP ||
        ui->screen == SCREEN_SETTINGS) {
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
    }
}

void augma_ui_show_alert(AugmaUi *ui, const AugmaError *e, bool is_error, int64_t now_ms) {
    if (!ui || !e) return;
    if (ui->setting_confirmation) return;
    ui->alert_visible = true;
    ui->alert_is_error = is_error;
    ui->alert_err = *e;
    bool auto_hide = !is_error || is_menu_screen(ui->screen);
    ui->alert_deadline_ms = auto_hide
        ? (now_ms + (ui->cfg.alert_timeout_ms > 0 ? ui->cfg.alert_timeout_ms : 3500))
        : -1;
    ui->serial++;
}

void augma_ui_clear_error_alert(AugmaUi *ui) {
    if (!ui) return;
    if (ui->alert_visible && ui->alert_is_error && !ui->setting_confirmation) {
        ui->alert_visible = false;
        ui->alert_deadline_ms = -1;
        ui->serial++;
    }
}

void augma_ui_show_volume(AugmaUi *ui, int64_t now_ms) {
    if (!ui) return;
    int32_t to = ui->cfg.volume_timeout_ms > 0 ? ui->cfg.volume_timeout_ms : 2500;
    ui->vol_visible = true;
    ui->receiver_volume = false;
    ui->vol_deadline_ms = now_ms + to;
    ui->serial++;
}

void augma_ui_show_receiver_volume(AugmaUi *ui, int status, int64_t now_ms) {
    augma_ui_show_volume(ui, now_ms);
    ui->receiver_volume = true;
    ui->receiver_status = status;
}

void augma_ui_show_banner(AugmaUi *ui, int64_t now_ms) {
    if (!ui) return;
    set_screen(ui, NULL, SCREEN_INFO_BANNER, now_ms, ui->cfg.banner_timeout_ms);
}

static void handle_about_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms);

static void handle_settings_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms) {
    if (ui->qr_active) {
        if (a == ACT_BACK || a == ACT_EXIT || a == ACT_OK) {
            ui->qr_active = false;
            ui->serial++;
        }
        return;
    }
    if (ui->text_editing) {
        const char *keys = augma_osk_keys(ui->text_qwerty);
        const size_t n = strlen(keys);
        const size_t total = n + 7;
        size_t len = strlen(ui->text_value);
        if (a == ACT_BACK || a == ACT_EXIT) ui->text_editing = false;
        else if (a == ACT_LEFT) ui->text_key = (ui->text_key + total - 1) % total;
        else if (a == ACT_RIGHT) ui->text_key = (ui->text_key + 1) % total;
        else if (a == ACT_UP) ui->text_key = (ui->text_key + total - 10) % total;
        else if (a == ACT_DOWN) ui->text_key = (ui->text_key + 10) % total;
        else if (a >= ACT_DIGIT_1 && a <= ACT_DIGIT_9) {
            if (len + 1 < sizeof(ui->text_value)) {
                ui->text_value[len] = (char)('0' + (a - ACT_DIGIT_0));
                ui->text_value[len + 1] = 0;
            }
        } else if (a == ACT_DIGIT_0) {
            if (len + 1 < sizeof(ui->text_value)) {
                ui->text_value[len] = '.';
                ui->text_value[len + 1] = 0;
            }
        } else if (a == ACT_DIGIT_11) {
            if (len + 1 < sizeof(ui->text_value)) {
                ui->text_value[len] = '0';
                ui->text_value[len + 1] = 0;
            }
        } else if (a == ACT_DIGIT_12) {
            AugmaSettingValue v = {0};
            augma_strlcpy(v.text, ui->text_value, sizeof(v.text));
            if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, ui->text_id, &v);
            ui->text_editing = false;
        } else if (a == ACT_OK) {
            if (ui->text_key < n && len + 1 < sizeof(ui->text_value)) {
                ui->text_value[len] = keys[ui->text_key]; ui->text_value[len + 1] = 0;
            } else if (ui->text_key == n && len) ui->text_value[len - 1] = 0;
            else if (ui->text_key == n + 1) ui->text_qwerty = !ui->text_qwerty;
            else if (ui->text_key == n + 2) {
                augma_strlcpy(ui->text_value + len, "http://", sizeof(ui->text_value) - len);
            } else if (ui->text_key == n + 3) {
                augma_strlcpy(ui->text_value + len, "https://", sizeof(ui->text_value) - len);
            } else if (ui->text_key == n + 4) {
                augma_strlcpy(ui->text_value + len, ":40772", sizeof(ui->text_value) - len);
            } else if (ui->text_key == n + 5) {
                AugmaSettingValue v = {0};
                augma_strlcpy(v.text, ui->text_value, sizeof(v.text));
                if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, ui->text_id, &v);
                ui->text_editing = false;
            } else if (ui->text_key == n + 6) ui->text_editing = false;
        }
        ui->serial++;
        return;
    }
    if (a == ACT_MENU || a == ACT_EXIT) {
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        return;
    }
    if (!m || !m->settings) {
        if (a == ACT_BACK) set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        else if (a == ACT_MENU) enter_settings(ui, m, now_ms);
        return;
    }

    size_t n_cats = augma_settings_category_count(m->settings);
    if (n_cats == 0) {
        if (a == ACT_BACK) set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        return;
    }
    if (ui->set_cat_idx >= n_cats) ui->set_cat_idx = 0;
    AugmaSettingCategory cat = ui->set_local_editor == 1 ? AUGMA_CAT_LOCAL_CHANNEL :
        ui->set_local_editor == 2 ? AUGMA_CAT_LOCAL_TUNER : ui->set_sources_open ? AUGMA_CAT_SOURCES :
        augma_settings_category_at(m->settings, ui->set_cat_idx);
    size_t n_items = augma_settings_item_count(m->settings, cat);

    if (ui->about_card_open) {
        if (a == ACT_BACK || a == ACT_LEFT) {
            ui->about_card_open = false;
            ui->serial++;
        } else if ((a >= ACT_DIGIT_0 && a <= ACT_DIGIT_9) ||
                   a == ACT_COLOR_BLUE || a == ACT_COLOR_RED ||
                   a == ACT_COLOR_GREEN || a == ACT_COLOR_YELLOW) {
            handle_about_action(ui, m, a, now_ms);
        }
        return;
    }

    if (ui->set_rail_focused) {
        bool has_logout = (n_cats < AUGMA_CAT__COUNT);
        switch (a) {
        case ACT_UP:
            if (ui->set_logout_focused) {
                ui->set_logout_focused = false;
                ui->set_cat_idx = n_cats - 1;
            } else if (ui->set_cat_idx == 0 && has_logout) {
                ui->set_logout_focused = true;
            } else {
                ui->set_cat_idx = (ui->set_cat_idx + n_cats - 1) % n_cats;
            }
            ui->set_row_cursor = 0;
            ui->set_row_scroll = 0;
            ui->set_armed_id[0] = '\0';
            if (!ui->set_logout_focused) notify_settings_visibility(ui, m, true);
            ui->serial++;
            break;
        case ACT_DOWN:
            if (ui->set_logout_focused) {
                ui->set_logout_focused = false;
                ui->set_cat_idx = 0;
            } else if (ui->set_cat_idx + 1 == n_cats && has_logout) {
                ui->set_logout_focused = true;
            } else {
                ui->set_cat_idx = (ui->set_cat_idx + 1) % n_cats;
            }
            ui->set_row_cursor = 0;
            ui->set_row_scroll = 0;
            ui->set_armed_id[0] = '\0';
            if (!ui->set_logout_focused) notify_settings_visibility(ui, m, true);
            ui->serial++;
            break;
        case ACT_OK:
        case ACT_RIGHT:
            if (ui->set_logout_focused) {
                /* SAO Ep.1: LOG OUT can be highlighted, but pressing OK/RIGHT does nothing. */
                break;
            }
            if (n_items > 0) {
                ui->set_rail_focused = false;
                ui->set_row_cursor = 0;
                ui->set_row_scroll = 0;
                ui->set_armed_id[0] = '\0';
                ui->serial++;
            }
            break;
        case ACT_BACK:
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
            break;
        default:
            break;
        }
        return;
    }

    if (ui->set_row_cursor >= n_items && n_items > 0) ui->set_row_cursor = n_items - 1;
    const AugmaSettingEntry *entry = augma_settings_item_at(m->settings, cat, ui->set_row_cursor);

    if (ui->set_value_editing && entry && entry->desc) {
        const AugmaSettingDesc *d = entry->desc;
        switch (a) {
        case ACT_BACK:
            ui->set_value_editing = false;
            break;
        case ACT_LEFT:
        case ACT_RIGHT: {
            if (d->type == AUGMA_SET_ENUM && d->n_options > 0) {
                int32_t n = (int32_t)d->n_options;
                int32_t cur = ui->set_edit_value;
                if (cur < 0 || cur >= n) cur = 0;
                ui->set_edit_value = (cur + (a == ACT_RIGHT ? 1 : n - 1)) % n;
            } else {
                int step = d->step > 0 ? d->step : 1;
                int32_t next = ui->set_edit_value + (a == ACT_RIGHT ? step : -step);
                ui->set_edit_value = next < d->min ? d->min : next > d->max ? d->max : next;
            }
            break;
        }
        case ACT_OK: {
            AugmaSettingValue v = { .i = ui->set_edit_value };
            ui->set_value_editing = false;
            if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, d->id, &v);
            break;
        }
        default:
            return;
        }
        ui->serial++;
        return;
    }

    switch (a) {
    case ACT_UP:
        ui->debug_right_taps = 0;
        ui->debug_hint[0] = '\0';
        if (n_items > 0) {
            ui->set_armed_id[0] = '\0';
            ui->set_row_cursor = (ui->set_row_cursor + n_items - 1) % n_items;
            if (ui->set_row_cursor < ui->set_row_scroll) {
                ui->set_row_scroll = ui->set_row_cursor;
            } else if (ui->set_row_cursor >= ui->set_row_scroll + SETTINGS_VISIBLE_ROWS) {
                ui->set_row_scroll = ui->set_row_cursor - SETTINGS_VISIBLE_ROWS + 1;
            }
            ui->serial++;
        }
        break;
    case ACT_DOWN:
        ui->debug_right_taps = 0;
        ui->debug_hint[0] = '\0';
        if (n_items > 0) {
            ui->set_armed_id[0] = '\0';
            ui->set_row_cursor = (ui->set_row_cursor + 1) % n_items;
            if (ui->set_row_cursor < ui->set_row_scroll) {
                ui->set_row_scroll = ui->set_row_cursor;
            } else if (ui->set_row_cursor >= ui->set_row_scroll + SETTINGS_VISIBLE_ROWS) {
                ui->set_row_scroll = ui->set_row_cursor - SETTINGS_VISIBLE_ROWS + 1;
            }
            ui->serial++;
        }
        break;
    case ACT_LEFT:
    case ACT_BACK:
        ui->debug_right_taps = 0;
        ui->debug_hint[0] = '\0';
        if (ui->set_armed_id[0]) {
            ui->set_armed_id[0] = '\0';
        } else if (ui->set_sources_open || ui->set_local_editor) {
            ui->set_sources_open = false;
            ui->set_local_editor = 0;
            ui->set_row_cursor = ui->set_parent_cursor;
            ui->set_row_scroll = ui->set_parent_scroll;
            notify_settings_visibility(ui, m, true);
        } else {
            ui->set_rail_focused = true;
    ui->about_card_open = false;
        }
        ui->serial++;
        break;
    case ACT_RIGHT:
        if (entry && entry->desc && strcmp(entry->desc->id, "ota.current") == 0) {
            ui->debug_right_taps++;
            if (ui->debug_right_taps >= 5) {
                ui->debug_right_taps = 0;
                ui->debug_hint[0] = '\0';
                if (ui->intents.setting_invoke) ui->intents.setting_invoke(ui->ud, "procinfo.debug_unlock");
                ui->serial++;
            } else if (ui->debug_right_taps >= 2) {
                int rem = 5 - ui->debug_right_taps;
                snprintf(ui->debug_hint, sizeof(ui->debug_hint),
                         _("ui.developer.unlock_remaining"), rem);
                ui->debug_hint_deadline_ms = now_ms + 2500;
                ui->serial++;
            }
        } else {
            ui->debug_right_taps = 0;
            ui->debug_hint[0] = '\0';
        }
        break;
    case ACT_OK: {
        ui->debug_right_taps = 0;
        ui->debug_hint[0] = '\0';
        if (!entry || !entry->desc || !entry->provider) break;
        const AugmaSettingDesc *d = entry->desc;
        if (!strcmp(d->id, "core.local.channel.open") || !strcmp(d->id, "core.local.tuner.open")) {
            ui->set_parent_cursor = ui->set_row_cursor;
            ui->set_parent_scroll = ui->set_row_scroll;
            ui->set_local_editor = !strcmp(d->id, "core.local.channel.open") ? 1 : 2;
            ui->set_row_cursor = 0;
            ui->set_row_scroll = 0;
            notify_settings_visibility(ui, m, true);
            ui->serial++;
            break;
        }
        if (strcmp(d->id, "core.tv.sources") == 0) {
            ui->set_parent_cursor = ui->set_row_cursor;
            ui->set_parent_scroll = ui->set_row_scroll;
            ui->set_sources_open = true;
            ui->set_row_cursor = 0;
            ui->set_row_scroll = 0;
            notify_settings_visibility(ui, m, true);
            ui->serial++;
            break;
        }
        if (strcmp(d->id, "core.project_url") == 0) {
            ui->qr_active = true;
            augma_strlcpy(ui->qr_title, _("ui.qr.augma_project"), sizeof(ui->qr_title));
            augma_strlcpy(ui->qr_text, "https://augma.huggy.moe/", sizeof(ui->qr_text));
            ui->serial++;
            break;
        }
        if (strcmp(d->id, "pcsc.card") == 0 ||
            strcmp(d->id, "pcsc.acas_number") == 0
#ifdef AUGMA_HAVE_MOCK
            || strcmp(d->id, "mock.pcsc.card") == 0
#endif
        ) {
            AugmaSettingValue qv = {0};
            const AugmaSettingEntry *ae = augma_settings_find(m->settings, "pcsc.acas_number");
            if (!ae || !ae->provider || !ae->provider->get ||
                !ae->provider->get(ae->provider->self, "pcsc.acas_number", &qv) || !qv.text[0]) {
                if (entry->provider->get) entry->provider->get(entry->provider->self, d->id, &qv);
            }
            if (qv.text[0]) {
                ui->qr_active = true;
                augma_strlcpy(ui->qr_title, _("ui.qr.acas_smartcard"), sizeof(ui->qr_title));
                augma_strlcpy(ui->qr_text, qv.text, sizeof(ui->qr_text));
                ui->serial++;
            }
            break;
        }
        if ((d->flags & AUGMA_SETTING_F_READONLY) || d->type == AUGMA_SET_INFO) break;
        if (d->type == AUGMA_SET_ACTION) {
            if (a == ACT_OK) {
                AugmaSettingValue cur = {0};
                if (entry->provider->get) entry->provider->get(entry->provider->self, d->id, &cur);
                if (strcmp(d->id, "procinfo.tty") == 0) {
                    AugmaError e;
                    augma_error_info(&e, "TTY_CONFIRM",
                                     _("ui.tty.confirm_title"),
                                     _("ui.tty.confirm_body"),
                                     _("ui.tty.confirm_actions"));
                    augma_ui_show_alert(ui, &e, true, now_ms);
                    ui->alert_deadline_ms = -1;
                    ui->toggle_confirm = true;
                    augma_strlcpy(ui->toggle_confirm_id, d->id, sizeof(ui->toggle_confirm_id));
                    ui->serial++;
                    break;
                }
                bool needs_confirm = (d->flags & AUGMA_SETTING_F_CONFIRM) &&
                                     cur.action_state != AUGMA_ACTION_PENDING;
                if (needs_confirm && strcmp(ui->set_armed_id, d->id) != 0) {
                    augma_strlcpy(ui->set_armed_id, d->id, sizeof(ui->set_armed_id));
                    ui->serial++;
                } else {
                    ui->set_armed_id[0] = '\0';
                    if (strcmp(d->id, "core.about") == 0) {
                        ui->about_card_open = true;
                        ui->serial++;
                        break;
                    }
                    if (strcmp(d->id, "procinfo.standby") == 0) {
                        if (ui->intents.standby) ui->intents.standby(ui->ud, true);
                        set_screen(ui, m, SCREEN_STANDBY, now_ms, 0);
                        break;
                    }
                    if (ui->intents.setting_invoke) ui->intents.setting_invoke(ui->ud, d->id);
                    ui->serial++;
                }
            }
            break;
        }

        AugmaSettingValue v = { .progress_pct = -1 };
        if (entry->provider->get) entry->provider->get(entry->provider->self, d->id, &v);

        if (d->type == AUGMA_SET_TEXT && a == ACT_OK) {
            ui->text_editing = true; ui->text_key = 0;
            augma_strlcpy(ui->text_value, v.text, sizeof(ui->text_value));
            augma_strlcpy(ui->text_id, d->id, sizeof(ui->text_id));
            ui->serial++;
            break;
        }

        if ((d->type == AUGMA_SET_ENUM && d->n_options > 0) || d->type == AUGMA_SET_RANGE) {
            ui->set_edit_value = d->type == AUGMA_SET_ENUM && v.i < 0 ? 0 : v.i;
            ui->set_value_editing = true;
            ui->serial++;
        } else if (d->type == AUGMA_SET_TOGGLE) {
            v.i = v.i ? 0 : 1;
            if ((d->flags & AUGMA_SETTING_F_CONFIRM) && v.i != 0) {
                AugmaError e;
                augma_error_info(&e, "ADB_CONFIRM",
                                 _("ui.adb.confirm_title"),
                                 _("ui.adb.confirm_body"),
                                 _("ui.adb.confirm_actions"));
                augma_ui_show_alert(ui, &e, true, now_ms);
                ui->alert_deadline_ms = -1;
                ui->toggle_confirm = true;
                augma_strlcpy(ui->toggle_confirm_id, d->id, sizeof(ui->toggle_confirm_id));
                ui->toggle_confirm_val = v;
            } else {
                if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, d->id, &v);
            }
            ui->serial++;
        }
        break;
    }
    default:
        break;
    }
}

static void handle_about_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms) {
    if (a == ACT_BACK) {
        set_screen(ui, m, SCREEN_SETTINGS, now_ms, 0);
        return;
    }
    if (a == ACT_MENU) {
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        return;
    }

    /* Secret 4-key shift register strictly inside SCREEN_ABOUT (#90) */
    if ((a >= ACT_DIGIT_0 && a <= ACT_DIGIT_9) ||
        a == ACT_COLOR_BLUE || a == ACT_COLOR_RED ||
        a == ACT_COLOR_GREEN || a == ACT_COLOR_YELLOW) {
        if (ui->egg_len < 4) {
            ui->egg_ring[ui->egg_len++] = a;
        } else {
            ui->egg_ring[0] = ui->egg_ring[1];
            ui->egg_ring[1] = ui->egg_ring[2];
            ui->egg_ring[2] = ui->egg_ring[3];
            ui->egg_ring[3] = a;
        }
        if (ui->egg_len == 4) {
            bool match_1107 = (ui->egg_ring[0] == ACT_DIGIT_1 &&
                               ui->egg_ring[1] == ACT_DIGIT_1 &&
                               ui->egg_ring[2] == ACT_DIGIT_0 &&
                               ui->egg_ring[3] == ACT_DIGIT_7);
            bool match_colors = (ui->egg_ring[0] == ACT_COLOR_BLUE &&
                                 ui->egg_ring[1] == ACT_COLOR_RED &&
                                 ui->egg_ring[2] == ACT_COLOR_GREEN &&
                                 ui->egg_ring[3] == ACT_COLOR_YELLOW);
            if (match_1107 || match_colors) {
                ui->easter_egg_unlocked = !ui->easter_egg_unlocked;
                ui->egg_len = 0;
                ui->serial++;
                AugmaError info;
                if (ui->easter_egg_unlocked) {
                    augma_error_info(&info, "11.07",
                                     "◆ SYSTEM ANNOUNCEMENT [11.07]",
                                     "AINCRAD ARCHIVE UNLOCKED — CONGRATULATIONS // LINK START!",
                                     _("ui.telemetry.crown_enabled"));
                } else {
                    augma_error_info(&info, "11.07",
                                     "◆ SYSTEM ANNOUNCEMENT",
                                     _("ui.telemetry.standard_mode"),
                                     "OS AR RANK #0009 [ACTIVE]");
                }
                augma_ui_show_alert(ui, &info, false, now_ms);
            }
        }
    }
}

static void handle_conflict_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms) {
    size_t n_opts = 3;
    /* Option mapping:
       0: 強制切替 (disabled if !force_allowed)
       1: 現在の受信チャンネルへ移動 (holders[0].service)
       2: キャンセル */
    if (a == ACT_BACK || a == ACT_MENU) {
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        return;
    }
    if (a == ACT_UP) {
        ui->conflict_cursor = (ui->conflict_cursor + n_opts - 1) % n_opts;
        ui->serial++;
        return;
    }
    if (a == ACT_DOWN) {
        ui->conflict_cursor = (ui->conflict_cursor + 1) % n_opts;
        ui->serial++;
        return;
    }
    if (a == ACT_OK) {
        size_t sel = ui->conflict_cursor;
        if (sel == 0) {
            if (!ui->conflict_pf.force_allowed) {
                AugmaError info;
                augma_error_info(&info, "REC_PROTECT", _("ui.recording.protected"),
                                 _("ui.recording.protected_body"),
                                 _("ui.recording.protected_actions"));
                augma_ui_show_alert(ui, &info, false, now_ms);
                return;
            }
            if (ui->intents.tune_force) {
                ui->intents.tune_force(ui->ud, ui->conflict_target_service, ui->conflict_pf.force_priority);
            }
            enter_banner(ui, m, now_ms);
        } else if (sel == 1) {
            uint64_t hsvc = (ui->conflict_pf.n_holders > 0) ? ui->conflict_pf.holders[0].service : 0;
            if (hsvc && ui->intents.tune) {
                ui->intents.tune(ui->ud, hsvc);
                enter_banner(ui, m, now_ms);
            } else {
                set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
            }
        } else {
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        }
    }
}

static char evdev_to_ascii(uint32_t key, bool shift) {
    /* Standard Linux evdev keycodes (matches <linux/input-event-codes.h>). */
    static const char row1[] = "qwertyuiop"; /* 16..25 */
    static const char row2[] = "asdfghjkl";  /* 30..38 */
    static const char row3[] = "zxcvbnm";    /* 44..50 */
    if (key >= 2 && key <= 11) {
        static const char num[] = "1234567890";
        static const char num_sh[] = "!@#$%^&*()";
        return shift ? num_sh[key - 2] : num[key - 2];
    }
    if (key >= 16 && key <= 25) return shift ? (char)(row1[key - 16] - 'a' + 'A') : row1[key - 16];
    if (key >= 30 && key <= 38) return shift ? (char)(row2[key - 30] - 'a' + 'A') : row2[key - 30];
    if (key >= 44 && key <= 50) return shift ? (char)(row3[key - 44] - 'a' + 'A') : row3[key - 44];
    switch (key) {
    case 12: return shift ? '_' : '-';
    case 13: return shift ? '+' : '=';
    case 39: return shift ? ':' : ';';
    case 41: return shift ? '~' : '`';
    case 52: return '.';
    case 53: return shift ? '?' : '/';
    case 57: return ' ';
    default: return 0;
    }
}

bool augma_ui_handle_text_key(AugmaUi *ui, uint32_t evdev_key, bool shift) {
    if (!ui || !ui->text_editing) return false;
    if (evdev_key == 1 /* KEY_ESC */) {
        ui->text_editing = false;
        ui->serial++;
        return true;
    }
    if (evdev_key == 14 /* KEY_BACKSPACE */) {
        size_t len = strlen(ui->text_value);
        if (len > 0) ui->text_value[len - 1] = 0;
        ui->serial++;
        return true;
    }
    if (evdev_key == 28 /* KEY_ENTER */ || evdev_key == 96 /* KEY_KPENTER */) {
        AugmaSettingValue v = {0};
        augma_strlcpy(v.text, ui->text_value, sizeof(v.text));
        if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, ui->text_id, &v);
        ui->text_editing = false;
        ui->serial++;
        return true;
    }
    char ch = evdev_to_ascii(evdev_key, shift);
    if (ch) {
        size_t len = strlen(ui->text_value);
        if (len + 1 < sizeof(ui->text_value)) {
            ui->text_value[len] = ch;
            ui->text_value[len + 1] = 0;
            ui->serial++;
        }
        return true;
    }
    return false;
}

static size_t scan_wiz_model_service_count(const AugmaUi *ui, const AugmaModel *m) {
    if (!m || !ui->scan_wiz_band[0]) return 0;
    size_t total = 0;
    bool all_bands = (strcmp(ui->scan_wiz_band, "ALL") == 0);
    for (size_t i = 0; i < augma_model_service_count(m); i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (s && (all_bands || strcmp(s->type, ui->scan_wiz_band) == 0)) total++;
    }
    return total;
}

static bool scan_wiz_showing_raw_items(const AugmaUi *ui, const AugmaModel *m) {
    if (ui->scan_wiz_scanning || ui->scan_wiz_syncing) return true;
    return ui->scan_wiz_n_items > 0 && scan_wiz_model_service_count(ui, m) == 0;
}

static size_t scan_wiz_tab1_total(const AugmaUi *ui, const AugmaModel *m) {
    if (scan_wiz_showing_raw_items(ui, m)) return ui->scan_wiz_n_items;
    return scan_wiz_model_service_count(ui, m);
}

static const AugmaService *scan_wiz_tab1_service_at(const AugmaUi *ui, const AugmaModel *m, size_t target) {
    if (!m) return NULL;
    bool all_bands = (strcmp(ui->scan_wiz_band, "ALL") == 0);
    size_t idx = 0;
    for (size_t i = 0; i < augma_model_service_count(m); i++) {
        const AugmaService *s = augma_model_service_at(m, i);
        if (!s || (!all_bands && strcmp(s->type, ui->scan_wiz_band) != 0)) continue;
        if (idx == target) return s;
        idx++;
    }
    return NULL;
}

static size_t scan_wiz_tab2_count(const AugmaModel *m) {
    if (!m || !m->settings) return 0;
    size_t nh = augma_settings_item_count(m->settings, AUGMA_CAT_DISPLAY);
    return nh > 6 ? 6 : nh;
}

static void scan_wiz_enter_tab(AugmaUi *ui, const AugmaModel *m, size_t tab) {
    ui->scan_wiz_tab = tab;
    ui->scan_wiz_action_open = false;
    ui->scan_wiz_action_cursor = 0;
    if (tab == 0) {
        ui->scan_wiz_nav_focused = (ui->scan_wiz_n_tuners == 0);
        ui->scan_wiz_cursor = 0; /* NEXT */
    } else if (tab == 1) {
        if (!ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
            scan_wiz_sync_band_selection(ui, m);
        }
        size_t total = scan_wiz_tab1_total(ui, m);
        if (ui->scan_wiz_scanning || ui->scan_wiz_syncing) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 0; /* STOP / SYNC */
        } else if (ui->scan_wiz_completed) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 3; /* NEXT */
        } else if (total == 0) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 0; /* START */
        } else {
            ui->scan_wiz_nav_focused = false;
            ui->scan_wiz_cursor = 3; /* NEXT */
        }
    } else if (tab == 2) {
        size_t nh = scan_wiz_tab2_count(m);
        ui->scan_wiz_nav_focused = (nh == 0);
        ui->scan_wiz_cursor = 1; /* NEXT */
    } else {
        ui->scan_wiz_nav_focused = true;
        ui->scan_wiz_cursor = 2; /* START TV */
    }
    ui->serial++;
}

void augma_ui_enter_scan_wizard_tab(AugmaUi *ui, const AugmaModel *m, size_t tab) {
    if (!ui || ui->screen != SCREEN_SCAN_WIZARD) return;
    scan_wiz_enter_tab(ui, m, tab < 4 ? tab : 0);
}

static size_t scan_wiz_populate_actions(const AugmaUi *ui, const AugmaModel *m, AugmaView *out) {
    char title_buf[96] = {0};
    size_t n = 0;

    if (ui->scan_wiz_tab == 0 && ui->scan_wiz_tuner_cursor < ui->scan_wiz_n_tuners) {
        const AugmaTunerEntry *t = &ui->scan_wiz_tuners[ui->scan_wiz_tuner_cursor];
        augma_strlcpy(title_buf, t->model[0] ? t->model : t->name, sizeof(title_buf));
        if (out) {
            augma_strlcpy(out->scan_wizard.actions[0].label,
                          t->enabled ? _("ui.tuner.disable") : _("ui.tuner.enable"), sizeof(out->scan_wizard.actions[0].label));
            augma_strlcpy(out->scan_wizard.actions[0].badge,
                          t->enabled ? _("ui.badge.disable") : _("ui.badge.enable"), sizeof(out->scan_wizard.actions[0].badge));
            out->scan_wizard.actions[0].danger = t->enabled;

            if (t->adapter_idx == 0) {
                augma_strlcpy(out->scan_wizard.actions[1].label, _("ui.tuner.builtin_pinned"),
                              sizeof(out->scan_wizard.actions[1].label));
                augma_strlcpy(out->scan_wizard.actions[1].badge, _("ui.badge.locked"),
                              sizeof(out->scan_wizard.actions[1].badge));
                out->scan_wizard.actions[1].active = true;
                out->scan_wizard.actions[1].disabled = true;
            } else {
                augma_strlcpy(out->scan_wizard.actions[1].label,
                              t->pinned ? _("ui.tuner.udev_unpin") : _("ui.tuner.udev_pin"),
                              sizeof(out->scan_wizard.actions[1].label));
                augma_strlcpy(out->scan_wizard.actions[1].badge,
                              t->pinned ? _("ui.badge.unpin") : _("ui.badge.pin"),
                              sizeof(out->scan_wizard.actions[1].badge));
                out->scan_wizard.actions[1].active = t->pinned;
                out->scan_wizard.actions[1].danger = t->pinned;
            }

            augma_strlcpy(out->scan_wizard.actions[2].label, _("ui.action.close"),
                          sizeof(out->scan_wizard.actions[2].label));
            augma_strlcpy(out->scan_wizard.actions[2].badge, _("ui.badge.close"),
                          sizeof(out->scan_wizard.actions[2].badge));
        }
        n = 3;
    } else if (ui->scan_wiz_tab == 1 && !ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
        if (scan_wiz_showing_raw_items(ui, m) && ui->scan_wiz_n_items > 0) {
            size_t idx = ui->scan_wiz_ch_cursor < ui->scan_wiz_n_items ? ui->scan_wiz_ch_cursor : 0;
            augma_strlcpy(title_buf, ui->scan_wiz_items[idx].name, sizeof(title_buf));
            if (out) {
                augma_strlcpy(out->scan_wizard.actions[0].label, _("ui.scan.rescan_band"),
                              sizeof(out->scan_wizard.actions[0].label));
                augma_strlcpy(out->scan_wizard.actions[0].badge, _("ui.badge.rescan"),
                              sizeof(out->scan_wizard.actions[0].badge));
                augma_strlcpy(out->scan_wizard.actions[1].label, _("ui.action.close"),
                              sizeof(out->scan_wizard.actions[1].label));
                augma_strlcpy(out->scan_wizard.actions[1].badge, _("ui.badge.close"),
                              sizeof(out->scan_wizard.actions[1].badge));
            }
            n = 2;
        } else if (m) {
            const AugmaService *s = scan_wiz_tab1_service_at(ui, m, ui->scan_wiz_ch_cursor);
            bool is_hid = s ? augma_model_service_hidden(m, s->id) : false;
            augma_strlcpy(title_buf, s ? s->name : _("ui.channel.actions"), sizeof(title_buf));
            if (out) {
                augma_strlcpy(out->scan_wizard.actions[0].label,
                              is_hid ? _("ui.channel.show_in_guide") : _("ui.channel.hide"),
                              sizeof(out->scan_wizard.actions[0].label));
                augma_strlcpy(out->scan_wizard.actions[0].badge,
                              is_hid ? _("ui.badge.show") : _("ui.badge.hide"),
                              sizeof(out->scan_wizard.actions[0].badge));
                out->scan_wizard.actions[0].danger = !is_hid;

                augma_strlcpy(out->scan_wizard.actions[1].label, _("ui.scan.rescan_band"),
                              sizeof(out->scan_wizard.actions[1].label));
                augma_strlcpy(out->scan_wizard.actions[1].badge, _("ui.badge.rescan"),
                              sizeof(out->scan_wizard.actions[1].badge));

                augma_strlcpy(out->scan_wizard.actions[2].label, _("ui.action.close"),
                              sizeof(out->scan_wizard.actions[2].label));
                augma_strlcpy(out->scan_wizard.actions[2].badge, _("ui.badge.close"),
                              sizeof(out->scan_wizard.actions[2].badge));
            }
            n = 3;
        }
    } else if (ui->scan_wiz_tab == 2 && m && m->settings) {
        const AugmaSettingEntry *e = augma_settings_item_at(
            m->settings, AUGMA_CAT_DISPLAY, ui->scan_wiz_hdmi_cursor);
        if (e && e->desc) {
            augma_strlcpy(title_buf, _(e->desc->label), sizeof(title_buf));
            AugmaSettingValue cur_v = {0};
            bool has_val = (e->provider && e->provider->get &&
                            e->provider->get(e->provider->self, e->desc->id, &cur_v));
            if (e->desc->type == AUGMA_SET_TOGGLE) {
                if (out) {
                    augma_strlcpy(out->scan_wizard.actions[0].label, _("ui.status.enabled_on"),
                                  sizeof(out->scan_wizard.actions[0].label));
                    augma_strlcpy(out->scan_wizard.actions[0].badge, _("ui.status.on"),
                                  sizeof(out->scan_wizard.actions[0].badge));
                    out->scan_wizard.actions[0].active = has_val && (cur_v.i != 0);

                    augma_strlcpy(out->scan_wizard.actions[1].label, _("ui.status.disabled_off"),
                                  sizeof(out->scan_wizard.actions[1].label));
                    augma_strlcpy(out->scan_wizard.actions[1].badge, _("ui.status.off"),
                                  sizeof(out->scan_wizard.actions[1].badge));
                    out->scan_wizard.actions[1].active = has_val && (cur_v.i == 0);

                    augma_strlcpy(out->scan_wizard.actions[2].label, _("ui.action.cancel"),
                                  sizeof(out->scan_wizard.actions[2].label));
                    augma_strlcpy(out->scan_wizard.actions[2].badge, _("ui.badge.close"),
                                  sizeof(out->scan_wizard.actions[2].badge));
                }
                n = 3;
            } else if (e->desc->type == AUGMA_SET_ENUM && e->desc->options && e->desc->n_options > 0) {
                size_t oc = e->desc->n_options;
                if (oc > 7) oc = 7;
                if (out) {
                    for (size_t i = 0; i < oc; i++) {
                        bool is_cur = has_val && (cur_v.i == (int32_t)i);
                        augma_strlcpy(out->scan_wizard.actions[i].label,
                                      e->desc->options[i].label,
                                      sizeof(out->scan_wizard.actions[i].label));
                        augma_strlcpy(out->scan_wizard.actions[i].badge,
                                      is_cur ? _("ui.badge.active") : _("ui.badge.select"),
                                      sizeof(out->scan_wizard.actions[i].badge));
                        out->scan_wizard.actions[i].active = is_cur;
                    }
                    augma_strlcpy(out->scan_wizard.actions[oc].label, _("ui.action.cancel"),
                                  sizeof(out->scan_wizard.actions[oc].label));
                    augma_strlcpy(out->scan_wizard.actions[oc].badge, _("ui.badge.close"),
                                  sizeof(out->scan_wizard.actions[oc].badge));
                }
                n = oc + 1;
            } else if (e->desc->type == AUGMA_SET_ACTION) {
                if (out) {
                    augma_strlcpy(out->scan_wizard.actions[0].label, _("ui.action.execute"),
                                  sizeof(out->scan_wizard.actions[0].label));
                    augma_strlcpy(out->scan_wizard.actions[0].badge, _("ui.badge.run"),
                                  sizeof(out->scan_wizard.actions[0].badge));
                    augma_strlcpy(out->scan_wizard.actions[1].label, _("ui.action.cancel"),
                                  sizeof(out->scan_wizard.actions[1].label));
                    augma_strlcpy(out->scan_wizard.actions[1].badge, _("ui.badge.close"),
                                  sizeof(out->scan_wizard.actions[1].badge));
                }
                n = 2;
            } else {
                if (out) {
                    augma_strlcpy(out->scan_wizard.actions[0].label, _("ui.action.close"),
                                  sizeof(out->scan_wizard.actions[0].label));
                    augma_strlcpy(out->scan_wizard.actions[0].badge, _("ui.badge.close"),
                                  sizeof(out->scan_wizard.actions[0].badge));
                }
                n = 1;
            }
        }
    }

    if (out) {
        augma_strlcpy(out->scan_wizard.action_title, title_buf,
                      sizeof(out->scan_wizard.action_title));
        out->scan_wizard.n_actions = n;
    }
    return n;
}

static void scan_wiz_start_selected(AugmaUi *ui, const AugmaModel *m) {
    char bands[6][16];
    char indiv_csv[48] = {0};
    size_t nb = scan_wiz_available_bands(ui, m, bands, 6, NULL, 0, indiv_csv, sizeof(indiv_csv));
    if (nb == 0 || !ui->scan_wiz_band[0]) {
        augma_ui_set_scan_wizard_error(ui, _("ui.scan.no_enabled_tuner"));
        return;
    }
    const char *target = (strcmp(ui->scan_wiz_band, "ALL") == 0 && indiv_csv[0])
        ? indiv_csv : ui->scan_wiz_band;
    ui->scan_wiz_completed = false;
    ui->scan_wiz_has_error = false;
    ui->scan_wiz_error_msg[0] = '\0';
    ui->scan_wiz_n_items = 0;
    ui->scan_wiz_scroll = 0;
    ui->scan_wiz_ch_cursor = 0;
    ui->scan_wiz_nav_focused = true;
    ui->scan_wiz_cursor = 0;
    if (ui->intents.scan_wizard_start) {
        ui->intents.scan_wizard_start(ui->ud, target, -1);
    }
}

static bool scan_wiz_select_band(AugmaUi *ui, const AugmaModel *m, const char *want_band, bool cycle_next) {
    char bands[6][16];
    size_t nb = scan_wiz_available_bands(ui, m, bands, 6, NULL, 0, NULL, 0);
    if (nb == 0) return false;
    size_t next_idx = 0;
    if (cycle_next) {
        size_t cur = 0;
        for (size_t i = 0; i < nb; i++) {
            if (strcmp(ui->scan_wiz_band, bands[i]) == 0) { cur = i; break; }
        }
        next_idx = (cur + 1) % nb;
    } else if (want_band && want_band[0]) {
        bool found = false;
        for (size_t i = 0; i < nb; i++) {
            if (strcmp(want_band, bands[i]) == 0) { next_idx = i; found = true; break; }
        }
        if (!found) return false;
    }
    augma_strlcpy(ui->scan_wiz_band, bands[next_idx], sizeof(ui->scan_wiz_band));
    ui->scan_wiz_completed = false;
    ui->scan_wiz_has_error = false;
    ui->scan_wiz_error_msg[0] = '\0';
    ui->scan_wiz_scroll = 0;
    ui->scan_wiz_ch_cursor = 0;
    ui->scan_wiz_n_items = 0;
    ui->serial++;
    return true;
}

static void handle_scan_wizard_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, int64_t now_ms) {
    size_t nb = (ui->scan_wiz_tab == 1) ? 4 : ((ui->scan_wiz_tab == 0) ? 2 : 3);

    /* 1. Expanded Action Menu mode */
    if (ui->scan_wiz_action_open) {
        size_t na = scan_wiz_populate_actions(ui, m, NULL);
        if (na == 0) {
            ui->scan_wiz_action_open = false;
            ui->serial++;
            return;
        }
        if (a == ACT_BACK) {
            ui->scan_wiz_action_open = false;
            ui->serial++;
            return;
        }
        if (a == ACT_UP) {
            ui->scan_wiz_action_cursor = (ui->scan_wiz_action_cursor == 0)
                ? na - 1 : ui->scan_wiz_action_cursor - 1;
            ui->serial++;
            return;
        }
        if (a == ACT_DOWN) {
            ui->scan_wiz_action_cursor = (ui->scan_wiz_action_cursor + 1) % na;
            ui->serial++;
            return;
        }
        if (a == ACT_OK) {
            size_t sel = ui->scan_wiz_action_cursor;
            if (ui->scan_wiz_tab == 0 && ui->scan_wiz_tuner_cursor < ui->scan_wiz_n_tuners) {
                const AugmaTunerEntry *t = &ui->scan_wiz_tuners[ui->scan_wiz_tuner_cursor];
                if (sel == 0) {
                    if (ui->intents.scan_wizard_toggle_tuner) {
                        ui->intents.scan_wizard_toggle_tuner(ui->ud, t->name);
                    }
                    ui->scan_wiz_action_open = false;
                } else if (sel == 1) {
                    if (t->adapter_idx != 0) {
                        if (ui->intents.scan_wizard_toggle_pin) {
                            ui->intents.scan_wizard_toggle_pin(ui->ud, t->name);
                        }
                        ui->scan_wiz_action_open = false;
                    }
                } else {
                    ui->scan_wiz_action_open = false;
                }
            } else if (ui->scan_wiz_tab == 1) {
                if (scan_wiz_showing_raw_items(ui, m) && ui->scan_wiz_n_items > 0) {
                    if (sel == 0) {
                        ui->scan_wiz_action_open = false;
                        scan_wiz_start_selected(ui, m);
                    } else {
                        ui->scan_wiz_action_open = false;
                    }
                } else if (m) {
                    if (sel == 0) {
                        const AugmaService *s = scan_wiz_tab1_service_at(ui, m, ui->scan_wiz_ch_cursor);
                        if (s && ui->intents.scan_wizard_toggle_hide) {
                            ui->intents.scan_wizard_toggle_hide(ui->ud, s->id);
                        }
                        ui->scan_wiz_action_open = false;
                    } else if (sel == 1) {
                        ui->scan_wiz_action_open = false;
                        scan_wiz_start_selected(ui, m);
                    } else {
                        ui->scan_wiz_action_open = false;
                    }
                } else {
                    ui->scan_wiz_action_open = false;
                }
            } else if (ui->scan_wiz_tab == 2 && m && m->settings) {
                const AugmaSettingEntry *e = augma_settings_item_at(
                    m->settings, AUGMA_CAT_DISPLAY, ui->scan_wiz_hdmi_cursor);
                if (e && e->desc && e->provider) {
                    if (e->desc->type == AUGMA_SET_TOGGLE && sel < 2 &&
                        e->provider->get && ui->intents.setting_set) {
                        AugmaSettingValue cur_v = {0};
                        if (e->provider->get(e->provider->self, e->desc->id, &cur_v)) {
                            AugmaSettingValue nxt = cur_v;
                            nxt.i = (sel == 0) ? 1 : 0;
                            ui->intents.setting_set(ui->ud, e->desc->id, &nxt);
                        }
                    } else if (e->desc->type == AUGMA_SET_ENUM && sel + 1 < na &&
                               e->provider->get && ui->intents.setting_set) {
                        AugmaSettingValue cur_v = {0};
                        if (e->provider->get(e->provider->self, e->desc->id, &cur_v)) {
                            AugmaSettingValue nxt = cur_v;
                            nxt.i = (int32_t)sel;
                            ui->intents.setting_set(ui->ud, e->desc->id, &nxt);
                        }
                    } else if (e->desc->type == AUGMA_SET_ACTION && sel == 0 &&
                               ui->intents.setting_invoke) {
                        ui->intents.setting_invoke(ui->ud, e->desc->id);
                    }
                }
                ui->scan_wiz_action_open = false;
            } else {
                ui->scan_wiz_action_open = false;
            }
            ui->serial++;
        }
        return;
    }

    if (a == ACT_BACK) {
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        if (ui->intents.scan_wizard_close) ui->intents.scan_wizard_close(ui->ud);
        return;
    }

    if (ui->scan_wiz_tab == 1 && !ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
        if (a == ACT_BAND_GR)   { scan_wiz_select_band(ui, m, "GR", false); return; }
        if (a == ACT_BAND_BS)   { scan_wiz_select_band(ui, m, "BS", false); return; }
        if (a == ACT_BAND_CS)   { scan_wiz_select_band(ui, m, "CS", false); return; }
        if (a == ACT_BAND_BS4K) { scan_wiz_select_band(ui, m, "BS4K", false); return; }
        if (a == ACT_BAND_NEXT) { scan_wiz_select_band(ui, m, NULL, true); return; }
    }

    /* 2. Bottom Navigation Bar mode */
    if (ui->scan_wiz_nav_focused || ui->scan_wiz_tab == 3) {
        if (a == ACT_LEFT) {
            ui->scan_wiz_cursor = (ui->scan_wiz_cursor == 0) ? nb - 1 : ui->scan_wiz_cursor - 1;
            ui->serial++;
            return;
        }
        if (a == ACT_RIGHT) {
            ui->scan_wiz_cursor = (ui->scan_wiz_cursor + 1) % nb;
            ui->serial++;
            return;
        }
        if (a == ACT_UP || a == ACT_DOWN) {
            bool can_list = false;
            if (ui->scan_wiz_tab == 0 && ui->scan_wiz_n_tuners > 0) {
                can_list = true;
                if (a == ACT_DOWN) ui->scan_wiz_tuner_cursor = 0;
            } else if (ui->scan_wiz_tab == 1 && !ui->scan_wiz_scanning && !ui->scan_wiz_syncing &&
                       scan_wiz_tab1_total(ui, m) > 0) {
                can_list = true;
                if (a == ACT_DOWN) {
                    ui->scan_wiz_ch_cursor = 0;
                    ui->scan_wiz_scroll = 0;
                }
            } else if (ui->scan_wiz_tab == 2 && scan_wiz_tab2_count(m) > 0) {
                can_list = true;
                if (a == ACT_DOWN) ui->scan_wiz_hdmi_cursor = 0;
            }
            if (can_list) {
                ui->scan_wiz_nav_focused = false;
                ui->serial++;
            }
            return;
        }
        if (a == ACT_OK) {
            if (ui->scan_wiz_tab == 0) {
                if (ui->scan_wiz_cursor == 0) {
                    scan_wiz_enter_tab(ui, m, 1);
                } else {
                    set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
                    if (ui->intents.scan_wizard_close) ui->intents.scan_wizard_close(ui->ud);
                }
            } else if (ui->scan_wiz_tab == 1) {
                if (ui->scan_wiz_cursor == 0) {
                    if (ui->scan_wiz_scanning) {
                        if (ui->intents.scan_wizard_stop) ui->intents.scan_wizard_stop(ui->ud);
                    } else if (!ui->scan_wiz_syncing) {
                        scan_wiz_start_selected(ui, m);
                    }
                } else if (ui->scan_wiz_cursor == 1 && !ui->scan_wiz_scanning && !ui->scan_wiz_syncing) {
                    scan_wiz_select_band(ui, m, NULL, true);
                } else if (ui->scan_wiz_cursor == 2) {
                    scan_wiz_enter_tab(ui, m, 0);
                } else if (ui->scan_wiz_cursor == 3) {
                    scan_wiz_enter_tab(ui, m, 2);
                }
            } else if (ui->scan_wiz_tab == 2) {
                if (ui->scan_wiz_cursor == 0) {
                    scan_wiz_enter_tab(ui, m, 1);
                } else if (ui->scan_wiz_cursor == 1) {
                    scan_wiz_enter_tab(ui, m, 3);
                } else {
                    set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
                    if (ui->intents.scan_wizard_close) ui->intents.scan_wizard_close(ui->ud);
                }
            } else { /* tab == 3: Welcome */
                if (ui->scan_wiz_cursor == 0) {
                    scan_wiz_enter_tab(ui, m, 2);
                } else if (ui->scan_wiz_cursor == 1) {
                    scan_wiz_enter_tab(ui, m, 0);
                } else {
                    set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
                    if (ui->intents.scan_wizard_start_tv) ui->intents.scan_wizard_start_tv(ui->ud);
                }
            }
        }
        return;
    }

    /* 3. List Focus mode */
    if (ui->scan_wiz_tab == 0) {
        if (ui->scan_wiz_n_tuners == 0) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 0;
            ui->serial++;
            return;
        }
        if (a == ACT_UP) {
            if (ui->scan_wiz_tuner_cursor > 0) {
                ui->scan_wiz_tuner_cursor--;
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 0; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_DOWN) {
            if (ui->scan_wiz_tuner_cursor + 1 < ui->scan_wiz_n_tuners) {
                ui->scan_wiz_tuner_cursor++;
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 0; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_OK) {
            ui->scan_wiz_action_open = true;
            ui->scan_wiz_action_cursor = 0;
            ui->serial++;
        }
    } else if (ui->scan_wiz_tab == 1) {
        size_t total = scan_wiz_tab1_total(ui, m);
        if (ui->scan_wiz_scanning || ui->scan_wiz_syncing || total == 0) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = (ui->scan_wiz_scanning || ui->scan_wiz_syncing) ? 0 : 3;
            ui->serial++;
            return;
        }
        if (a == ACT_LEFT) {
            if (ui->scan_wiz_ch_cursor > 0) {
                ui->scan_wiz_ch_cursor--;
                if (ui->scan_wiz_ch_cursor < ui->scan_wiz_scroll) {
                    ui->scan_wiz_scroll = (ui->scan_wiz_ch_cursor / 2) * 2;
                }
                ui->serial++;
            }
        } else if (a == ACT_RIGHT) {
            if (ui->scan_wiz_ch_cursor + 1 < total) {
                ui->scan_wiz_ch_cursor++;
                if (ui->scan_wiz_ch_cursor >= ui->scan_wiz_scroll + 12) {
                    ui->scan_wiz_scroll += 2;
                }
                ui->serial++;
            }
        } else if (a == ACT_UP) {
            if (ui->scan_wiz_ch_cursor >= 2) {
                ui->scan_wiz_ch_cursor -= 2;
                if (ui->scan_wiz_ch_cursor < ui->scan_wiz_scroll) {
                    ui->scan_wiz_scroll = (ui->scan_wiz_ch_cursor / 2) * 2;
                }
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 3; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_DOWN) {
            if (ui->scan_wiz_ch_cursor + 2 < total) {
                ui->scan_wiz_ch_cursor += 2;
                if (ui->scan_wiz_ch_cursor >= ui->scan_wiz_scroll + 12) {
                    ui->scan_wiz_scroll += 2;
                }
            } else if ((ui->scan_wiz_ch_cursor / 2) < ((total - 1) / 2)) {
                ui->scan_wiz_ch_cursor = total - 1;
                if (ui->scan_wiz_ch_cursor >= ui->scan_wiz_scroll + 12) {
                    ui->scan_wiz_scroll += 2;
                }
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 3; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_OK) {
            ui->scan_wiz_action_open = true;
            ui->scan_wiz_action_cursor = 0;
            ui->serial++;
        }
    } else if (ui->scan_wiz_tab == 2) {
        size_t nh = scan_wiz_tab2_count(m);
        if (nh == 0) {
            ui->scan_wiz_nav_focused = true;
            ui->scan_wiz_cursor = 1; /* NEXT */
            ui->serial++;
            return;
        }
        if (a == ACT_UP) {
            if (ui->scan_wiz_hdmi_cursor > 0) {
                ui->scan_wiz_hdmi_cursor--;
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 1; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_DOWN) {
            if (ui->scan_wiz_hdmi_cursor + 1 < nh) {
                ui->scan_wiz_hdmi_cursor++;
            } else {
                ui->scan_wiz_nav_focused = true;
                ui->scan_wiz_cursor = 1; /* NEXT */
            }
            ui->serial++;
        } else if (a == ACT_OK) {
            ui->scan_wiz_action_open = true;
            ui->scan_wiz_action_cursor = 0;
            if (m && m->settings) {
                const AugmaSettingEntry *e = augma_settings_item_at(
                    m->settings, AUGMA_CAT_DISPLAY, ui->scan_wiz_hdmi_cursor);
                if (e && e->desc && e->provider && e->provider->get) {
                    AugmaSettingValue cur_v = {0};
                    if (e->provider->get(e->provider->self, e->desc->id, &cur_v)) {
                        if (e->desc->type == AUGMA_SET_TOGGLE) {
                            ui->scan_wiz_action_cursor = cur_v.i ? 0 : 1;
                        } else if (e->desc->type == AUGMA_SET_ENUM && cur_v.i >= 0 &&
                                   (size_t)cur_v.i < e->desc->n_options && (size_t)cur_v.i < 7) {
                            ui->scan_wiz_action_cursor = (size_t)cur_v.i;
                        }
                    }
                }
            }
            ui->serial++;
        }
    }
}

void augma_ui_action(AugmaUi *ui, const AugmaModel *m, AugmaAction a, bool is_repeat, int64_t now_ms) {
    if (!ui || a == ACT_NONE) return;
    if (ui->screen == SCREEN_OTA) {
        const AugmaSettingEntry *e = m && m->settings ? augma_settings_find(m->settings, "ota.apply") : NULL;
        AugmaSettingValue v = {0};
        if (e && e->provider && e->provider->get) e->provider->get(e->provider->self, "ota.progress", &v);
        if (v.action_state == AUGMA_ACTION_PENDING && a == ACT_OK && !is_repeat && ui->intents.setting_invoke)
            ui->intents.setting_invoke(ui->ud, "ota.background");
        if (v.action_state != AUGMA_ACTION_PENDING && (a == ACT_BACK || a == ACT_EXIT)) {
            ui->alert_visible = false;
            set_screen(ui, m, SCREEN_SETTINGS, now_ms, 0);
            if (ui->intents.ota_close) ui->intents.ota_close(ui->ud);
        }
        return;
    }
    if (ui->setting_confirmation) {
        if (!is_repeat && (a == ACT_OK || a == ACT_BACK)) {
            if (ui->intents.confirm_setting) ui->intents.confirm_setting(ui->ud, a == ACT_OK);
        }
        return;
    }
    if (ui->toggle_confirm) {
        if (!is_repeat && (a == ACT_OK || a == ACT_BACK || a == ACT_EXIT)) {
            ui->toggle_confirm = false;
            ui->alert_visible = false;
            ui->alert_deadline_ms = -1;
            if (a == ACT_OK) {
                if (strcmp(ui->toggle_confirm_id, "procinfo.tty") == 0) {
                    if (ui->intents.setting_invoke) ui->intents.setting_invoke(ui->ud, ui->toggle_confirm_id);
                } else if (ui->intents.setting_set) {
                    ui->intents.setting_set(ui->ud, ui->toggle_confirm_id, &ui->toggle_confirm_val);
                }
            }
            ui->serial++;
        }
        return;
    }
    if (a == ACT_AUDIO_TRACK && !is_repeat) {
        if (ui->intents.audio_next) ui->intents.audio_next(ui->ud);
        return;
    }
    if (a == ACT_DISPLAY) a = ACT_INFO;

    if (is_repeat && ui->cfg.repeat_hz > 0) {
        int64_t min_gap = 1000 / ui->cfg.repeat_hz;
        if (now_ms - ui->last_repeat_ms < min_gap) return;
        ui->last_repeat_ms = now_ms;
    }

    if (a == ACT_STANDBY) {
        ui->sleep_deadline_ms = 0;
        if (ui->screen != SCREEN_STANDBY) {
            if (ui->intents.standby) ui->intents.standby(ui->ud, true);
            set_screen(ui, m, SCREEN_STANDBY, now_ms, 0);
        }
        return;
    }

    if (a == ACT_POWER) {
        if (ui->screen != SCREEN_STANDBY && ui->cfg.power_action && strcmp(ui->cfg.power_action, "none") == 0) return;
        bool wake = (ui->screen == SCREEN_STANDBY);
        if (!wake) ui->sleep_deadline_ms = 0;
        if (ui->intents.standby) ui->intents.standby(ui->ud, !wake);
        set_screen(ui, m, wake ? SCREEN_IDLE : SCREEN_STANDBY, now_ms, 0);
        return;
    }

    if (ui->screen == SCREEN_STANDBY) {
        if (a == ACT_CH_UP || a == ACT_CH_DOWN || a == ACT_OK || a == ACT_EPG ||
            a == ACT_INFO || a == ACT_MENU || is_digit_action(a, NULL, NULL)) {
            if (ui->intents.standby) ui->intents.standby(ui->ud, false);
            if (ui->cfg.splash_timeout_ms > 0) {
                augma_ui_show_splash(ui, now_ms);
            } else {
                set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
            }
        } else {
            return;
        }
    }

    if (ui->screen == SCREEN_SPLASH) {
        if (ui->splash_held) {
            if (a == ACT_BACK || a == ACT_EXIT) {
                set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
                if (ui->intents.cancel_startup) ui->intents.cancel_startup(ui->ud);
            } else if (a == ACT_OK && ui->alert_visible && ui->alert_is_error && ui->intents.retry) {
                ui->intents.retry(ui->ud);
            }
            return;
        }
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        if (a == ACT_BACK || a == ACT_EXIT) return;
    }

    if (a == ACT_OUTPUT_RESET) {
        invoke_hotkey_actions(ui, m, ACT_OUTPUT_RESET);
        return;
    }

    if (a == ACT_VOL_UP || a == ACT_VOL_DOWN) {
        if (ui->intents.volume_step) {
            ui->intents.volume_step(ui->ud, a == ACT_VOL_UP ? +5 : -5);
        }
        augma_ui_show_volume(ui, now_ms);
        return;
    }
    if (a == ACT_MUTE) {
        if (ui->intents.volume_toggle_mute) {
            ui->intents.volume_toggle_mute(ui->ud);
        }
        augma_ui_show_volume(ui, now_ms);
        return;
    }

    if (a == ACT_EXIT) {
        bool was_wizard = (ui->screen == SCREEN_SCAN_WIZARD);
        if (ui->alert_visible) {
            ui->alert_visible = false;
            ui->alert_deadline_ms = -1;
        }
        if (ui->vol_visible) {
            ui->vol_visible = false;
            ui->vol_deadline_ms = -1;
        }
        set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        if (was_wizard && ui->intents.scan_wizard_close) {
            ui->intents.scan_wizard_close(ui->ud);
        }
        return;
    }

    if (ui->screen == SCREEN_ABOUT) {
        handle_about_action(ui, m, a, now_ms);
        return;
    }

    if (ui->screen == SCREEN_TUNER_CONFLICT) {
        handle_conflict_action(ui, m, a, now_ms);
        return;
    }

    if (ui->screen == SCREEN_SCAN_WIZARD) {
        handle_scan_wizard_action(ui, m, a, now_ms);
        return;
    }

    if (ui->alert_visible && ui->alert_is_error &&
        (ui->screen == SCREEN_IDLE || ui->screen == SCREEN_INFO_BANNER)) {
        if (a == ACT_OK && ui->intents.retry) {
            ui->alert_visible = false;
            ui->intents.retry(ui->ud);
            ui->serial++;
            return;
        }
        if (a == ACT_BACK) {
            ui->alert_visible = false;
            ui->serial++;
            return;
        }
    }

    if (a == ACT_BAND_BS4K) { switch_to_band(ui, m, "BS4K", now_ms); return; }
    if (a == ACT_BAND_BS)   { switch_to_band(ui, m, "BS", now_ms); return; }
    if (a == ACT_BAND_CS)   { switch_to_band(ui, m, "CS", now_ms); return; }
    if (a == ACT_BAND_GR)   { switch_to_band(ui, m, "GR", now_ms); return; }
    if (a == ACT_BAND_NEXT) { cycle_next_band(ui, m, now_ms); return; }

    if (a == ACT_DIRECT_INPUT) {
        handle_zap_input(ui, m, a, now_ms);
        return;
    }

    if (a == ACT_TOOLS) {
        if (ui->screen == SCREEN_QUICK_TOOLS) {
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        } else {
            ui->tools_cursor = 0;
            ui->tools_scroll = 0;
            set_screen(ui, m, SCREEN_QUICK_TOOLS, now_ms, 0);
        }
        return;
    }

    if (ui->screen == SCREEN_QUICK_TOOLS) {
        const char *ids[TOOLS_MAX_ITEMS];
        size_t n = tools_items(m, ids);
        if (ui->tools_cursor >= n) ui->tools_cursor = n - 1;
        if (ui->tools_scroll > ui->tools_cursor) ui->tools_scroll = ui->tools_cursor;
        if (a == ACT_BACK) set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        else if (a == ACT_UP || a == ACT_DOWN) {
            ui->tools_cursor = (ui->tools_cursor + n + (a == ACT_UP ? -1 : 1)) % n;
            if (ui->tools_cursor < ui->tools_scroll) ui->tools_scroll = ui->tools_cursor;
            if (ui->tools_cursor >= ui->tools_scroll + TOOLS_VISIBLE_ROWS)
                ui->tools_scroll = ui->tools_cursor - TOOLS_VISIBLE_ROWS + 1;
            ui->serial++;
        } else if (a == ACT_OK || a == ACT_LEFT || a == ACT_RIGHT) {
            const char *id = ids[ui->tools_cursor];
            int delta = a == ACT_LEFT ? -1 : 1;
            if (!strcmp(id, "sleep")) {
                const int minutes[] = {0, 30, 60, 90, 120};
                int current = 0;
                if (ui->sleep_deadline_ms > now_ms) {
                    int remaining = (int)((ui->sleep_deadline_ms - now_ms + 59999) / 60000);
                    while (current < 4 && minutes[current] < remaining) current++;
                }
                current = (current + 5 + delta) % 5;
                ui->sleep_deadline_ms = minutes[current] ? now_ms + (int64_t)minutes[current] * 60000 : 0;
            } else {
                const AugmaSettingEntry *e = augma_settings_find(m->settings, id);
                AugmaSettingValue v = {0};
                if (e && e->provider->get(e->provider->self, id, &v)) {
                    if (e->desc->type == AUGMA_SET_ACTION) {
                        if (a == ACT_OK && ui->intents.audio_next) ui->intents.audio_next(ui->ud);
                    } else if (e->desc->type == AUGMA_SET_TOGGLE) {
                        v.i = !v.i;
                        if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, id, &v);
                    } else if (e->desc->type == AUGMA_SET_ENUM && e->desc->n_options) {
                        v.i = (v.i + (int)e->desc->n_options + delta) % (int)e->desc->n_options;
                        if (ui->intents.setting_set) ui->intents.setting_set(ui->ud, id, &v);
                    }
                }
            }
            ui->serial++;
        }
        return;
    }

    /* Color keys map to bands in IDLE/BANNER, tabs in DRAWER */
    int color_idx = -1;
    if (a == ACT_COLOR_BLUE) color_idx = 0;
    else if (a == ACT_COLOR_RED) color_idx = 1;
    else if (a == ACT_COLOR_GREEN) color_idx = 2;
    else if (a == ACT_COLOR_YELLOW) color_idx = 3;
    if (color_idx >= 0) {
        const char *band = effective_color_band(ui, color_idx);
        if (ui->screen == SCREEN_CHANNEL_DRAWER) {
            select_drawer_band_by_name(ui, m, band, now_ms);
            return;
        }
        if (ui->screen == SCREEN_IDLE || ui->screen == SCREEN_INFO_BANNER) {
            switch_to_band(ui, m, band, now_ms);
            return;
        }
    }

    switch (ui->screen) {
    case SCREEN_IDLE:
        if (a == ACT_INFO) {
            enter_banner(ui, m, now_ms);
        } else if (a == ACT_CH_UP || a == ACT_UP || a == ACT_RIGHT) {
            tune_adjacent(ui, m, +1, now_ms);
        } else if (a == ACT_CH_DOWN || a == ACT_DOWN || a == ACT_LEFT) {
            tune_adjacent(ui, m, -1, now_ms);
        } else if (is_digit_action(a, NULL, NULL)) {
            handle_zap_input(ui, m, a, now_ms);
        } else if (a == ACT_EPG || a == ACT_OK) {
            enter_drawer(ui, m, now_ms);
        } else if (a == ACT_MENU) {
            enter_settings(ui, m, now_ms);
        }
        break;

    case SCREEN_INFO_BANNER:
        if (a == ACT_INFO || a == ACT_BACK) {
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        } else if (a == ACT_CH_UP || a == ACT_UP || a == ACT_RIGHT) {
            tune_adjacent(ui, m, +1, now_ms);
        } else if (a == ACT_CH_DOWN || a == ACT_DOWN || a == ACT_LEFT) {
            tune_adjacent(ui, m, -1, now_ms);
        } else if (is_digit_action(a, NULL, NULL)) {
            handle_zap_input(ui, m, a, now_ms);
        } else if (a == ACT_EPG) {
            enter_drawer(ui, m, now_ms);
        } else if (a == ACT_MENU) {
            enter_settings(ui, m, now_ms);
        }
        break;

    case SCREEN_NUMERIC_ZAP:
        if (is_digit_action(a, NULL, NULL)) {
            handle_zap_input(ui, m, a, now_ms);
        } else if (a == ACT_OK) {
            commit_zap(ui, m, now_ms);
        } else if (a == ACT_BACK) {
            set_screen(ui, m, ui->prev_screen, now_ms,
                       ui->prev_screen == SCREEN_INFO_BANNER ? ui->cfg.banner_timeout_ms : 0);
        } else if (a == ACT_EPG) {
            enter_drawer(ui, m, now_ms);
        } else if (a == ACT_MENU) {
            enter_settings(ui, m, now_ms);
        }
        break;

    case SCREEN_CHANNEL_DRAWER: {
        rebuild_drawer_tabs(ui, m);
        const AugmaService *list[256];
        size_t total = filtered_services(ui, m, list, 256, augma_wall_ms());

        if (a == ACT_EPG || a == ACT_BACK) {
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        } else if (a == ACT_MENU) {
            enter_settings(ui, m, now_ms);
        } else if (is_digit_action(a, NULL, NULL)) {
            handle_zap_input(ui, m, a, now_ms);
        } else if (a == ACT_LEFT || a == ACT_RIGHT) {
            if (ui->drawer_n_tabs > 0) {
                if (a == ACT_LEFT) {
                    ui->drawer_tab = (ui->drawer_tab + ui->drawer_n_tabs - 1) % ui->drawer_n_tabs;
                } else {
                    ui->drawer_tab = (ui->drawer_tab + 1) % ui->drawer_n_tabs;
                }
                ui->drawer_cursor = 0;
                ui->drawer_scroll = 0;
                ui->serial++;
                total = filtered_services(ui, m, list, 256, augma_wall_ms());
                request_drawer_programs(ui, list, total);
            }
        } else if ((a == ACT_UP || a == ACT_DOWN || a == ACT_CH_UP || a == ACT_CH_DOWN) && total > 0) {
            int delta = 0;
            if (a == ACT_UP) delta = -1;
            else if (a == ACT_DOWN) delta = +1;
            else if (a == ACT_CH_UP) delta = -DRAWER_VISIBLE_ROWS;
            else if (a == ACT_CH_DOWN) delta = +DRAWER_VISIBLE_ROWS;

            int next = (int)ui->drawer_cursor + delta;
            if (a == ACT_UP || a == ACT_DOWN) {
                if (next < 0) next = (int)total - 1;
                if (next >= (int)total) next = 0;
            } else {
                if (next < 0) next = 0;
                if (next >= (int)total) next = (int)total - 1;
            }
            ui->drawer_cursor = (size_t)next;
            if (ui->drawer_cursor < ui->drawer_scroll) {
                ui->drawer_scroll = ui->drawer_cursor;
            } else if (ui->drawer_cursor >= ui->drawer_scroll + DRAWER_VISIBLE_ROWS) {
                ui->drawer_scroll = ui->drawer_cursor - DRAWER_VISIBLE_ROWS + 1;
            }
            ui->serial++;
            request_drawer_programs(ui, list, total);
        } else if (a == ACT_OK && total > 0 && ui->drawer_cursor < total) {
            const AugmaService *sel = list[ui->drawer_cursor];
            if (!augma_model_service_playable(m, sel)) {
                AugmaError err;
                augma_error_set(&err, AUGMA_ERR_STREAM_FORMAT, "%s %03u", sel->type, sel->number);
                augma_ui_show_alert(ui, &err, true, now_ms);
            } else {
                if (!m || m->current_service != sel->id) {
                    tune_service(ui, m, sel, now_ms);
                } else {
                    enter_banner(ui, m, now_ms);
                }
            }
        }
        break;
    }

    case SCREEN_SETTINGS:
        handle_settings_action(ui, m, a, now_ms);
        break;

    case SCREEN_QUICK_TOOLS:
        break;

    case SCREEN_ABOUT:
    case SCREEN_TUNER_CONFLICT:
    case SCREEN_SCAN_WIZARD:
    case SCREEN_OTA:
    case SCREEN_SPLASH:
    case SCREEN_STANDBY:
        break;
    }
}

void augma_ui_tick(AugmaUi *ui, const AugmaModel *m, int64_t now_ms) {
    if (!ui) return;
    if (ui->sleep_deadline_ms > 0 && now_ms >= ui->sleep_deadline_ms) {
        ui->sleep_deadline_ms = 0;
        if (ui->screen != SCREEN_STANDBY) {
            if (ui->intents.standby) ui->intents.standby(ui->ud, true);
            set_screen(ui, m, SCREEN_STANDBY, now_ms, 0);
        }
    }
    if (ui->alert_visible && ui->alert_deadline_ms >= 0 && now_ms >= ui->alert_deadline_ms) {
        ui->alert_visible = false;
        ui->alert_deadline_ms = -1;
        ui->serial++;
    }
    if (ui->vol_visible && ui->vol_deadline_ms >= 0 && now_ms >= ui->vol_deadline_ms) {
        ui->vol_visible = false;
        ui->vol_deadline_ms = -1;
        ui->serial++;
    }
    if (ui->screen_deadline_ms >= 0 && now_ms >= ui->screen_deadline_ms) {
        if (ui->screen == SCREEN_SPLASH && ui->splash_held) {
            ui->screen_deadline_ms = -1;
        } else if (ui->screen == SCREEN_INFO_BANNER || ui->screen == SCREEN_SPLASH) {
            set_screen(ui, m, SCREEN_IDLE, now_ms, 0);
        } else if (ui->screen == SCREEN_NUMERIC_ZAP) {
            commit_zap(ui, m, now_ms);
        }
    }
}

int64_t augma_ui_next_deadline(const AugmaUi *ui) {
    if (!ui) return -1;
    int64_t d = ui->screen_deadline_ms;
    if (ui->sleep_deadline_ms > 0 && (d < 0 || ui->sleep_deadline_ms < d)) d = ui->sleep_deadline_ms;
    if (ui->alert_visible && ui->alert_deadline_ms >= 0) {
        if (d < 0 || ui->alert_deadline_ms < d) d = ui->alert_deadline_ms;
    }
    if (ui->vol_visible && ui->vol_deadline_ms >= 0) {
        if (d < 0 || ui->vol_deadline_ms < d) d = ui->vol_deadline_ms;
    }
    return d;
}

static void read_setting_str(const AugmaSettingsRegistry *reg, const char *id, char *dst, size_t n) {
    if (!reg || !id || !dst || n == 0) return;
    const AugmaSettingEntry *e = augma_settings_find(reg, id);
    if (!e || !e->provider || !e->provider->get) return;
    AugmaSettingValue v = { .progress_pct = -1 };
    if (!e->provider->get(e->provider->self, id, &v)) return;
    if (v.text[0]) {
        augma_strlcpy(dst, v.text, n);
    } else if (e->desc && e->desc->type == AUGMA_SET_ENUM && e->desc->options &&
               v.i >= 0 && (size_t)v.i < e->desc->n_options) {
        augma_strlcpy(dst, e->desc->options[v.i].label, n);
    }
}

void augma_ui_build_view(const AugmaUi *ui, const AugmaModel *m, int64_t wall_ms,
                         int64_t mono_ms, AugmaView *out) {
    memset(out, 0, sizeof(*out));
    if (!ui) return;

    out->screen = ui->screen;
    out->color_scheme = m ? m->color_scheme : AUGMA_SCHEME_LIGHT;
    out->os_telemetry = m ? m->os_telemetry : false;
    out->databroadcast_active = m ? m->databroadcast_active : false;
    out->databroadcast_supported = m ? m->databroadcast_supported : false;
    if (m) {
        out->video_rect = m->video_rect;
        out->remote = m->remote;
    }
    out->serial = ui->serial;
    out->wall_ms = wall_ms;
    out->screen_enter_ms = ui->screen_enter_ms;
    if (!ui->cfg.transitions || mono_ms < 0 || ui->screen == SCREEN_IDLE || ui->screen == SCREEN_STANDBY) {
        out->transition_t = 1.0f;
    } else {
        int64_t dt = mono_ms - ui->screen_enter_ms;
        if (dt <= 0) out->transition_t = 0.08f;
        else if (dt >= 160) out->transition_t = 1.0f;
        else {
            float u = (float)dt / 160.0f;
            float inv = 1.0f - u;
            out->transition_t = 1.0f - inv * inv * inv; /* cubic ease-out */
        }
    }
    out->live = m ? m->live_state : LIVE_IDLE;

    if (ui->screen == SCREEN_QUICK_TOOLS) {
        const char *ids[TOOLS_MAX_ITEMS];
        size_t count = tools_items(m, ids);
        size_t scroll = ui->tools_scroll < count ? ui->tools_scroll : 0;
        out->tools.n_rows = count - scroll;
        if (out->tools.n_rows > TOOLS_VISIBLE_ROWS) out->tools.n_rows = TOOLS_VISIBLE_ROWS;
        out->tools.focus_row = ui->tools_cursor < count ? ui->tools_cursor - scroll : 0;
        for (size_t i = 0; i < out->tools.n_rows; i++) {
            AugmaViewSettingRow *row = &out->tools.rows[i];
            const char *id = ids[scroll + i];
            if (!strcmp(id, "sleep")) {
                augma_strlcpy(row->label, _("ui.sleep.timer"), sizeof(row->label));
                if (ui->sleep_deadline_ms > mono_ms && mono_ms >= 0)
                    snprintf(row->value_text, sizeof(row->value_text), _("ui.sleep.minutes"), (long long)((ui->sleep_deadline_ms - mono_ms + 59999) / 60000));
                else augma_strlcpy(row->value_text, _("ui.status.off"), sizeof(row->value_text));
            } else {
                const AugmaSettingEntry *e = augma_settings_find(m->settings, id);
                AugmaSettingValue v = {0};
                augma_strlcpy(row->label, _(e->desc->label), sizeof(row->label));
                if (e->provider->get(e->provider->self, id, &v)) {
                    if (e->desc->type == AUGMA_SET_TOGGLE)
                        augma_strlcpy(row->value_text, v.i ? _("ui.status.on") : _("ui.status.off"), sizeof(row->value_text));
                    else if (e->desc->type == AUGMA_SET_ENUM && v.i >= 0 && (size_t)v.i < e->desc->n_options)
                        augma_strlcpy(row->value_text, e->desc->options[v.i].label, sizeof(row->value_text));
                    else if (e->desc->type == AUGMA_SET_ACTION)
                        augma_strlcpy(row->value_text, _("ui.action.switch"), sizeof(row->value_text));
                    else augma_strlcpy(row->value_text, v.text, sizeof(row->value_text));
                }
            }
        }
    }

    const AugmaService *cur = m ? augma_model_find_service(m, m->current_service) : NULL;
    if (!cur && m && augma_model_service_count(m) > 0) {
        cur = augma_model_service_at(m, 0);
    }
    if (cur) {
        populate_view_channel(&out->current, m, cur, wall_ms);
        const AugmaProgram *progs[2] = {NULL, NULL};
        size_t np = augma_model_programs(m, cur->id, wall_ms, progs, 2);
        if (np > 0 && progs[0]) {
            out->epg = VIEW_READY;
            if (progs[0]->start_ms <= wall_ms) {
                copy_program(&out->now, progs[0]);
                if (np > 1 && progs[1]) copy_program(&out->next, progs[1]);
            } else copy_program(&out->next, progs[0]);
        } else {
            out->epg = (m && !m->tv_loaded) ? VIEW_LOADING : VIEW_EMPTY;
        }
        out->n_badges = augma_model_collect_badges(m, cur, out->badges, AUGMA_MAX_BADGES);
    } else {
        out->epg = (m && m->tv_failed) ? VIEW_FAILED : VIEW_EMPTY;
        out->n_badges = augma_model_collect_badges(m, NULL, out->badges, AUGMA_MAX_BADGES);
    }
    augma_model_collect_summary(m, out->summary);

    if (ui->screen == SCREEN_CHANNEL_DRAWER) {
        AugmaUi tmp = *ui;
        rebuild_drawer_tabs(&tmp, m);
        out->drawer.n_tabs = tmp.drawer_n_tabs;
        out->drawer.active_tab = tmp.drawer_tab;
        for (size_t t = 0; t < tmp.drawer_n_tabs; t++) {
            augma_strlcpy(out->drawer.tabs[t], tmp.drawer_tabs[t], 8);
        }

        const AugmaService *list[256];
        size_t total = filtered_services(&tmp, m, list, 256, wall_ms);
        out->drawer.total = total;
        if (total == 0) {
            out->drawer.list = (m && m->tv_failed) ? VIEW_FAILED
                             : (m && !m->tv_loaded) ? VIEW_LOADING : VIEW_EMPTY;
        } else {
            out->drawer.list = VIEW_READY;
            size_t cursor = tmp.drawer_cursor < total ? tmp.drawer_cursor : 0;
            size_t scroll = tmp.drawer_scroll;
            if (scroll > cursor) scroll = cursor;
            if (cursor >= scroll + DRAWER_VISIBLE_ROWS) scroll = cursor - DRAWER_VISIBLE_ROWS + 1;
            out->drawer.first_index = scroll;
            out->drawer.focus_row = cursor - scroll;

            size_t n_vis = 0;
            for (size_t i = scroll; i < total && n_vis < DRAWER_VISIBLE_ROWS; i++) {
                populate_view_channel(&out->drawer.rows[n_vis++], m, list[i], wall_ms);
            }
            out->drawer.n_rows = n_vis;

            const AugmaService *sel = list[cursor];
            if (sel) {
                augma_strlcpy(out->drawer.insp_pills[0], sel->type, 16);
                augma_strlcpy(out->drawer.insp_pills[1],
                    sel->native_format == AUGMA_FMT_TLV ? "MMT/TLV" : "MPEG-TS", 16);
                if (sel->channel[0]) augma_strlcpy(out->drawer.insp_pills[2], sel->channel, 16);
                out->drawer.insp_logo = augma_model_service_logo(m, sel);
                out->insp_service_id = sel->service_id;

                const AugmaProgram *progs[3] = {NULL, NULL, NULL};
                size_t np = augma_model_programs(m, sel->id, wall_ms, progs, 3);
                if (np > 0) {
                    out->drawer.insp = VIEW_READY;
                    if (progs[0]->start_ms <= wall_ms) {
                        copy_program(&out->drawer.insp_now, progs[0]);
                        if (np > 1) copy_program(&out->drawer.insp_next, progs[1]);
                        if (np > 2) copy_program(&out->drawer.insp_later, progs[2]);
                    } else {
                        copy_program(&out->drawer.insp_next, progs[0]);
                        if (np > 1) copy_program(&out->drawer.insp_later, progs[1]);
                    }
                } else {
                    out->drawer.insp = VIEW_EMPTY;
                }
            }
        }
    }

    if (ui->screen == SCREEN_SETTINGS && m && m->settings) {
        out->settings.text_editing = ui->text_editing;
        augma_strlcpy(out->settings.text_value, ui->text_value, sizeof(out->settings.text_value));
        out->settings.text_key = ui->text_key;
        out->settings.text_qwerty = ui->text_qwerty;
        out->settings.qr_active = ui->qr_active;
        augma_strlcpy(out->settings.qr_title, ui->qr_title, sizeof(out->settings.qr_title));
        augma_strlcpy(out->settings.qr_text, ui->qr_text, sizeof(out->settings.qr_text));
        size_t n_cats = augma_settings_category_count(m->settings);
        out->settings.n_cats = n_cats;
        size_t active_cat_idx = ui->set_cat_idx < n_cats ? ui->set_cat_idx : 0;
        out->settings.active_cat = active_cat_idx;
        out->settings.rail_focused = ui->set_rail_focused;
        out->settings.about_card_open = ui->about_card_open;
        out->settings.sources_open = ui->set_sources_open;
        out->settings.local_editor = ui->set_local_editor;
        out->settings.logout_focused = ui->set_logout_focused;

        for (size_t c = 0; c < n_cats && c < AUGMA_CAT__COUNT; c++) {
            AugmaSettingCategory cat = augma_settings_category_at(m->settings, c);
            out->settings.cats[c].icon = cat;
            augma_settings_category_meta(cat, m->locale,
                out->settings.cats[c].title, out->settings.cats[c].subtitle);
        }

        if (n_cats > 0) {
            AugmaSettingCategory cat = ui->set_local_editor == 1 ? AUGMA_CAT_LOCAL_CHANNEL :
                ui->set_local_editor == 2 ? AUGMA_CAT_LOCAL_TUNER : ui->set_sources_open ? AUGMA_CAT_SOURCES :
                augma_settings_category_at(m->settings, active_cat_idx);
            size_t total = augma_settings_item_count(m->settings, cat);
            out->settings.total = total;
            size_t cursor = (total > 0 && ui->set_row_cursor < total) ? ui->set_row_cursor : 0;
            size_t scroll = ui->set_row_scroll;
            if (scroll > cursor) scroll = cursor;
            if (cursor >= scroll + SETTINGS_VISIBLE_ROWS) scroll = cursor - SETTINGS_VISIBLE_ROWS + 1;
            out->settings.first_index = scroll;
            out->settings.focus_row = cursor - scroll;

            size_t n_rows = 0;
            for (size_t i = scroll; i < total && n_rows < SETTINGS_VISIBLE_ROWS; i++) {
                const AugmaSettingEntry *e = augma_settings_item_at(m->settings, cat, i);
                if (!e || !e->desc) continue;
                AugmaViewSettingRow *row = &out->settings.rows[n_rows++];
                memset(row, 0, sizeof(*row));
                augma_strlcpy(row->label, _(e->desc->label), sizeof(row->label));
                augma_strlcpy(row->hint, e->desc->hint[0] ? _(e->desc->hint) : "", sizeof(row->hint));
                row->type = e->desc->type;
                row->flags = e->desc->flags;
                row->editing = ui->set_value_editing && i == cursor;
                row->min = e->desc->min;
                row->max = e->desc->max;
                row->progress_pct = -1;

                AugmaSettingValue v = { .progress_pct = -1 };
                if (e->provider && e->provider->get) {
                    e->provider->get(e->provider->self, e->desc->id, &v);
                }
                if (row->editing) v.i = ui->set_edit_value;
                row->value_i = v.i;
                row->action_state = v.action_state;
                row->progress_pct = v.progress_pct;
                row->style = v.style;

                if (e->desc->type == AUGMA_SET_ENUM && e->desc->options &&
                    v.i >= 0 && (size_t)v.i < e->desc->n_options) {
                    augma_strlcpy(row->value_text, e->desc->options[v.i].label, sizeof(row->value_text));
                } else if (e->desc->type == AUGMA_SET_TOGGLE) {
                    augma_strlcpy(row->value_text, v.i ? _("ui.status.on") : _("ui.status.off"), sizeof(row->value_text));
                } else if (e->desc->type == AUGMA_SET_RANGE) {
                    snprintf(row->value_text, sizeof(row->value_text), "%d%s",
                             v.i, e->desc->unit);
                } else if (e->desc->type == AUGMA_SET_ACTION) {
                    if (strcmp(ui->set_armed_id, e->desc->id) == 0 &&
                        row->action_state != AUGMA_ACTION_PENDING) {
                        row->action_state = AUGMA_ACTION_ARMED;
                        augma_strlcpy(row->value_text, _("ui.action.confirm_execute"), sizeof(row->value_text));
                        row->style = AUGMA_BADGE_WARN;
                    } else if (v.text[0]) {
                        augma_strlcpy(row->value_text, v.text, sizeof(row->value_text));
                    } else {
                        augma_strlcpy(row->value_text, _("ui.action.execute_english"), sizeof(row->value_text));
                    }
                } else {
                    augma_strlcpy(row->value_text, v.text, sizeof(row->value_text));
                }
            }
            out->settings.n_rows = n_rows;

            if (!augma_settings_status(m->settings, cat, &out->settings.status)) {
                if (m->inline_status.visible && m->inline_status_cat == cat) {
                    out->settings.status = m->inline_status;
                } else {
                    out->settings.status.visible = false;
                    out->settings.status.progress_pct = -1;
                }
            }
            if (cat == AUGMA_CAT_ABOUT && ui->debug_hint[0] && mono_ms < ui->debug_hint_deadline_ms) {
                out->settings.status.visible = true;
                out->settings.status.style = AUGMA_BADGE_WARN;
                out->settings.status.progress_pct = -1;
                out->settings.status.code[0] = '\0';
                augma_strlcpy(out->settings.status.text, ui->debug_hint, sizeof(out->settings.status.text));
            }
        }

        const char *l_ok = (m && m->remote.labels.ok[0]) ? m->remote.labels.ok : _("ui.remote.ok");
        const char *l_back = (m && m->remote.labels.back[0]) ? m->remote.labels.back : _("ui.remote.back");
        const char *l_exit = (m && (m->remote.caps & AUGMA_RCAP_EXIT) && m->remote.labels.exit[0])
                             ? m->remote.labels.exit : l_back;
        if (ui->set_rail_focused) {
            snprintf(out->settings.footer_hint, sizeof(out->settings.footer_hint),
                _("ui.settings.category_navigation"), l_ok, l_exit);
        } else if (ui->set_value_editing) {
            snprintf(out->settings.footer_hint, sizeof(out->settings.footer_hint),
                _("ui.settings.apply_navigation"), l_ok, l_back);
        } else if (ui->set_sources_open || ui->set_local_editor) {
            snprintf(out->settings.footer_hint, sizeof(out->settings.footer_hint),
                _("ui.settings.item_navigation"), l_ok, l_back);
        } else {
            snprintf(out->settings.footer_hint, sizeof(out->settings.footer_hint),
                _("ui.settings.item_category_navigation"), l_ok, l_back);
        }
    }

    if (ui->screen == SCREEN_NUMERIC_ZAP) {
        out->zap.direct_mode = ui->zap_direct_mode;
        augma_strlcpy(out->zap.band, ui->zap_band, sizeof(out->zap.band));
        augma_strlcpy(out->zap.digits, ui->zap_digits, sizeof(out->zap.digits));
        out->zap.n_digits = ui->zap_n_digits;
        out->zap.deadline_ms = ui->screen_deadline_ms;
        out->zap.timeout_ms = ui->zap_direct_mode
            ? (ui->cfg.direct_timeout_ms > 0 ? ui->cfg.direct_timeout_ms : 3500)
            : (ui->cfg.zap_timeout_ms > 0 ? ui->cfg.zap_timeout_ms : 1800);

        const AugmaService *match = find_by_number(m, ui->zap_band, ui->zap_digits, ui->zap_n_digits, true);
        if (match) {
            out->zap.matched = true;
            out->zap.logo = augma_model_service_logo(m, match);
            char num[8];
            augma_model_format_number(match, num);
            snprintf(out->zap.match_text, sizeof(out->zap.match_text),
                     "%.7s %.7s / %.44s", match->type, num, match->name);
        } else {
            out->zap.matched = false;
            out->zap.logo = NULL;
            augma_strlcpy(out->zap.match_text, _("ui.channel.unregistered"), sizeof(out->zap.match_text));
        }
    }

    if (ui->screen == SCREEN_ABOUT ||
        (ui->screen == SCREEN_SETTINGS && m && m->settings &&
         augma_settings_category_at(m->settings, ui->set_cat_idx) == AUGMA_CAT_ABOUT)) {
        out->about.easter_egg_unlocked = ui->easter_egg_unlocked;
        augma_strlcpy(out->about.version, AUGMA_VERSION, sizeof(out->about.version));
        if (m && m->settings) {
            read_setting_str(m->settings, "core.profile", out->about.profile, sizeof(out->about.profile));
            read_setting_str(m->settings, "core.renderer", out->about.renderer, sizeof(out->about.renderer));
            read_setting_str(m->settings, "tv.health", out->about.tuner, sizeof(out->about.tuner));
            read_setting_str(m->settings, "pcsc.acas_number", out->about.cas, sizeof(out->about.cas));
            if (!out->about.cas[0]) {
                read_setting_str(m->settings, "pcsc.card", out->about.cas, sizeof(out->about.cas));
            }
#ifdef AUGMA_HAVE_MOCK
            if (!out->about.cas[0]) {
                read_setting_str(m->settings, "mock.pcsc.card", out->about.cas, sizeof(out->about.cas));
            }
#endif
            read_setting_str(m->settings, "procinfo.net_sys", out->about.net_mem, sizeof(out->about.net_mem));
#ifdef AUGMA_HAVE_MOCK
            if (!out->about.net_mem[0]) {
                read_setting_str(m->settings, "mock.sys.net", out->about.net_mem, sizeof(out->about.net_mem));
            }
#endif
            read_setting_str(m->settings, "core.remote", out->about.remote, sizeof(out->about.remote));
        }
        if (m && m->about_player[0]) {
            augma_strlcpy(out->about.player, m->about_player, sizeof(out->about.player));
        } else {
            augma_strlcpy(out->about.player, "Multi-Route Player Router (MMT/TLV + MPEG-TS)", sizeof(out->about.player));
        }
    }

    if (ui->screen == SCREEN_OTA && m && m->settings) {
        const AugmaSettingEntry *e = augma_settings_find(m->settings, "ota.apply");
        AugmaSettingValue value = {0};
        if (e && e->provider && e->provider->get && e->provider->get(e->provider->self, "ota.progress", &value)) {
            out->ota.state = value.action_state;
            out->ota.ready = value.i != 0;
            augma_strlcpy(out->ota.error_code, m->inline_status.code, sizeof(out->ota.error_code));
            augma_strlcpy(out->ota.message, value.text, sizeof(out->ota.message));
        }
    }

    if (ui->screen == SCREEN_SCAN_WIZARD) {
        char bands[6][16];
        char indiv_summary[48] = {0};
        size_t n_bands = scan_wiz_available_bands(ui, m, bands, 6, indiv_summary, sizeof(indiv_summary), NULL, 0);

        out->scan_wizard.active = true;
        out->scan_wizard.tab = ui->scan_wiz_tab;
        out->scan_wizard.scanning = ui->scan_wiz_scanning;
        out->scan_wizard.syncing = ui->scan_wiz_syncing;
        out->scan_wizard.completed = ui->scan_wiz_completed;
        out->scan_wizard.has_error = ui->scan_wiz_has_error;
        augma_strlcpy(out->scan_wizard.error_msg, ui->scan_wiz_error_msg,
                      sizeof(out->scan_wizard.error_msg));
        out->scan_wizard.can_scan = (n_bands > 0);
        if (ui->scan_wiz_n_tuners > 0) {
            size_t pos = 0;
            out->scan_wizard.tuner_summary[0] = '\0';
            for (size_t i = 0; i < ui->scan_wiz_n_tuners && i < 8; i++) {
                const AugmaTunerEntry *t = &ui->scan_wiz_tuners[i];
                if (!t->online || !t->enabled) continue;
                const char *friendly = t->model[0] ? t->model : t->name;
                int w = snprintf(out->scan_wizard.tuner_summary + pos,
                                 sizeof(out->scan_wizard.tuner_summary) - pos,
                                 "%s%s [%s]",
                                 pos > 0 ? "  •  " : "",
                                 friendly,
                                 t->types);
                if (w < 0 || (size_t)w >= sizeof(out->scan_wizard.tuner_summary) - pos) break;
                pos += (size_t)w;
            }
            if (pos == 0) {
                augma_strlcpy(out->scan_wizard.tuner_summary, _("ui.scan.no_tuner"),
                              sizeof(out->scan_wizard.tuner_summary));
            }
        } else {
            augma_strlcpy(out->scan_wizard.tuner_summary, ui->scan_wiz_tuner_summary,
                          sizeof(out->scan_wizard.tuner_summary));
        }
        augma_strlcpy(out->scan_wizard.band, ui->scan_wiz_band,
                      sizeof(out->scan_wizard.band));
        if (n_bands == 0 || !ui->scan_wiz_band[0]) {
            augma_strlcpy(out->scan_wizard.band_summary, _("ui.scan.no_tuner_summary"),
                          sizeof(out->scan_wizard.band_summary));
        } else if (strcmp(ui->scan_wiz_band, "ALL") == 0) {
            snprintf(out->scan_wizard.band_summary, sizeof(out->scan_wizard.band_summary),
                     _("ui.scan.all_bands"), indiv_summary[0] ? indiv_summary : "ALL");
        } else {
            augma_strlcpy(out->scan_wizard.band_summary, ui->scan_wiz_band,
                          sizeof(out->scan_wizard.band_summary));
        }
        out->scan_wizard.has_next_band = false;
        out->scan_wizard.next_band[0] = '\0';
        if (n_bands >= 2 && strcmp(ui->scan_wiz_band, "ALL") != 0) {
            for (size_t i = 0; i < n_bands; i++) {
                if (strcmp(bands[i], ui->scan_wiz_band) == 0 && i + 1 < n_bands) {
                    out->scan_wizard.has_next_band = true;
                    augma_strlcpy(out->scan_wizard.next_band, bands[i + 1],
                                  sizeof(out->scan_wizard.next_band));
                    break;
                }
            }
        }
        out->scan_wizard.progress_pct = ui->scan_wiz_pct;
        out->scan_wizard.eta_s = ui->scan_wiz_eta_s;
        out->scan_wizard.locked_count = ui->scan_wiz_locked;
        out->scan_wizard.added_count = ui->scan_wiz_added;
        augma_strlcpy(out->scan_wizard.current_ch, ui->scan_wiz_cur_ch,
                      sizeof(out->scan_wizard.current_ch));
        out->scan_wizard.nav_focused = (ui->scan_wiz_nav_focused || ui->scan_wiz_tab == 3);
        out->scan_wizard.focus_row = ui->scan_wiz_cursor;
        out->scan_wizard.action_open = ui->scan_wiz_action_open;
        out->scan_wizard.action_cursor = ui->scan_wiz_action_cursor;
        if (ui->scan_wiz_action_open) {
            scan_wiz_populate_actions(ui, m, out);
        }
        out->scan_wizard.scroll_offset = ui->scan_wiz_scroll;
        out->scan_wizard.ch_cursor = ui->scan_wiz_ch_cursor;
        out->scan_wizard.n_tuners = ui->scan_wiz_n_tuners;
        out->scan_wizard.tuner_cursor = ui->scan_wiz_tuner_cursor;
        for (size_t i = 0; i < ui->scan_wiz_n_tuners && i < 8; i++) {
            augma_strlcpy(out->scan_wizard.tuners[i].name, ui->scan_wiz_tuners[i].name,
                          sizeof(out->scan_wizard.tuners[i].name));
            augma_strlcpy(out->scan_wizard.tuners[i].model, ui->scan_wiz_tuners[i].model,
                          sizeof(out->scan_wizard.tuners[i].model));
            augma_strlcpy(out->scan_wizard.tuners[i].device, ui->scan_wiz_tuners[i].device,
                          sizeof(out->scan_wizard.tuners[i].device));
            augma_strlcpy(out->scan_wizard.tuners[i].types, ui->scan_wiz_tuners[i].types,
                          sizeof(out->scan_wizard.tuners[i].types));
            out->scan_wizard.tuners[i].adapter_idx = ui->scan_wiz_tuners[i].adapter_idx;
            out->scan_wizard.tuners[i].enabled = ui->scan_wiz_tuners[i].enabled;
            out->scan_wizard.tuners[i].online = ui->scan_wiz_tuners[i].online;
            out->scan_wizard.tuners[i].pinned = ui->scan_wiz_tuners[i].pinned;
        }

        if (scan_wiz_showing_raw_items(ui, m) && ui->scan_wiz_n_items > 0) {
            out->scan_wizard.total_items = ui->scan_wiz_n_items;
            size_t start = ui->scan_wiz_scroll < ui->scan_wiz_n_items ? ui->scan_wiz_scroll : 0;
            for (size_t i = start; i < ui->scan_wiz_n_items && out->scan_wizard.n_items < 12; i++) {
                size_t k = out->scan_wizard.n_items++;
                augma_strlcpy(out->scan_wizard.items[k].ch_label, ui->scan_wiz_items[i].ch_label,
                              sizeof(out->scan_wizard.items[k].ch_label));
                augma_strlcpy(out->scan_wizard.items[k].freq_label, ui->scan_wiz_items[i].freq_label,
                              sizeof(out->scan_wizard.items[k].freq_label));
                augma_strlcpy(out->scan_wizard.items[k].name, ui->scan_wiz_items[i].name,
                              sizeof(out->scan_wizard.items[k].name));
                augma_strlcpy(out->scan_wizard.items[k].status, ui->scan_wiz_items[i].status,
                              sizeof(out->scan_wizard.items[k].status));
                out->scan_wizard.items[k].is_new = ui->scan_wiz_items[i].is_new;
            }
        } else if (!ui->scan_wiz_scanning && !ui->scan_wiz_syncing && m && ui->scan_wiz_band[0]) {
            size_t total = 0;
            size_t svcs = augma_model_service_count(m);
            bool all_bands = (strcmp(ui->scan_wiz_band, "ALL") == 0);
            for (size_t i = 0; i < svcs; i++) {
                const AugmaService *s = augma_model_service_at(m, i);
                if (!s || (!all_bands && strcmp(s->type, ui->scan_wiz_band) != 0)) continue;
                if (total >= ui->scan_wiz_scroll && out->scan_wizard.n_items < 12) {
                    size_t k = out->scan_wizard.n_items++;
                    bool is_hid = augma_model_service_hidden(m, s->id);
                    out->scan_wizard.items[k].service_id = s->id;
                    out->scan_wizard.items[k].hidden = is_hid;
                    snprintf(out->scan_wizard.items[k].ch_label,
                             sizeof(out->scan_wizard.items[k].ch_label),
                             "%03u", (unsigned)s->number);
                    augma_strlcpy(out->scan_wizard.items[k].freq_label, s->channel,
                                  sizeof(out->scan_wizard.items[k].freq_label));
                    augma_strlcpy(out->scan_wizard.items[k].name, s->name,
                                  sizeof(out->scan_wizard.items[k].name));
                    augma_strlcpy(out->scan_wizard.items[k].status, is_hid ? _("ui.channel.hidden") : s->type,
                                  sizeof(out->scan_wizard.items[k].status));
                    out->scan_wizard.items[k].is_new = false;
                }
                total++;
            }
            out->scan_wizard.total_items = total;
        }

        /* Populate Step 3 HDMI/Display items from AUGMA_CAT_DISPLAY */
        out->scan_wizard.n_hdmi_items = 0;
        if (m && m->settings) {
            size_t nh = augma_settings_item_count(m->settings, AUGMA_CAT_DISPLAY);
            for (size_t i = 0; i < nh && out->scan_wizard.n_hdmi_items < 6; i++) {
                const AugmaSettingEntry *se = augma_settings_item_at(m->settings, AUGMA_CAT_DISPLAY, i);
                if (!se || !se->desc) continue;
                size_t k = out->scan_wizard.n_hdmi_items++;
                augma_strlcpy(out->scan_wizard.hdmi_items[k].id, se->desc->id,
                              sizeof(out->scan_wizard.hdmi_items[k].id));
                augma_strlcpy(out->scan_wizard.hdmi_items[k].label, _(se->desc->label),
                              sizeof(out->scan_wizard.hdmi_items[k].label));
                augma_strlcpy(out->scan_wizard.hdmi_items[k].hint, se->desc->hint[0] ? _(se->desc->hint) : "",
                              sizeof(out->scan_wizard.hdmi_items[k].hint));
                out->scan_wizard.hdmi_items[k].editable =
                    (se->desc->type == AUGMA_SET_TOGGLE || se->desc->type == AUGMA_SET_ENUM ||
                     se->desc->type == AUGMA_SET_ACTION);
                AugmaSettingValue sv = {0};
                if (se->provider && se->provider->get &&
                    se->provider->get(se->provider->self, se->desc->id, &sv)) {
                    if (se->desc->type == AUGMA_SET_TOGGLE) {
                        augma_strlcpy(out->scan_wizard.hdmi_items[k].value, sv.i ? _("ui.status.enabled_on") : _("ui.status.disabled_off"),
                                      sizeof(out->scan_wizard.hdmi_items[k].value));
                    } else if (se->desc->type == AUGMA_SET_ENUM && se->desc->options &&
                               sv.i >= 0 && (size_t)sv.i < se->desc->n_options) {
                        augma_strlcpy(out->scan_wizard.hdmi_items[k].value,
                                      se->desc->options[sv.i].label,
                                      sizeof(out->scan_wizard.hdmi_items[k].value));
                    } else if (se->desc->type == AUGMA_SET_RANGE) {
                        snprintf(out->scan_wizard.hdmi_items[k].value,
                                 sizeof(out->scan_wizard.hdmi_items[k].value), "%d", (int)sv.i);
                    } else if (sv.text[0]) {
                        augma_strlcpy(out->scan_wizard.hdmi_items[k].value, sv.text,
                                      sizeof(out->scan_wizard.hdmi_items[k].value));
                    } else {
                        augma_strlcpy(out->scan_wizard.hdmi_items[k].value, _("ui.action.run"),
                                      sizeof(out->scan_wizard.hdmi_items[k].value));
                    }
                }
            }
        }
        if (ui->scan_wiz_hdmi_cursor >= out->scan_wizard.n_hdmi_items) {
            out->scan_wizard.hdmi_cursor = 0;
        } else {
            out->scan_wizard.hdmi_cursor = ui->scan_wiz_hdmi_cursor;
        }

        /* Populate Step 4 Welcome summary */
        size_t en_cnt = 0, pin_cnt = 0;
        for (size_t i = 0; i < ui->scan_wiz_n_tuners; i++) {
            if (ui->scan_wiz_tuners[i].enabled) en_cnt++;
            if (ui->scan_wiz_tuners[i].pinned) pin_cnt++;
        }
        snprintf(out->scan_wizard.welcome_tuner, sizeof(out->scan_wizard.welcome_tuner),
                 _("ui.scan.tuner_count"),
                 ui->scan_wiz_n_tuners, en_cnt, pin_cnt);
        size_t c_gr = 0, c_bs = 0, c_cs = 0, c_4k = 0;
        if (m) {
            for (size_t i = 0; i < augma_model_service_count(m); i++) {
                const AugmaService *s = augma_model_service_at(m, i);
                if (!s) continue;
                if (strcmp(s->type, "GR") == 0) c_gr++;
                else if (strcmp(s->type, "BS") == 0) c_bs++;
                else if (strcmp(s->type, "CS") == 0) c_cs++;
                else if (strcmp(s->type, "BS4K") == 0) c_4k++;
            }
        }
        snprintf(out->scan_wizard.welcome_ch, sizeof(out->scan_wizard.welcome_ch),
                 "GR %zu ch  •  BS %zu ch  •  CS %zu ch  •  BS4K %zu ch",
                 c_gr, c_bs, c_cs, c_4k);
        if (out->scan_wizard.n_hdmi_items > 0) {
            snprintf(out->scan_wizard.welcome_hdmi, sizeof(out->scan_wizard.welcome_hdmi),
                     "%s: %s", out->scan_wizard.hdmi_items[0].label,
                     out->scan_wizard.hdmi_items[0].value);
        } else {
            augma_strlcpy(out->scan_wizard.welcome_hdmi, _("ui.hdmi.auto_config"),
                          sizeof(out->scan_wizard.welcome_hdmi));
        }
    }

    if (ui->screen == SCREEN_TUNER_CONFLICT) {
        out->conflict.active = true;
        out->conflict.target_service = ui->conflict_target_service;
        const AugmaService *tsvc = m ? augma_model_find_service(m, ui->conflict_target_service) : NULL;
        if (tsvc) populate_view_channel(&out->conflict.target, m, tsvc, wall_ms);
        if (ui->conflict_pf.n_holders > 0) {
            const AugmaTunerHolder *h = &ui->conflict_pf.holders[0];
            augma_strlcpy(out->conflict.holder_tuner, h->tuner_name, sizeof(out->conflict.holder_tuner));
            augma_strlcpy(out->conflict.holder_channel_type, h->channel_type, sizeof(out->conflict.holder_channel_type));
            augma_strlcpy(out->conflict.holder_service_text, h->service_text, sizeof(out->conflict.holder_service_text));
            augma_strlcpy(out->conflict.holder_agents, h->agents, sizeof(out->conflict.holder_agents));
            out->conflict.holder_max_priority = h->max_priority;
            out->conflict.holder_service = h->service;
            const AugmaService *hsvc = (m && h->service) ? augma_model_find_service(m, h->service) : NULL;
            if (hsvc) out->conflict.holder_logo = augma_model_service_logo(m, hsvc);
        }
        out->conflict.force_priority = ui->conflict_pf.force_priority;
        out->conflict.force_allowed = ui->conflict_pf.force_allowed;
        out->conflict.focus_row = ui->conflict_cursor;
    }

    out->alert.visible = ui->alert_visible;
    out->alert.is_error = ui->alert_is_error;
    out->alert.err = ui->alert_err;
    out->alert.deadline_ms = ui->alert_deadline_ms;

    out->volume.visible = ui->vol_visible;
    out->volume.level = ui->receiver_volume ? (ui->receiver_status & 127) : (m ? m->audio_volume : 100);
    out->volume.muted = ui->receiver_volume ? (ui->receiver_status & 128) != 0 : (m && m->audio_muted);
    out->volume.deadline_ms = ui->vol_deadline_ms;
}

void augma_ui_build_tools_view(const AugmaUi *ui, const AugmaModel *m, AugmaView *out) {
    AugmaUi snapshot = *ui;
    snapshot.screen = SCREEN_QUICK_TOOLS;
    snapshot.tools_cursor = 0;
    snapshot.tools_scroll = 0;
    augma_ui_build_view(&snapshot, m, 0, 0, out);
    out->transition_t = 1.0f;
}

void augma_ui_build_settings_view(const AugmaUi *ui, const AugmaModel *m, AugmaView *out) {
    AugmaUi snapshot = *ui;
    snapshot.screen = SCREEN_SETTINGS;
    snapshot.set_cat_idx = 0;
    snapshot.set_rail_focused = true;
    snapshot.set_sources_open = false;
    snapshot.set_local_editor = 0;
    snapshot.set_logout_focused = false;
    snapshot.set_row_cursor = 0;
    snapshot.set_row_scroll = 0;
    augma_ui_build_view(&snapshot, m, 0, 0, out);
    out->transition_t = 1.0f;
}
