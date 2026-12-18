#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char name[64];
    char model[64];
    char device[48];
    char types[32];
    int adapter_idx;
    bool enabled;
    bool online;
    bool pinned;
} AugmaTunerEntry;

/*
 * Discovers local DVB/PX4/ISDB tuners and registers new devices. Generated DVB
 * entries with a pinned udev identity are migrated to stable frontend paths;
 * custom commands and the user's enabled state are preserved.
 */
int augma_tuner_hotplug_sync(const char *tv_endpoint,
                             char *added_summary,
                             size_t added_summary_cap);

/*
 * Lists all local tuners (from hardware and the local tuner override).
 */
size_t augma_tuner_list_entries(const char *tv_endpoint,
                                AugmaTunerEntry *out,
                                size_t max_out);

/*
 * Toggles disabled on a named tuner in the local override and restarts mirakc.
 */
bool augma_tuner_toggle_enabled(const char *tv_endpoint, const char *name);

/* Add or update a local tuner or channel override, then restart mirakc. */
bool augma_tuner_config_upsert(const char *kind, const char *name,
                               const char *value, const char *types,
                               char *error, size_t error_size);

/*
 * Toggles (pins or unpins + deletes & reloads udev rule) persistent udev
 * rule in /etc/udev/rules.d/99-augma-tuners.rules for the named tuner.
 */
bool augma_tuner_toggle_udev_pin(const char *tv_endpoint, const char *name);

/*
 * Formats a human-readable summary of all configured/detected local tuners.
 */
void augma_tuner_format_summary(const char *tv_endpoint,
                                char *out,
                                size_t out_cap);

typedef enum {
    AUGMA_SCAN_PHASE_IDLE = 0,
    AUGMA_SCAN_PHASE_STOPPING,
    AUGMA_SCAN_PHASE_SCANNING,
    AUGMA_SCAN_PHASE_APPLYING,
    AUGMA_SCAN_PHASE_STARTING,
    AUGMA_SCAN_PHASE_DONE,
    AUGMA_SCAN_PHASE_ERROR,
} AugmaScanPhase;

/*
 * Starts an asynchronous UHF ISDB-T (GR ch 13..52) scan on adapter_override
 * (or first available enabled GR DVB adapter if < 0), appends locked channels to
 * the local channel override, and restarts mirakc.
 */
bool augma_tuner_scan_gr_async(const char *tv_endpoint,
                               bool only_if_missing,
                               bool replace_existing,
                               int adapter_override);
bool augma_tuner_scan_sat_async(const char *tv_endpoint, const char *band);

/*
 * Unified multi-band asynchronous scan. `bands` may be "ALL", a single band
 * ("GR", "BS", "CS", "BS4K"), or a comma-separated list (e.g. "BS,CS,BS4K").
 * Only bands supported by online and enabled local tuners are scanned; when
 * both GR and satellite bands are requested on separate tuners, they run in
 * parallel and commit atomically before restarting mirakc.
 */
bool augma_tuner_scan_bands_async(const char *tv_endpoint,
                                  const char *bands,
                                  int gr_adapter_override);

/*
 * Returns the current scan phase and (when phase == AUGMA_SCAN_PHASE_ERROR)
 * copies a human-readable error description into out_error.
 */
AugmaScanPhase augma_tuner_scan_phase(char *out_error, size_t err_sz);

/*
 * Requests cancellation of an in-progress GR scan.
 */
void augma_tuner_scan_cancel(void);

/*
 * Queries live progress of the local GR scan.
 */
void augma_tuner_scan_status(bool *out_running,
                             char *out_cur_ch, size_t cur_ch_sz,
                             int *out_pct, int *out_eta_s,
                             int *out_locked_count,
                             char *out_found_list, size_t found_sz);

typedef struct {
    char ch_label[16];
    char freq_label[24];
    char name[64];
    char status[24];
    bool is_new;
} AugmaScanChannelEntry;

/*
 * Copies the discovered channel entries from the active/last scan.
 */
size_t augma_tuner_scan_get_items(AugmaScanChannelEntry *out, size_t max_out);

/*
 * Polls completion of an asynchronous GR scan. Returns true once when a scan
 * has finished, setting *out_added_channels (and *out_locked_channels if non-NULL).
 */
bool augma_tuner_scan_poll_result(int *out_added_channels, int *out_locked_channels);
