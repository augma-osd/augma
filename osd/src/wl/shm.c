#include "wl/shm.h"
#include "core/log.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int create_shm_fd(size_t size) {
    int fd = memfd_create("augma-osd-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void on_buffer_release(void *data, struct wl_buffer *wl_buffer) {
    (void)wl_buffer;
    AugmaShmBuffer *b = data;
    b->busy = false;
}

static const struct wl_buffer_listener BUFFER_LISTENER = {
    .release = on_buffer_release,
};

bool augma_shm_buffer_init(AugmaShmBuffer *b, struct wl_shm *shm, int w, int h) {
    memset(b, 0, sizeof(*b));
    if (!shm || w <= 0 || h <= 0) return false;

    int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, w);
    size_t size = (size_t)stride * (size_t)h;
    int fd = create_shm_fd(size);
    if (fd < 0) {
        AUGMA_ERR("wl-shm", "memfd_create/ftruncate failed: %s", strerror(errno));
        return false;
    }

    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        AUGMA_ERR("wl-shm", "mmap failed: %s", strerror(errno));
        close(fd);
        return false;
    }
    memset(data, 0, size);

    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    close(fd);
    if (!pool) {
        munmap(data, size);
        return false;
    }

    struct wl_buffer *wl_buf = wl_shm_pool_create_buffer(
        pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    if (!wl_buf) {
        munmap(data, size);
        return false;
    }

    b->wl_buf = wl_buf;
    b->data = data;
    b->size = size;
    b->width = w;
    b->height = h;
    b->stride = stride;
    b->busy = false;
    b->cairo_surf = cairo_image_surface_create_for_data(
        data, CAIRO_FORMAT_ARGB32, w, h, stride);
    b->pending = cairo_region_create();
    cairo_rectangle_int_t full = { 0, 0, w, h };
    cairo_region_union_rectangle(b->pending, &full);

    wl_buffer_add_listener(b->wl_buf, &BUFFER_LISTENER, b);
    return true;
}

void augma_shm_buffer_fini(AugmaShmBuffer *b) {
    if (!b) return;
    if (b->pending) cairo_region_destroy(b->pending);
    if (b->cairo_surf) cairo_surface_destroy(b->cairo_surf);
    if (b->wl_buf) wl_buffer_destroy(b->wl_buf);
    if (b->data && b->size) munmap(b->data, b->size);
    memset(b, 0, sizeof(*b));
}
