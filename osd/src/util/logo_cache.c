#include "util/logo_cache.h"
#include "core/log.h"
#ifdef AUGMA_HAVE_CURL
#include "util/http.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_LOGOS 256

typedef enum {
    LOGO_EMPTY = 0,
    LOGO_LOADING,
    LOGO_READY,
    LOGO_FAILED,
} LogoState;

typedef struct {
    uint64_t service_id;
    LogoState state;
    cairo_surface_t *surf;
    bool has_logo;
} LogoEntry;

struct AugmaLogoCache {
    AugmaHost *host;
    char cache_dir[320];
    bool destroyed;
    int retry_timer;
    LogoEntry entries[MAX_LOGOS];
    size_t n_entries;
    unsigned generation;
};

static void logo_retry_ready(void *ud) {
    AugmaLogoCache *c = ud;
    c->retry_timer = 0;
    bool changed = false;
    for (size_t i = 0; i < c->n_entries; i++) {
        if (c->entries[i].state == LOGO_FAILED) {
            c->entries[i].state = LOGO_EMPTY;
            changed = true;
        }
    }
    if (changed && c->host && c->host->emit)
        c->host->emit(c->host, AUGMA_EV_STATUS_CHANGED, NULL);
}

static void logo_failed(AugmaLogoCache *c, LogoEntry *e) {
    e->state = LOGO_FAILED;
    if (!c->retry_timer && c->host && c->host->loop)
        c->retry_timer = augma_loop_add_timer(c->host->loop, 30000, false, logo_retry_ready, c);
}

static void mkdir_p(const char *dir) {
    if (!dir || !dir[0]) return;
    char tmp[384];
    augma_strlcpy(tmp, dir, sizeof(tmp));
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static LogoEntry *find_or_alloc(AugmaLogoCache *c, uint64_t sid) {
    for (size_t i = 0; i < c->n_entries; i++) {
        if (c->entries[i].service_id == sid) return &c->entries[i];
    }
    if (c->n_entries >= MAX_LOGOS) return NULL;
    LogoEntry *e = &c->entries[c->n_entries++];
    memset(e, 0, sizeof(*e));
    e->service_id = sid;
    return e;
}

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;
} PngMemReader;

static cairo_status_t png_read_mem(void *closure, unsigned char *out, unsigned int length) {
    PngMemReader *r = closure;
    if (r->pos + length > r->len) return CAIRO_STATUS_READ_ERROR;
    memcpy(out, r->data + r->pos, length);
    r->pos += length;
    return CAIRO_STATUS_SUCCESS;
}

static cairo_surface_t *decode_png_bytes(const uint8_t *buf, size_t len) {
    if (!buf || len < 16) return NULL;
    PngMemReader r = { .data = buf, .len = len, .pos = 0 };
    cairo_surface_t *s = cairo_image_surface_create_from_png_stream(png_read_mem, &r);
    if (!s || cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        if (s) cairo_surface_destroy(s);
        return NULL;
    }
    return s;
}

static cairo_surface_t *load_from_disk(const char *path) {
    if (!path || !path[0]) return NULL;
    cairo_surface_t *s = cairo_image_surface_create_from_png(path);
    if (!s || cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        if (s) cairo_surface_destroy(s);
        return NULL;
    }
    return s;
}

static void save_to_disk(const char *dir, const char *path, const void *buf, size_t len) {
    if (!dir || !dir[0] || !path || !path[0] || !buf || len == 0) return;
    mkdir_p(dir);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(buf, 1, len, f);
    fclose(f);
}

typedef struct {
    AugmaLogoCache *cache;
    uint64_t service_id;
    char url[384];
    char disk_path[384];
    uint8_t *png_bytes;
    size_t png_len;
    bool from_disk;
    unsigned generation;
} LogoJob;

static void logo_job_run(void *arg) {
    LogoJob *j = arg;
    /* Try disk cache first */
    if (j->disk_path[0]) {
        FILE *f = fopen(j->disk_path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz > 16 && sz < 512 * 1024) {
                j->png_bytes = malloc((size_t)sz);
                if (j->png_bytes && fread(j->png_bytes, 1, (size_t)sz, f) == (size_t)sz) {
                    j->png_len = (size_t)sz;
                    j->from_disk = true;
                } else {
                    free(j->png_bytes);
                    j->png_bytes = NULL;
                }
            }
            fclose(f);
        }
    }

#ifdef AUGMA_HAVE_CURL
    if (!j->png_bytes && j->url[0]) {
        AugmaHttpResp resp;
        if (augma_http_request("GET", j->url, NULL, 0, 3000, &resp)) {
            if (resp.http_status == 200 && resp.body && resp.body_len > 16) {
                j->png_bytes = (uint8_t *)resp.body;
                j->png_len = resp.body_len;
                resp.body = NULL;
                save_to_disk(j->cache->cache_dir, j->disk_path, j->png_bytes, j->png_len);
            }
        }
        augma_http_resp_free(&resp);
    }
#endif
}

static void logo_job_done(void *arg) {
    LogoJob *j = arg;
    AugmaLogoCache *c = j->cache;
    if (!c->destroyed && j->generation == c->generation) {
        LogoEntry *e = find_or_alloc(c, j->service_id);
        if (e) {
            if (j->png_bytes && j->png_len > 16) {
                cairo_surface_t *s = decode_png_bytes(j->png_bytes, j->png_len);
                if (s) {
                    if (e->surf) cairo_surface_destroy(e->surf);
                    e->surf = s;
                    e->state = LOGO_READY;
                    if (c->host && c->host->emit) {
                        c->host->emit(c->host, AUGMA_EV_STATUS_CHANGED, NULL);
                    }
                } else {
                    logo_failed(c, e);
                }
            } else {
                logo_failed(c, e);
            }
        }
    }
    free(j->png_bytes);
    free(j);
}

void augma_logo_cache_clear(AugmaLogoCache *c) {
    if (!c) return;
    c->generation++;
    for (size_t i = 0; i < c->n_entries; i++)
        if (c->entries[i].surf) cairo_surface_destroy(c->entries[i].surf);
    memset(c->entries, 0, sizeof(c->entries));
    c->n_entries = 0;
}

AugmaLogoCache *augma_logo_cache_new(AugmaHost *host, const char *state_dir) {
    AugmaLogoCache *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->host = host;
    if (state_dir && state_dir[0]) {
        snprintf(c->cache_dir, sizeof(c->cache_dir), "%s/logos", state_dir);
    }
    return c;
}

void augma_logo_cache_free(AugmaLogoCache *c) {
    if (!c) return;
    c->destroyed = true;
    if (c->retry_timer && c->host && c->host->loop)
        augma_loop_cancel_timer(c->host->loop, c->retry_timer);
    for (size_t i = 0; i < c->n_entries; i++) {
        if (c->entries[i].surf) cairo_surface_destroy(c->entries[i].surf);
    }
    free(c);
}

cairo_surface_t *augma_logo_cache_get(AugmaLogoCache *c, AugmaTvBackend *tv, const AugmaService *s) {
    if (!c || !s || !s->id) return NULL;
    LogoEntry *e = find_or_alloc(c, s->id);
    if (!e) return NULL;
    if (e->state == LOGO_FAILED && s->has_logo && !e->has_logo) e->state = LOGO_EMPTY;
    e->has_logo = s->has_logo;
    if (e->state == LOGO_READY) return e->surf;
    if (e->state == LOGO_LOADING || e->state == LOGO_FAILED) return NULL;

    char url[384] = {0};
    if (!tv || !tv->ops->logo_url || !tv->ops->logo_url(tv, s, url, sizeof(url))) {
        logo_failed(c, e);
        return NULL;
    }

    if (!c->host || !c->host->worker) return NULL;
    e->state = LOGO_LOADING;
    LogoJob *j = calloc(1, sizeof(*j));
    if (!j) { logo_failed(c, e); return NULL; }
    j->cache = c;
    j->generation = c->generation;
    j->service_id = s->id;
    augma_strlcpy(j->url, url, sizeof(j->url));
    if (c->cache_dir[0]) {
        unsigned hash = 2166136261u;
        for (const unsigned char *p = (const unsigned char *)url; *p; p++) hash = (hash ^ *p) * 16777619u;
        snprintf(j->disk_path, sizeof(j->disk_path), "%s/%08x-%llu.png",
                 c->cache_dir, hash, (unsigned long long)s->id);
    }
    augma_worker_submit(c->host->worker, logo_job_run, logo_job_done, j);
    return NULL;
}

cairo_surface_t *augma_logo_cache_fetch_sync(AugmaLogoCache *c, AugmaTvBackend *tv, const AugmaService *s) {
    if (!c || !s || !s->id) return NULL;
    LogoEntry *e = find_or_alloc(c, s->id);
    if (!e) return NULL;
    if (e->state == LOGO_READY) return e->surf;
    if (e->state == LOGO_FAILED) return NULL;

    char disk_path[384] = {0};
    if (c->cache_dir[0]) {
        snprintf(disk_path, sizeof(disk_path), "%s/%llu.png",
                 c->cache_dir, (unsigned long long)s->id);
        cairo_surface_t *ds = load_from_disk(disk_path);
        if (ds) {
            e->surf = ds;
            e->state = LOGO_READY;
            return ds;
        }
    }

    char url[384] = {0};
    if (!tv || !tv->ops->logo_url || !tv->ops->logo_url(tv, s, url, sizeof(url))) {
        e->state = LOGO_FAILED;
        return NULL;
    }

#ifdef AUGMA_HAVE_CURL
    AugmaHttpResp resp;
    if (augma_http_request("GET", url, NULL, 0, 3000, &resp)) {
        if (resp.http_status == 200 && resp.body && resp.body_len > 16) {
            cairo_surface_t *surf = decode_png_bytes((const uint8_t *)resp.body, resp.body_len);
            if (surf) {
                save_to_disk(c->cache_dir, disk_path, resp.body, resp.body_len);
                e->surf = surf;
                e->state = LOGO_READY;
                augma_http_resp_free(&resp);
                return surf;
            }
        }
    }
    augma_http_resp_free(&resp);
#endif
    e->state = LOGO_FAILED;
    return NULL;
}
