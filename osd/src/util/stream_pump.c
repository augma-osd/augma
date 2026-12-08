#include "util/stream_pump.h"
#include "util/http.h"
#include "augma-build-config.h"
#include "core/log.h"
#include <curl/curl.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define MAX_TAPS 4

struct AugmaStreamPump {
    AugmaLoop *loop;
    AugmaStreamRequest req;
    int write_fd; /* owned exclusively by pump_thread once started */
    AugmaPumpCallbacks cbs;

    pthread_t thread;
    atomic_bool cancel;
    atomic_uint_fast64_t bytes_in;
    bool notified_threshold;
    struct timespec started;
    long startup_timeout;
    bool startup_expired;

    AugmaStreamTap taps[MAX_TAPS];
    size_t n_taps;

    bool header_checked;
    bool format_mismatch;
    bool http_err;
    long http_status;
    char actual_ct[64];
};

typedef struct {
    AugmaStreamPump *pump;
    uint64_t bytes_in;
} ProgressMsg;

typedef struct {
    AugmaStreamPump *pump;
    bool ok;
    AugmaError err;
} DoneMsg;

static void deliver_progress(void *ud) {
    ProgressMsg *m = ud;
    if (!atomic_load(&m->pump->cancel) && m->pump->cbs.on_progress) {
        m->pump->cbs.on_progress(m->pump->cbs.ud, m->bytes_in);
    }
    free(m);
}

static void deliver_done(void *ud) {
    DoneMsg *m = ud;
    if (!atomic_load(&m->pump->cancel) && m->pump->cbs.on_done) {
        m->pump->cbs.on_done(m->pump->cbs.ud, m->ok, m->ok ? NULL : &m->err);
    }
    free(m);
}

/* Posted as the very last message by pump_thread; FIFO ordering guarantees all
   prior ProgressMsg/DoneMsg callbacks have already run before p is freed. */
static void pump_destroy_on_loop(void *ud) {
    AugmaStreamPump *p = ud;
    pthread_join(p->thread, NULL);
    for (size_t i = 0; i < p->n_taps; i++)
        if (p->taps[i].release) p->taps[i].release(p->taps[i].ud);
    free(p);
}

static size_t header_cb(char *buf, size_t size, size_t nitems, void *ud) {
    AugmaStreamPump *p = ud;
    size_t n = size * nitems;
    if (n >= 12 && strncasecmp(buf, "HTTP/", 5) == 0) {
        const char *sp = memchr(buf, ' ', n);
        if (sp) {
            long code = strtol(sp + 1, NULL, 10);
            p->http_status = code;
            if (code >= 400) {
                p->http_err = true;
            }
        }
    }
    if (strncasecmp(buf, "Content-Type:", 13) == 0) {
        const char *val = buf + 13;
        while (*val == ' ' || *val == '\t') val++;
        size_t len = 0;
        while (len < sizeof(p->actual_ct) - 1 && val[len] &&
               val[len] != '\r' && val[len] != '\n' && val[len] != ';') {
            p->actual_ct[len] = val[len];
            len++;
        }
        p->actual_ct[len] = '\0';
        p->header_checked = true;
        if (p->req.expect_content_type[0]) {
            if (strncasecmp(p->actual_ct, p->req.expect_content_type,
                            strlen(p->req.expect_content_type)) != 0 &&
                strcasecmp(p->actual_ct, "application/octet-stream") != 0) {
                p->format_mismatch = true;
            }
        } else {
            AUGMA_DEBUG("stream-pump", "Content-Type=%s (format check relaxed)", p->actual_ct);
        }
    }
    return n;
}

static int xferinfo_cb(void *ud, curl_off_t dlt, curl_off_t dln, curl_off_t ult, curl_off_t uln) {
    (void)dlt; (void)dln; (void)ult; (void)uln;
    AugmaStreamPump *p = ud;
    if (atomic_load(&p->cancel)) return 1;
    if (!atomic_load(&p->bytes_in)) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed = now.tv_sec - p->started.tv_sec - (now.tv_nsec < p->started.tv_nsec);
        if (elapsed >= p->startup_timeout) {
            p->startup_expired = true;
            return 1;
        }
    }
    return 0;
}

static size_t write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    AugmaStreamPump *p = ud;
    if (atomic_load(&p->cancel) || p->format_mismatch || p->http_err) return 0;

    size_t total = size * nmemb;
    const uint8_t *buf = ptr;

    for (size_t t = 0; t < p->n_taps; t++) {
        if (p->taps[t].on_bytes) {
            p->taps[t].on_bytes(p->taps[t].ud, buf, total, p->req.format);
        }
    }

    size_t off = 0;
    while (off < total) {
        if (atomic_load(&p->cancel)) return 0;
        ssize_t w = write(p->write_fd, buf + off, total - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        off += (size_t)w;
    }

    uint64_t new_total = atomic_fetch_add(&p->bytes_in, total) + total;
    if (!p->notified_threshold && new_total >= 188 * 1024) {
        p->notified_threshold = true;
        ProgressMsg *pm = calloc(1, sizeof(*pm));
        if (pm) {
            pm->pump = p;
            pm->bytes_in = new_total;
            augma_loop_post(p->loop, deliver_progress, pm);
        }
    }
    return total;
}

static bool url_is_local(const char *url) {
    if (!url) return false;
    return strncmp(url, "unix://", 7) == 0 ||
           strncmp(url, "http://127.0.0.1", 16) == 0 ||
           strncmp(url, "http://localhost", 16) == 0 ||
           strncmp(url, "http://[::1]", 12) == 0;
}

static void *pump_thread(void *arg) {
    AugmaStreamPump *p = arg;
    CURL *curl = curl_easy_init();
    struct curl_slist *hlist = NULL;
    for (size_t i = 0; i < p->req.n_headers; i++) {
        if (p->req.headers[i][0]) hlist = curl_slist_append(hlist, p->req.headers[i]);
    }

    bool local = url_is_local(p->req.url);
    long low_speed_sec = local ? (p->req.format == AUGMA_FMT_TLV ? 3L : 2L) : 5L;

    augma_http_apply_url(curl, p->req.url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "augma-osd/" AUGMA_VERSION);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, local ? 1500L : 4000L);
    p->startup_timeout = low_speed_sec;
    clock_gettime(CLOCK_MONOTONIC, &p->started);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, p);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, p);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferinfo_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, p);
    if (hlist) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    if (hlist) curl_slist_free_all(hlist);
    curl_easy_cleanup(curl);

    /* Exclusively close write_fd from pump_thread to avoid fd reuse races */
    if (p->write_fd >= 0) {
        close(p->write_fd);
        p->write_fd = -1;
    }

    if (!atomic_load(&p->cancel)) {
        DoneMsg *dm = calloc(1, sizeof(*dm));
        if (dm) {
            dm->pump = p;
            if (p->format_mismatch) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_STREAM_FORMAT,
                                "expected %s, got %s",
                                p->req.expect_content_type, p->actual_ct);
            } else if (status == 503) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_NO_TUNER_AVAILABLE, "HTTP 503");
            } else if (status == 404) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_CH_NOT_FOUND, "HTTP 404");
            } else if (status >= 400) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_TUNER_HTTP, "HTTP %ld", status);
            } else if (rc == CURLE_OPERATION_TIMEDOUT || p->startup_expired) {
                dm->ok = false;
                if (status == 200 || p->http_status == 200) {
                    augma_error_set(&dm->err, AUGMA_ERR_NO_SIGNAL,
                                    "no stream data (%lds timeout)", low_speed_sec);
                } else {
                    augma_error_set(&dm->err, AUGMA_ERR_TUNER_UNREACHABLE, "%s", p->req.url);
                }
            } else if (rc == CURLE_COULDNT_CONNECT || rc == CURLE_COULDNT_RESOLVE_HOST) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_TUNER_UNREACHABLE, "%s", p->req.url);
            } else if (rc != CURLE_OK) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_STREAM_OPEN, "%s", curl_easy_strerror(rc));
            } else if (atomic_load(&p->bytes_in) == 0) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_NO_SIGNAL, "empty stream (0 bytes)");
            } else if (status == 200 || p->http_status == 200) {
                dm->ok = false;
                augma_error_set(&dm->err, AUGMA_ERR_STREAM_EOF, "live stream ended");
            } else {
                dm->ok = true;
            }
            augma_loop_post(p->loop, deliver_done, dm);
        }
    }

    /* Deferred join + free on loop thread (strictly after any queued messages above) */
    augma_loop_post(p->loop, pump_destroy_on_loop, p);
    return NULL;
}

AugmaStreamPump *augma_pump_start(AugmaLoop *loop, const AugmaStreamRequest *req,
                                  int write_fd, const AugmaPumpCallbacks *cbs,
                                  const AugmaStreamTap *taps, size_t n_taps) {
    AugmaStreamPump *p = calloc(1, sizeof(*p));
    if (!p) {
        if (write_fd >= 0) close(write_fd);
        return NULL;
    }
    p->loop = loop;
    p->req = *req;
    p->write_fd = write_fd;
    if (cbs) p->cbs = *cbs;
    if (n_taps > MAX_TAPS) n_taps = MAX_TAPS;
    if (n_taps) memcpy(p->taps, taps, n_taps * sizeof(*taps));
    p->n_taps = n_taps;
    for (size_t i = 0; i < p->n_taps; i++)
        if (p->taps[i].retain) p->taps[i].retain(p->taps[i].ud);
    atomic_init(&p->cancel, false);
    atomic_init(&p->bytes_in, 0);

    if (pthread_create(&p->thread, NULL, pump_thread, p) != 0) {
        if (write_fd >= 0) close(write_fd);
        for (size_t i = 0; i < p->n_taps; i++)
            if (p->taps[i].release) p->taps[i].release(p->taps[i].ud);
        free(p);
        return NULL;
    }
    return p;
}

void augma_pump_cancel(AugmaStreamPump *p) {
    if (!p) return;
    /* Non-blocking: signal pump thread to exit; never close write_fd or join here */
    atomic_store(&p->cancel, true);
}

