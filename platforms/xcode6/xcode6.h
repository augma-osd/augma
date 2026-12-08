#pragma once
#include <stddef.h>

typedef struct {
    char hdr[24];
    char bpc[16];
} Xcode6Prefs;

void xcode6_state_init(const char *state_dir);
void xcode6_state_get(Xcode6Prefs *out);
void xcode6_state_set_hdr(const char *hdr);
void xcode6_state_set_bpc(const char *bpc);
