#pragma once
#include "core/host.h"
#include <augma/protocol/sideband.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/socket.h>

/* One stream socket per PLAY: closing it retires its partially read cue. */
typedef struct {
    AugmaSidebandHdr header;
    size_t used;
    unsigned char *payload;
} AugmaMediaReader;

static inline void augma_media_reader_reset(AugmaMediaReader *r) {
    free(r->payload);
    *r = (AugmaMediaReader){0};
}

/* Drain all available frames. False means EOF or a transport failure. */
static inline bool augma_media_reader_read(AugmaMediaReader *r, int fd, AugmaHost *host) {
    const size_t h = sizeof(r->header);
    for (;;) {
        bool reading_hdr = r->used < h;
        size_t off = reading_hdr ? r->used : r->used - h;
        size_t size = reading_hdr ? h : r->header.size;
        unsigned char *dst = reading_hdr ? (unsigned char *)&r->header : r->payload;
        ssize_t n = recv(fd, dst + off, size - off, MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
        if (n <= 0) return false;
        r->used += (size_t)n;
        if (off + (size_t)n != size) continue;
        if (reading_hdr && r->header.size) {
            r->payload = malloc(r->header.size);
            if (!r->payload) return false;
            continue;
        }
        if (host && host->media_event)
            host->media_event(host, r->header.type, r->payload, r->header.size);
        augma_media_reader_reset(r);
    }
}
