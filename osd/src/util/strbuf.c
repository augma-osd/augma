#include "util/strbuf.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void augma_sb_init(AugmaStrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void augma_sb_free(AugmaStrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static bool sb_reserve(AugmaStrBuf *sb, size_t extra) {
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return true;
    size_t ncap = sb->cap ? sb->cap * 2 : 256;
    while (ncap < need) ncap *= 2;
    char *p = realloc(sb->data, ncap);
    if (!p) return false;
    sb->data = p;
    sb->cap = ncap;
    return true;
}

void augma_sb_append(AugmaStrBuf *sb, const char *data, size_t n) {
    if (!data || n == 0) return;
    if (!sb_reserve(sb, n)) return;
    memcpy(sb->data + sb->len, data, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void augma_sb_append_str(AugmaStrBuf *sb, const char *s) {
    if (!s) return;
    augma_sb_append(sb, s, strlen(s));
}

void augma_sb_appendf(AugmaStrBuf *sb, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0 && sb_reserve(sb, (size_t)n)) {
        vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap2);
        sb->len += (size_t)n;
    }
    va_end(ap2);
}
