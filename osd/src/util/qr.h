#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUGMA_QR_MAX_SIZE 33 /* Version 4 (33x33, up to 78 bytes ECC-L) */

/* Encode a UTF-8/ASCII string into a square QR matrix (row-major, 1 = dark, 0 = light).
 * Returns true on success and sets *out_size (21, 25, 29, or 33). */
bool augma_qr_encode(const char *text, uint8_t modules[AUGMA_QR_MAX_SIZE * AUGMA_QR_MAX_SIZE], int *out_size);
