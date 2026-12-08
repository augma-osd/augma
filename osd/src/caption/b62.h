#pragma once
#include <stddef.h>
#include <stdint.h>
#include <aribcaption/b62_document.h>
#include <aribtlv/aribtlv.h>

typedef struct AugmaB62 AugmaB62;
typedef void (*AugmaB62DocumentCb)(void *userdata, const aribcc_b62_document_result_t *document);
/* language is a callback-lifetime ISO 639 string, or NULL when unspecified. */
typedef void (*AugmaB62TrackCb)(void *userdata, uint64_t id, const char *language, int removed);

/* All calls and the callback must be serialized with the caption renderer. */
AugmaB62 *augma_b62_new(AugmaB62DocumentCb callback, void *userdata);
void augma_b62_free(AugmaB62 *b62);
int augma_b62_push(AugmaB62 *b62, const uint8_t *data, size_t size);
int augma_b62_reset(AugmaB62 *b62);
void augma_b62_set_track_callback(AugmaB62 *b62, AugmaB62TrackCb callback);
/* Call outside a demux callback. Flush the renderer under the same lock when
   selection succeeds; then subsequent documents belong to the new track. */
int augma_b62_select_track(AugmaB62 *b62, uint64_t id);
void augma_b62_access_unit(AugmaB62 *b62, const aribtlv_access_unit *unit);
void augma_b62_track_event(AugmaB62 *b62, uint64_t id, const char *language, int removed);
