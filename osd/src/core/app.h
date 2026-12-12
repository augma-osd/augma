#pragma once
#include "backend/device/device.h"
#include "backend/player/router.h"
#include "backend/tv/tv.h"
#include "core/config.h"
#include "core/core_settings.h"
#include "core/host.h"
#include "core/loop.h"
#include "core/model.h"
#include "core/settings.h"
#include "core/ui.h"
#include "core/worker.h"
#include "input/keymap.h"
#include "theme/theme.h"
#include "util/logo_cache.h"

typedef struct AugmaApp AugmaApp;

typedef void (*AugmaViewDirtyCb)(void *ud);

AugmaApp *augma_app_new(const AugmaConfig *cfg, bool inline_worker);
void      augma_app_free(AugmaApp *app);

void      augma_app_set_dirty_cb(AugmaApp *app, AugmaViewDirtyCb cb, void *ud);
void      augma_app_set_renderer_info(AugmaApp *app, const char *info);
void      augma_app_start(AugmaApp *app);
void      augma_app_stop(AugmaApp *app);

void      augma_app_handle_action(AugmaApp *app, AugmaAction a, bool is_repeat);
bool      augma_app_handle_text_key(AugmaApp *app, uint32_t evdev_key, bool shift);
void      augma_app_build_view(AugmaApp *app, AugmaView *out);

AugmaLoop   *augma_app_loop(AugmaApp *app);
AugmaTheme  *augma_app_theme(AugmaApp *app);
AugmaKeymap *augma_app_keymap(AugmaApp *app);
AugmaUi     *augma_app_ui(AugmaApp *app);
AugmaModel  *augma_app_model(AugmaApp *app);
AugmaTvBackend *augma_app_tv(AugmaApp *app);
AugmaLogoCache *augma_app_logos(AugmaApp *app);
const AugmaConfig *augma_app_config(AugmaApp *app);
#ifdef AUGMA_HAVE_CAPTION
#include "plugin/overlay.h"
size_t augma_app_prepare_caption(AugmaApp *app, uint16_t service_id, AugmaStreamTap *taps, size_t capacity);
bool augma_app_caption_active(AugmaApp *app);
int64_t augma_app_caption_next_ms(AugmaApp *app);
void augma_app_caption_paint(AugmaApp *app, cairo_t *cr);
bool augma_app_caption_bounds(AugmaApp *app, AugmaRect *rect, uint64_t *session_id, uint64_t *revision);
#endif
