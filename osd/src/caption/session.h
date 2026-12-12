#pragma once
#include "caption/render.h"
#include <aribtlv/aribtlv.h>
#include "plugin/overlay.h"

typedef struct AugmaCaptionSession AugmaCaptionSession;
AugmaCaptionSession *augma_caption_session_new(void);
void augma_caption_session_free(AugmaCaptionSession *s);
const AugmaStreamTap *augma_caption_session_tap(AugmaCaptionSession *s);
void augma_caption_session_service(AugmaCaptionSession *s, uint16_t service_id);
void augma_caption_session_enable(AugmaCaptionSession *s, bool enabled);
bool augma_caption_session_paint(AugmaCaptionSession *s, cairo_t *cr, int64_t pts);
bool augma_caption_session_bounds(AugmaCaptionSession *s, int64_t pts, int *x, int *y, int *w, int *h,
                                  uint64_t *revision);
int64_t augma_caption_session_next_ms(AugmaCaptionSession *s, int64_t pts);
size_t augma_caption_session_tracks(AugmaCaptionSession *s, AugmaSettingOption *out, size_t capacity, int *selected);
bool augma_caption_session_select(AugmaCaptionSession *s, size_t index);
void augma_caption_session_prefer_language(AugmaCaptionSession *s, const char *language);
void augma_caption_session_tlv_track(AugmaCaptionSession *s, uint64_t id, const char *language, int removed);
void augma_caption_session_tlv_au(AugmaCaptionSession *s, const aribtlv_access_unit *unit);
void augma_caption_session_ts(AugmaCaptionSession *s, const uint8_t *data, size_t size);
void augma_caption_session_b24(AugmaCaptionSession *s, const uint8_t *data, size_t size, int64_t pts_ms);
