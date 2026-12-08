#include "util/qr.h"
#include <string.h>

/* Minimal QR Code encoder (Versions 1-4, Byte mode, ECC Level L, Mask 0).
 * Supports up to 78 bytes, zero external dependencies. */

typedef struct {
    int version;
    int size;
    int data_codewords;
    int ecc_codewords;
} QrSpec;

static const QrSpec QR_SPECS[] = {
    { 1, 21, 19,  7 },
    { 2, 25, 34, 10 },
    { 3, 29, 55, 15 },
    { 4, 33, 80, 20 },
};

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1) r ^= a;
        uint8_t hi = a & 0x80;
        a <<= 1;
        if (hi) a ^= 0x1d;
        b >>= 1;
    }
    return r;
}

static void rs_compute_ecc(const uint8_t *data, int data_len, int ecc_len, uint8_t *ecc_out) {
    uint8_t gen[32] = {0};
    gen[ecc_len - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ecc_len; i++) {
        for (int j = 0; j < ecc_len; j++) {
            gen[j] = gf_mul(gen[j], root);
            if (j + 1 < ecc_len) gen[j] ^= gen[j + 1];
        }
        root = gf_mul(root, 0x02);
    }
    memset(ecc_out, 0, (size_t)ecc_len);
    for (int i = 0; i < data_len; i++) {
        uint8_t factor = data[i] ^ ecc_out[0];
        memmove(ecc_out, ecc_out + 1, (size_t)(ecc_len - 1));
        ecc_out[ecc_len - 1] = 0;
        for (int j = 0; j < ecc_len; j++) {
            ecc_out[j] ^= gf_mul(gen[j], factor);
        }
    }
}

static void set_mod(uint8_t *m, uint8_t *fn, int sz, int r, int c, int dark) {
    if (r < 0 || r >= sz || c < 0 || c >= sz) return;
    m[r * sz + c] = dark ? 1 : 0;
    fn[r * sz + c] = 1;
}

static void draw_finder(uint8_t *m, uint8_t *fn, int sz, int r0, int c0) {
    for (int dr = -1; dr <= 7; dr++) {
        for (int dc = -1; dc <= 7; dc++) {
            int r = r0 + dr, c = c0 + dc;
            if (r < 0 || r >= sz || c < 0 || c >= sz) continue;
            bool dark = (dr >= 0 && dr <= 6 && dc >= 0 && dc <= 6) &&
                        (dr == 0 || dr == 6 || dc == 0 || dc == 6 ||
                         (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4));
            set_mod(m, fn, sz, r, c, dark ? 1 : 0);
        }
    }
}

static void draw_align(uint8_t *m, uint8_t *fn, int sz, int r0, int c0) {
    for (int dr = -2; dr <= 2; dr++) {
        for (int dc = -2; dc <= 2; dc++) {
            int ad = (dr < 0 ? -dr : dr);
            int bd = (dc < 0 ? -dc : dc);
            int dist = ad > bd ? ad : bd;
            set_mod(m, fn, sz, r0 + dr, c0 + dc, dist != 1);
        }
    }
}

bool augma_qr_encode(const char *text, uint8_t modules[AUGMA_QR_MAX_SIZE * AUGMA_QR_MAX_SIZE], int *out_size) {
    if (!text || !modules || !out_size) return false;
    size_t len = strlen(text);
    const QrSpec *spec = NULL;
    for (size_t i = 0; i < sizeof(QR_SPECS) / sizeof(QR_SPECS[0]); i++) {
        if ((int)len + 2 <= QR_SPECS[i].data_codewords) {
            spec = &QR_SPECS[i];
            break;
        }
    }
    if (!spec) return false;

    int sz = spec->size;
    uint8_t cw[100] = {0};
    int bit_pos = 0;
    #define PUSH_BITS(val, nbits) do { \
        for (int _b = (nbits) - 1; _b >= 0; _b--) { \
            if (((val) >> _b) & 1) cw[bit_pos >> 3] |= (uint8_t)(1u << (7 - (bit_pos & 7))); \
            bit_pos++; \
        } \
    } while (0)

    PUSH_BITS(0x4, 4); /* Byte mode */
    PUSH_BITS((int)len, 8);
    for (size_t i = 0; i < len; i++) PUSH_BITS((uint8_t)text[i], 8);
    int cap_bits = spec->data_codewords * 8;
    int term = cap_bits - bit_pos;
    if (term > 4) term = 4;
    PUSH_BITS(0, term);
    while (bit_pos & 7) PUSH_BITS(0, 1);
    int pad_idx = 0;
    while (bit_pos < cap_bits) {
        PUSH_BITS((pad_idx++ & 1) ? 0x11 : 0xEC, 8);
    }
    #undef PUSH_BITS

    rs_compute_ecc(cw, spec->data_codewords, spec->ecc_codewords, cw + spec->data_codewords);
    int total_cw = spec->data_codewords + spec->ecc_codewords;

    uint8_t fn[AUGMA_QR_MAX_SIZE * AUGMA_QR_MAX_SIZE] = {0};
    memset(modules, 0, (size_t)(sz * sz));

    draw_finder(modules, fn, sz, 0, 0);
    draw_finder(modules, fn, sz, 0, sz - 7);
    draw_finder(modules, fn, sz, sz - 7, 0);

    for (int i = 8; i < sz - 8; i++) {
        set_mod(modules, fn, sz, 6, i, (i & 1) == 0);
        set_mod(modules, fn, sz, i, 6, (i & 1) == 0);
    }
    if (spec->version >= 2) {
        int pos = sz - 7;
        draw_align(modules, fn, sz, pos, pos);
    }
    set_mod(modules, fn, sz, sz - 8, 8, 1); /* Dark module */

    /* Reserve format info cells */
    for (int i = 0; i < 9; i++) {
        if (i != 6) { fn[8 * sz + i] = 1; fn[i * sz + 8] = 1; }
    }
    for (int i = 0; i < 8; i++) {
        fn[8 * sz + (sz - 1 - i)] = 1;
        if (i < 7) fn[(sz - 1 - i) * sz + 8] = 1;
    }

    /* Place data + ECC bits with Mask 0: (r + c) % 2 == 0 */
    int bidx = 0;
    int total_bits = total_cw * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; vert++) {
            for (int j = 0; j < 2; j++) {
                int c = right - j;
                int upward = ((right + 1) & 2) == 0;
                int r = upward ? (sz - 1 - vert) : vert;
                if (fn[r * sz + c]) continue;
                int dark = 0;
                if (bidx < total_bits) {
                    dark = (cw[bidx >> 3] >> (7 - (bidx & 7))) & 1;
                    bidx++;
                }
                if (((r + c) & 1) == 0) dark ^= 1;
                modules[r * sz + c] = (uint8_t)dark;
            }
        }
    }

    /* Format info for ECC-L (01) + Mask 0 (000) -> 0x77C4 (15 bits) */
    const uint16_t fmt = 0x77C4u;
    for (int i = 0; i < 15; i++) {
        int bit = (fmt >> i) & 1;
        if (i < 6) modules[8 * sz + i] = (uint8_t)bit;
        else if (i < 8) modules[8 * sz + i + 1] = (uint8_t)bit;
        else modules[8 * sz + (sz - 15 + i)] = (uint8_t)bit;

        if (i < 8) modules[(sz - 1 - i) * sz + 8] = (uint8_t)bit;
        else if (i < 9) modules[7 * sz + 8] = (uint8_t)bit;
        else modules[(14 - i) * sz + 8] = (uint8_t)bit;
    }

    *out_size = sz;
    return true;
}
