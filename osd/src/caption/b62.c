#include "caption/b62.h"
#include <aribcaption/context.h>
#include <aribtlv/aribtlv.h>
#include <stdlib.h>

struct AugmaB62 {
    aribcc_context_t *context;
    aribcc_b62_decoder_t *decoder;
    aribtlv_demuxer *demuxer;
    AugmaB62DocumentCb callback;
    AugmaB62TrackCb track_callback;
    void *userdata;
};

static void track_added(void *userdata, const aribtlv_track_info *track) {
    AugmaB62 *b = userdata;
    if (track->kind == ARIBTLV_TRACK_SUBTITLE && b->track_callback)
        b->track_callback(b->userdata, track->track_id, track->language, 0);
}

static void track_removed(void *userdata, const aribtlv_track_info *track) {
    AugmaB62 *b = userdata;
    if (track->kind == ARIBTLV_TRACK_SUBTITLE && b->track_callback)
        b->track_callback(b->userdata, track->track_id, track->language, 1);
}

static int64_t milliseconds(aribtlv_timestamp ts) {
    return (ts.value / ts.timescale) * 1000 +
           (ts.value % ts.timescale) * 1000 / ts.timescale;
}

static const char *mime_type(uint8_t type) {
    switch (type) {
    case 1: return "image/png";
    case 2: case 6: return "image/svg+xml";
    case 3: return "audio/aiff";
    case 4: return "audio/mpeg";
    case 5: return "audio/mp4";
    case 7: return "font/woff";
    default: return NULL;
    }
}

static void access_unit(void *userdata, const aribtlv_access_unit *unit) {
    AugmaB62 *b = userdata;
    if (unit->codec != ARIBTLV_CODEC_TTML || !unit->pts.timescale) return;
    aribcc_b62_resource_t *resources = calloc(unit->subtitle_resource_count, sizeof(*resources));
    if (unit->subtitle_resource_count && !resources) return;
    for (size_t i = 0; i < unit->subtitle_resource_count; i++) {
        const aribtlv_subtitle_resource *r = &unit->subtitle_resources[i];
        resources[i] = (aribcc_b62_resource_t){r->subsample_number, r->data, r->size, mime_type(r->data_type)};
    }
    aribcc_b62_decode_options_t opts;
    aribcc_b62_decode_options_init(&opts);
    opts.document_pts = milliseconds(unit->pts);
    opts.discontinuity = unit->discontinuity;
    if (unit->has_subtitle_operation_mode) {
        switch (unit->subtitle_operation_mode) {
        case 0: opts.operation_mode = ARIBCC_B62_OPERATION_MODE_LIVE; break;
        case 2: opts.operation_mode = ARIBCC_B62_OPERATION_MODE_PROGRAM; break;
        default: opts.operation_mode = ARIBCC_B62_OPERATION_MODE_SEGMENT; break;
        }
    }
    switch (unit->has_subtitle_timing_mode ? unit->subtitle_timing_mode : 0) {
    case 2:
        if (unit->has_subtitle_reference_start_pts && unit->subtitle_reference_start_pts.timescale)
            opts.time_base_pts = milliseconds(unit->subtitle_reference_start_pts);
        else opts.align_earliest_to_document_pts = true;
        break;
    case 3: opts.time_base_pts = opts.document_pts; break;
    case 8: case 15: opts.ignore_document_timing = true; break;
    default: opts.align_earliest_to_document_pts = true; break;
    }
    aribcc_b62_resource_context_t ctx;
    aribcc_b62_resource_context_init(&ctx);
    ctx.scope_id = unit->track_id;
    ctx.resources = resources;
    ctx.resource_count = unit->subtitle_resource_count;
    aribcc_b62_document_result_t result = {0};
    if (aribcc_b62_decoder_decode_document_with_resources(b->decoder, unit->data, unit->size,
                                                          &opts, &ctx, &result) == ARIBCC_B62_DECODE_STATUS_GOT_CAPTION) {
        b->callback(b->userdata, &result);
        aribcc_b62_document_result_cleanup(&result);
    }
    free(resources);
}

void augma_b62_access_unit(AugmaB62 *b, const aribtlv_access_unit *unit) {
    access_unit(b, unit);
}
void augma_b62_track_event(AugmaB62 *b, uint64_t id, const char *language, int removed) {
    if (b->track_callback) b->track_callback(b->userdata, id, language, removed);
}

AugmaB62 *augma_b62_new(AugmaB62DocumentCb callback, void *userdata) {
    AugmaB62 *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->callback = callback;
    b->userdata = userdata;
    b->context = aribcc_context_alloc();
    if (!b->context) goto fail;
    b->decoder = aribcc_b62_decoder_alloc(b->context);
    if (!b->decoder) goto fail;
    aribtlv_callbacks callbacks;
    aribtlv_callbacks_init(&callbacks);
    callbacks.on_access_unit = access_unit;
    callbacks.on_track = track_added;
    callbacks.on_track_removed = track_removed;
    aribtlv_config config;
    aribtlv_config_init(&config);
    config.collect_application_resources = 0;
    b->demuxer = aribtlv_demuxer_create(&config, &callbacks, b);
    if (!b->demuxer) goto fail;
    return b;
fail:
    augma_b62_free(b);
    return NULL;
}

void augma_b62_free(AugmaB62 *b) {
    if (!b) return;
    if (b->demuxer) aribtlv_demuxer_destroy(b->demuxer);
    if (b->decoder) aribcc_b62_decoder_free(b->decoder);
    if (b->context) aribcc_context_free(b->context);
    free(b);
}

int augma_b62_push(AugmaB62 *b, const uint8_t *data, size_t size) {
    return aribtlv_demuxer_push(b->demuxer, data, size);
}

int augma_b62_reset(AugmaB62 *b) {
    aribcc_b62_decoder_reset(b->decoder);
    return aribtlv_demuxer_reset(b->demuxer);
}

void augma_b62_set_track_callback(AugmaB62 *b, AugmaB62TrackCb callback) {
    b->track_callback = callback;
}

int augma_b62_select_track(AugmaB62 *b, uint64_t id) {
    int result = aribtlv_demuxer_select_track(b->demuxer, ARIBTLV_TRACK_SUBTITLE, id);
    if (result == ARIBTLV_OK) aribcc_b62_decoder_reset(b->decoder);
    return result;
}
