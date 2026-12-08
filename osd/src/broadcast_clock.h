#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t packet[188], section[1024];
    size_t packet_len, section_len, section_target;
    int continuity;
} AugmaBroadcastClock;

/* Called on the stream thread. Apply the UTC sample in the owner, not here. */
typedef void (*AugmaBroadcastTimeCb)(void *ud, int64_t utc_seconds);
void augma_broadcast_clock_init(AugmaBroadcastClock *clock);
void augma_broadcast_clock_feed(AugmaBroadcastClock *clock, const uint8_t *data,
                                size_t len, int64_t monotonic_ms,
                                AugmaBroadcastTimeCb callback, void *ud);
