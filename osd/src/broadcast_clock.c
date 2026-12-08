#include "broadcast_clock.h"
#include <string.h>

void augma_broadcast_clock_init(AugmaBroadcastClock *c) {
    memset(c, 0, sizeof(*c));
    c->continuity = -1;
}

static uint32_t crc32_mpeg(const uint8_t *p, size_t n) {
    uint32_t crc = 0xffffffff;
    while (n--) {
        crc ^= (uint32_t)*p++ << 24;
        for (int i = 0; i < 8; i++)
            crc = (crc << 1) ^ ((crc & 0x80000000) ? 0x04c11db7 : 0);
    }
    return crc;
}

static int bcd(uint8_t v) {
    return (v >> 4) <= 9 && (v & 15) <= 9 ? (v >> 4) * 10 + (v & 15) : -1;
}

static void section(AugmaBroadcastClock *c, int64_t now, AugmaBroadcastTimeCb cb, void *ud) {
    (void)now;
    const uint8_t *s = c->section;
    if ((s[0] != 0x70 && s[0] != 0x73) || c->section_target < 8) return;
    if (s[0] == 0x70 && c->section_target != 8) return;
    if (s[0] == 0x73 && (c->section_target < 14 || crc32_mpeg(s, c->section_target))) return;
    int h = bcd(s[5]), m = bcd(s[6]), sec = bcd(s[7]);
    if (h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59) return;
    int mjd = (s[3] << 8) | s[4];
    /* ARIB broadcast TDT/TOT carries Japan standard time. */
    int64_t t = ((int64_t)mjd - 40587) * 86400 + h * 3600 + m * 60 + sec - 9 * 3600;
    cb(ud, t);
}

static void bytes(AugmaBroadcastClock *c, const uint8_t *p, size_t n, int64_t now, AugmaBroadcastTimeCb cb, void *ud) {
    while (n) {
        if (!c->section_len && *p == 0xff) return;
        size_t target = c->section_target ? c->section_target : 3;
        size_t count = target - c->section_len;
        if (count > n) count = n;
        memcpy(c->section + c->section_len, p, count);
        c->section_len += count; p += count; n -= count;
        if (c->section_len == 3 && !c->section_target) {
            c->section_target = 3 + (((c->section[1] & 15) << 8) | c->section[2]);
            if (c->section_target < 8 || c->section_target > sizeof(c->section)) {
                c->section_len = c->section_target = 0;
                return;
            }
        }
        if (c->section_target && c->section_len == c->section_target) {
            section(c, now, cb, ud);
            c->section_len = c->section_target = 0;
        }
    }
}

static void packet(AugmaBroadcastClock *c, int64_t now, AugmaBroadcastTimeCb cb, void *ud) {
    uint8_t *p = c->packet;
    if ((p[1] & 0x80) || (((p[1] & 31) << 8) | p[2]) != 0x14) return;
    int afc = (p[3] >> 4) & 3, cc = p[3] & 15;
    if (!(afc & 1)) return;
    size_t pos = 4;
    if (afc & 2) { pos += 1 + p[4]; if (pos >= 188) return; }
    if (c->continuity >= 0 && cc != ((c->continuity + 1) & 15)) c->section_len = c->section_target = 0;
    c->continuity = cc;
    if (p[1] & 0x40) {
        size_t pointer = p[pos++];
        if (pointer > 188 - pos) return;
        if (c->section_len) bytes(c, p + pos, pointer, now, cb, ud);
        pos += pointer;
        c->section_len = c->section_target = 0;
    } else if (!c->section_len) return;
    bytes(c, p + pos, 188 - pos, now, cb, ud);
}

void augma_broadcast_clock_feed(AugmaBroadcastClock *c, const uint8_t *p, size_t n,
                                int64_t now, AugmaBroadcastTimeCb cb, void *ud) {
    while (n--) {
        uint8_t b = *p++;
        if (!c->packet_len && b != 0x47) continue;
        c->packet[c->packet_len++] = b;
        if (c->packet_len == 188) { packet(c, now, cb, ud); c->packet_len = 0; }
    }
}
