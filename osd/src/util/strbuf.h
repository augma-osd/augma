#pragma once
#include <stddef.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} AugmaStrBuf;

void augma_sb_init(AugmaStrBuf *sb);
void augma_sb_free(AugmaStrBuf *sb);
void augma_sb_append(AugmaStrBuf *sb, const char *data, size_t n);
void augma_sb_append_str(AugmaStrBuf *sb, const char *s);
void augma_sb_appendf(AugmaStrBuf *sb, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
