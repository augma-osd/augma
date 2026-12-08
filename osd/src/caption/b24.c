#include "caption/b24.h"
#include <aribcaption/context.h>
#include <aribcaption/decoder.h>
#include <stdlib.h>
#include <string.h>

struct AugmaB24 {
    aribcc_context_t *ctx;
    aribcc_decoder_t *decoder;
    AugmaB24CaptionCb cb;
    void *ud;
    uint16_t service, pmt, pid;
    uint8_t packet[188], section[2][4096], pes[65536];
    size_t packet_n, section_n[2], section_size[2], pes_n, pes_size;
    int continuity[3];
    bool pes_active;
};

static bool valid_crc(const uint8_t *p, size_t n) {
    uint32_t crc = 0xffffffff;
    while (n--) {
        crc ^= (uint32_t)*p++ << 24;
        for (int i = 0; i < 8; i++) crc = (crc << 1) ^ ((crc & 0x80000000) ? 0x04c11db7 : 0);
    }
    return crc == 0;
}

static void section(AugmaB24 *b, uint16_t pid, const uint8_t *s, size_t n) {
    if (n < 12 || !(s[5] & 1) || !valid_crc(s, n)) return;
    if (pid == 0 && n >= 12 && s[0] == 0) {
        for (size_t i = 8; i + 4 <= n - 4; i += 4)
            if (((s[i] << 8) | s[i+1]) == b->service)
                { uint16_t next = ((s[i+2] & 31) << 8) | s[i+3];
                  if (b->pmt != next) { b->pmt = next; b->pid = 0x1fff; b->section_n[1] = b->section_size[1] = 0; b->continuity[1] = b->continuity[2] = -1; b->pes_n = 0; b->pes_active = false; } }
    } else if (pid == b->pmt && n >= 16 && s[0] == 2) {
        size_t i = 12 + (((s[10] & 15) << 8) | s[11]);
        uint16_t best_pid = 0x1fff;
        int best_prio = 0;
        while (i + 5 <= n - 4) {
            size_t len = ((s[i+3] & 15) << 8) | s[i+4];
            if (i + 5 + len > n - 4) break;
            bool is_b24 = false;
            int tag = -1;
            for (size_t d = i + 5; d + 2 <= i + 5 + len;) {
                size_t dl = s[d+1];
                if (d + 2 + dl > i + 5 + len) break;
                if (s[i] == 6 && s[d] == 0xfd && dl >= 2 && s[d+2] == 0 && s[d+3] == 8)
                    is_b24 = true;
                else if (s[d] == 0x52 && dl >= 1)
                    tag = s[d+2];
                d += 2 + dl;
            }
            if (is_b24) {
                /* ARIB STD-B10/B24: 0x30 primary caption > 0x31..0x37 > untagged;
                 * reject superimpose (0x38..0x3f) and one-seg (0x87). */
                int prio = 0;
                if (tag == 0x30) prio = 3;
                else if (tag >= 0x31 && tag <= 0x37) prio = 2;
                else if (tag < 0 || tag == 0xff) prio = 1;
                if (prio > best_prio) {
                    best_prio = prio;
                    best_pid = ((s[i+1] & 31) << 8) | s[i+2];
                }
            }
            i += 5 + len;
        }
        if (best_pid != 0x1fff && best_pid != b->pid) {
            b->pid = best_pid;
            b->continuity[2] = -1;
            b->pes_n = b->pes_size = 0;
            b->pes_active = false;
        }
    }
}

static void sections(AugmaB24 *b, int index, uint16_t pid, const uint8_t *p, size_t n, bool may_start) {
    while (n) {
        size_t *used = &b->section_n[index], *total = &b->section_size[index];
        if (!*used && (!may_start || *p == 0xff)) return;
        b->section[index][(*used)++] = *p++; n--;
        if (*used == 3) {
            *total = 3 + (((b->section[index][1] & 15) << 8) | b->section[index][2]);
            if (*total < 12 || *total > sizeof(b->section[index])) { *used = *total = 0; return; }
        }
        if (*total && *used == *total) {
            section(b, pid, b->section[index], *used);
            *used = *total = 0;
            if (!may_start) return;
        }
    }
}

void augma_b24_payload(AugmaB24 *b, const uint8_t *data, size_t size, int64_t pts_ms) {
    aribcc_caption_t c = {0};
    if (aribcc_decoder_decode(b->decoder, data, size, pts_ms, &c) == ARIBCC_DECODE_STATUS_GOT_CAPTION) {
        b->cb(b->ud, &c); aribcc_caption_cleanup(&c);
    }
}

static void deliver(AugmaB24 *b) {
    uint8_t *p = b->pes; size_t n = b->pes_n;
    if (n < 14 || p[0] || p[1] || p[2] != 1 || !(p[7] & 0x80) || p[8] < 5) return;
    size_t off = 9 + p[8]; if (off >= n) return;
    uint64_t pts = ((uint64_t)(p[9] & 14) << 29) | ((uint64_t)p[10] << 22) |
                   ((uint64_t)(p[11] & 254) << 14) | ((uint64_t)p[12] << 7) | (p[13] >> 1);
    augma_b24_payload(b, p + off, n - off, pts / 90);
}

static void packet(AugmaB24 *b, const uint8_t *p) {
    if (p[0] != 0x47 || (p[1] & 0x80)) return;
    uint16_t pid = ((p[1] & 31) << 8) | p[2]; bool start = p[1] & 0x40;
    int afc = (p[3] >> 4) & 3; if (!(afc & 1)) return;
    size_t off = 4; if (afc & 2) off += 1 + p[4]; if (off >= 188) return;
    int idx = pid == 0 ? 0 : pid == b->pmt ? 1 : pid == b->pid ? 2 : -1;
    if (idx < 0 || pid == 0x1fff) return;
    int cc = p[3] & 15;
    if ((afc & 2) && p[4] && (p[5] & 0x80)) b->continuity[idx] = -1;
    if (b->continuity[idx] == cc) return;
    if (b->continuity[idx] >= 0 && cc != ((b->continuity[idx] + 1) & 15)) {
        if (idx == 2) { b->pes_n = 0; b->pes_active = false; }
        else b->section_n[idx] = b->section_size[idx] = 0;
    }
    b->continuity[idx] = cc;
    if (pid == b->pid && pid != 0x1fff) {
        if (start) { if (b->pes_active && !b->pes_size && b->pes_n) deliver(b); b->pes_n = b->pes_size = 0; b->pes_active = true; }
        if (!b->pes_active) return;
        while (off < 188) {
            if (b->pes_n == sizeof(b->pes)) { b->pes_active = false; return; }
            b->pes[b->pes_n++] = p[off++];
            if (b->pes_n == 6) { size_t len = (b->pes[4] << 8) | b->pes[5]; b->pes_size = len ? len + 6 : 0; if (b->pes_size > sizeof(b->pes)) { b->pes_active = false; return; } }
            if (b->pes_size && b->pes_n == b->pes_size) { deliver(b); b->pes_n = b->pes_size = 0; b->pes_active = false; return; }
        }
    } else if (pid == 0 || pid == b->pmt) {
        if (start) {
            size_t pointer = p[off++]; if (pointer > 188 - off) return;
            sections(b, idx, pid, p + off, pointer, false); off += pointer;
            b->section_n[idx] = b->section_size[idx] = 0;
        }
        sections(b, idx, pid, p + off, 188 - off, start);
    }
}

AugmaB24 *augma_b24_new(uint16_t service, AugmaB24CaptionCb cb, void *ud) {
    AugmaB24 *b = calloc(1, sizeof(*b)); if (!b) return NULL;
    b->ctx = aribcc_context_alloc(); b->decoder = aribcc_decoder_alloc(b->ctx);
    if (!aribcc_decoder_initialize(b->decoder, ARIBCC_ENCODING_SCHEME_ARIB_STD_B24_JIS, ARIBCC_CAPTIONTYPE_CAPTION, ARIBCC_PROFILE_A, ARIBCC_LANGUAGEID_FIRST)) { augma_b24_free(b); return NULL; }
    b->cb = cb; b->ud = ud; augma_b24_reset(b, service); return b;
}
void augma_b24_free(AugmaB24 *b) { if (b) { aribcc_decoder_free(b->decoder); aribcc_context_free(b->ctx); free(b); } }
void augma_b24_reset(AugmaB24 *b, uint16_t service) {
    b->service = service; b->pmt = b->pid = 0x1fff; b->packet_n = b->pes_n = b->pes_size = 0; b->pes_active = false; memset(b->section_n, 0, sizeof(b->section_n)); memset(b->section_size, 0, sizeof(b->section_size)); for (int i = 0; i < 3; i++) b->continuity[i] = -1; aribcc_decoder_flush(b->decoder);
}
void augma_b24_feed(AugmaB24 *b, const uint8_t *p, size_t n) {
    while (n--) { if (!b->packet_n && *p != 0x47) { p++; continue; } b->packet[b->packet_n++] = *p++; if (b->packet_n == 188) { packet(b, b->packet); b->packet_n = 0; } }
}
uint32_t augma_b24_language_code(AugmaB24 *b, unsigned language) {
    if (language < 1 || language > 2) return 0;
    return aribcc_decoder_query_iso6392_language_code(b->decoder, (aribcc_languageid_t)language);
}
void augma_b24_set_language(AugmaB24 *b, unsigned language) {
    if (language >= 1 && language <= 2)
        aribcc_decoder_switch_language(b->decoder, (aribcc_languageid_t)language);
}
