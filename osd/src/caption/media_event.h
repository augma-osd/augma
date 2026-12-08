#pragma once
#include "caption/session.h"
#include <augma/protocol/sideband.h>
#include <stdlib.h>
#include <string.h>

static inline void augma_caption_media_event(AugmaCaptionSession *caption, uint32_t type, const void *payload, size_t size) {
    if (!caption) return;
    if (type == AUGMA_SB_B24 && size >= sizeof(AugmaSbB24)) {
        AugmaSbB24 b24;
        memcpy(&b24, payload, sizeof(b24));
        augma_caption_session_b24(caption, (const uint8_t *)payload + sizeof(b24), size - sizeof(b24), b24.pts_ms);
        return;
    }
    if (type == AUGMA_SB_TS) {
        augma_caption_session_ts(caption, payload, size);
        return;
    }
    if ((type == AUGMA_SB_TLV_TRACK || type == AUGMA_SB_TLV_REMOVED) && size == sizeof(AugmaSbTrack)) {
        AugmaSbTrack t;
        memcpy(&t, payload, sizeof(t));
        t.language[sizeof(t.language) - 1] = '\0';
        augma_caption_session_tlv_track(caption, t.id, t.language, type == AUGMA_SB_TLV_REMOVED);
    } else if (type == AUGMA_SB_TLV_AU && size >= sizeof(AugmaSbAu)) {
        AugmaSbAu a;
        memcpy(&a, payload, sizeof(a));
        const uint8_t *p = payload;
        size_t off = sizeof(a);
        if (a.data_size > size - off || a.resource_count > (size - off - a.data_size) / sizeof(AugmaSbResource)) return;
        aribtlv_access_unit u = {0};
        u.track_id = a.id;
        u.codec = ARIBTLV_CODEC_TTML;
        u.data = p + off;
        u.size = a.data_size;
        off += a.data_size;
        u.pts.value = a.pts;
        u.pts.timescale = a.timescale;
        u.discontinuity = a.discontinuity;
        u.has_subtitle_timing_mode = a.has_timing;
        u.subtitle_timing_mode = a.timing;
        u.has_subtitle_operation_mode = a.has_operation;
        u.subtitle_operation_mode = a.operation;
        u.has_subtitle_reference_start_pts = a.has_reference;
        u.subtitle_reference_start_pts.value = a.reference_pts;
        u.subtitle_reference_start_pts.timescale = a.reference_timescale;
        aribtlv_subtitle_resource *r = calloc(a.resource_count, sizeof(*r));
        if (a.resource_count && !r) return;
        for (uint32_t i = 0; i < a.resource_count; i++) {
            AugmaSbResource v;
            if (size - off < sizeof(v)) { free(r); return; }
            memcpy(&v, p + off, sizeof(v));
            off += sizeof(v);
            if (v.size > size - off) { free(r); return; }
            r[i].subsample_number = v.number;
            r[i].data_type = v.type;
            r[i].size = v.size;
            r[i].data = p + off;
            off += v.size;
        }
        u.subtitle_resources = r;
        u.subtitle_resource_count = a.resource_count;
        augma_caption_session_tlv_au(caption, &u);
        free(r);
    }
}
