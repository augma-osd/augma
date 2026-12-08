#pragma once
#include <cairo.h>
#include <stdbool.h>
#include <stddef.h>
#include <wayland-client.h>

typedef struct {
    struct wl_buffer *wl_buf;
    void *data;
    size_t size;
    int width;
    int height;
    int stride;
    bool busy;
    cairo_surface_t *cairo_surf;
    cairo_region_t *pending;
} AugmaShmBuffer;

bool augma_shm_buffer_init(AugmaShmBuffer *b, struct wl_shm *shm, int w, int h);
void augma_shm_buffer_fini(AugmaShmBuffer *b);
