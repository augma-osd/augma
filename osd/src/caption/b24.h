#pragma once
#include <stddef.h>
#include <stdint.h>
#include <aribcaption/caption.h>

typedef struct AugmaB24 AugmaB24;
typedef void (*AugmaB24CaptionCb)(void *ud, const aribcc_caption_t *caption);
AugmaB24 *augma_b24_new(uint16_t service_id, AugmaB24CaptionCb cb, void *ud);
void augma_b24_free(AugmaB24 *b);
void augma_b24_reset(AugmaB24 *b, uint16_t service_id);
void augma_b24_feed(AugmaB24 *b, const uint8_t *data, size_t size);
void augma_b24_payload(AugmaB24 *b, const uint8_t *data, size_t size, int64_t pts_ms);
/* Language is 1 or 2. A zero code means no known ISO 639-2 language. */
uint32_t augma_b24_language_code(AugmaB24 *b, unsigned language);
void augma_b24_set_language(AugmaB24 *b, unsigned language);
