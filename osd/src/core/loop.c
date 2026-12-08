#include "core/loop.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_FDS     64
#define MAX_TIMERS  64
#define MAX_SIGNALS 8

typedef struct {
    int id;
    int fd;
    uint32_t events;
    AugmaFdCb cb;
    void *ud;
    bool active;
} FdEntry;

typedef struct {
    int id;
    uint64_t due_ms;
    uint32_t interval_ms;
    bool repeat;
    AugmaFn cb;
    void *ud;
    bool active;
} TimerEntry;

typedef struct {
    int signo;
    AugmaFn cb;
    void *ud;
    bool active;
} SignalEntry;

typedef struct PostNode {
    AugmaFn fn;
    void *ud;
    struct PostNode *next;
} PostNode;

struct AugmaLoop {
    int wake_r;
    int wake_w;
    int sig_r;
    int sig_w;
    int next_id;
    bool quit;

    FdEntry fds[MAX_FDS];
    TimerEntry timers[MAX_TIMERS];
    SignalEntry signals[MAX_SIGNALS];

    pthread_mutex_t post_mu;
    PostNode *post_head;
    PostNode *post_tail;
};

static volatile sig_atomic_t g_sig_pipe_w = -1;
static int64_t g_fixed_wall_ms = -1;

static void set_nonblock_cloexec(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int fdfl = fcntl(fd, F_GETFD, 0);
    if (fdfl >= 0) fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
}

static void signal_trampoline(int signo) {
    int w = g_sig_pipe_w;
    if (w >= 0) {
        uint8_t b = (uint8_t)(signo & 0xff);
        ssize_t unused = write(w, &b, 1);
        (void)unused;
    }
}

uint64_t augma_monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

int64_t augma_wall_ms(void) {
    if (g_fixed_wall_ms >= 0) return g_fixed_wall_ms;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

void augma_wall_set_fixed(int64_t ms_or_neg1) {
    g_fixed_wall_ms = ms_or_neg1;
}

AugmaLoop *augma_loop_new(void) {
    AugmaLoop *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    int wp[2] = {-1, -1}, sp[2] = {-1, -1};
    if (pipe(wp) != 0 || pipe(sp) != 0) {
        if (wp[0] >= 0) { close(wp[0]); close(wp[1]); }
        if (sp[0] >= 0) { close(sp[0]); close(sp[1]); }
        free(l);
        return NULL;
    }
    set_nonblock_cloexec(wp[0]);
    set_nonblock_cloexec(wp[1]);
    set_nonblock_cloexec(sp[0]);
    set_nonblock_cloexec(sp[1]);
    l->wake_r = wp[0];
    l->wake_w = wp[1];
    l->sig_r = sp[0];
    l->sig_w = sp[1];
    l->next_id = 1;
    pthread_mutex_init(&l->post_mu, NULL);
    g_sig_pipe_w = l->sig_w;
    return l;
}

void augma_loop_free(AugmaLoop *l) {
    if (!l) return;
    if (g_sig_pipe_w == l->sig_w) g_sig_pipe_w = -1;
    pthread_mutex_lock(&l->post_mu);
    PostNode *n = l->post_head;
    while (n) {
        PostNode *next = n->next;
        free(n);
        n = next;
    }
    l->post_head = l->post_tail = NULL;
    pthread_mutex_unlock(&l->post_mu);
    pthread_mutex_destroy(&l->post_mu);
    close(l->wake_r);
    close(l->wake_w);
    close(l->sig_r);
    close(l->sig_w);
    free(l);
}

int augma_loop_add_fd(AugmaLoop *l, int fd, uint32_t events, AugmaFdCb cb, void *ud) {
    if (!l || fd < 0 || !cb) return -1;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!l->fds[i].active) {
            l->fds[i] = (FdEntry){
                .id = l->next_id++,
                .fd = fd,
                .events = events,
                .cb = cb,
                .ud = ud,
                .active = true,
            };
            return l->fds[i].id;
        }
    }
    return -1;
}

void augma_loop_set_fd_events(AugmaLoop *l, int id, uint32_t events) {
    if (!l || id <= 0) return;
    for (int i = 0; i < MAX_FDS; i++) {
        if (l->fds[i].active && l->fds[i].id == id) {
            l->fds[i].events = events;
            return;
        }
    }
}

void augma_loop_remove_fd(AugmaLoop *l, int id) {
    if (!l || id <= 0) return;
    for (int i = 0; i < MAX_FDS; i++) {
        if (l->fds[i].active && l->fds[i].id == id) {
            l->fds[i].active = false;
            return;
        }
    }
}

int augma_loop_add_timer(AugmaLoop *l, uint32_t ms, bool repeat, AugmaFn cb, void *ud) {
    if (!l || !cb) return -1;
    uint64_t now = augma_monotonic_ms();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!l->timers[i].active) {
            l->timers[i] = (TimerEntry){
                .id = l->next_id++,
                .due_ms = now + ms,
                .interval_ms = ms,
                .repeat = repeat,
                .cb = cb,
                .ud = ud,
                .active = true,
            };
            return l->timers[i].id;
        }
    }
    return -1;
}

void augma_loop_cancel_timer(AugmaLoop *l, int id) {
    if (!l || id <= 0) return;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (l->timers[i].active && l->timers[i].id == id) {
            l->timers[i].active = false;
            return;
        }
    }
}

void augma_loop_post(AugmaLoop *l, AugmaFn fn, void *ud) {
    if (!l || !fn) return;
    PostNode *node = malloc(sizeof(*node));
    if (!node) return;
    node->fn = fn;
    node->ud = ud;
    node->next = NULL;
    pthread_mutex_lock(&l->post_mu);
    if (l->post_tail) {
        l->post_tail->next = node;
        l->post_tail = node;
    } else {
        l->post_head = l->post_tail = node;
    }
    pthread_mutex_unlock(&l->post_mu);
    uint8_t b = 1;
    ssize_t unused = write(l->wake_w, &b, 1);
    (void)unused;
}

void augma_loop_on_signal(AugmaLoop *l, int signo, AugmaFn cb, void *ud) {
    if (!l || signo <= 0) return;
    for (int i = 0; i < MAX_SIGNALS; i++) {
        if (l->signals[i].active && l->signals[i].signo == signo) {
            l->signals[i].cb = cb;
            l->signals[i].ud = ud;
            l->signals[i].active = (cb != NULL);
            break;
        }
    }
    if (cb) {
        bool found = false;
        for (int i = 0; i < MAX_SIGNALS; i++) {
            if (l->signals[i].active && l->signals[i].signo == signo) {
                found = true;
                break;
            }
        }
        if (!found) {
            for (int i = 0; i < MAX_SIGNALS; i++) {
                if (!l->signals[i].active) {
                    l->signals[i] = (SignalEntry){
                        .signo = signo,
                        .cb = cb,
                        .ud = ud,
                        .active = true,
                    };
                    break;
                }
            }
        }
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = signal_trampoline;
        sa.sa_flags = SA_RESTART;
        sigaction(signo, &sa, NULL);
    }
}

static void drain_posts(AugmaLoop *l) {
    uint8_t buf[64];
    while (read(l->wake_r, buf, sizeof(buf)) > 0) {}

    for (;;) {
        pthread_mutex_lock(&l->post_mu);
        PostNode *head = l->post_head;
        l->post_head = l->post_tail = NULL;
        pthread_mutex_unlock(&l->post_mu);
        if (!head) break;
        while (head) {
            PostNode *next = head->next;
            head->fn(head->ud);
            free(head);
            head = next;
        }
    }
}

static void drain_signals(AugmaLoop *l) {
    uint8_t buf[64];
    ssize_t n;
    while ((n = read(l->sig_r, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            int signo = buf[i];
            for (int j = 0; j < MAX_SIGNALS; j++) {
                if (l->signals[j].active && l->signals[j].signo == signo && l->signals[j].cb) {
                    l->signals[j].cb(l->signals[j].ud);
                }
            }
        }
    }
}

bool augma_loop_iterate(AugmaLoop *l, int timeout_ms) {
    if (!l || l->quit) return false;

    uint64_t now = augma_monotonic_ms();
    int wait_ms = timeout_ms;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!l->timers[i].active) continue;
        int rem = (l->timers[i].due_ms <= now) ? 0 : (int)(l->timers[i].due_ms - now);
        if (wait_ms < 0 || rem < wait_ms) wait_ms = rem;
    }

    struct pollfd pfds[MAX_FDS + 2];
    int fd_ids[MAX_FDS];
    nfds_t nfds = 0;
    pfds[nfds++] = (struct pollfd){ .fd = l->wake_r, .events = POLLIN };
    pfds[nfds++] = (struct pollfd){ .fd = l->sig_r,  .events = POLLIN };

    int n_user = 0;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!l->fds[i].active) continue;
        short ev = 0;
        if (l->fds[i].events & AUGMA_IO_IN) ev |= POLLIN;
        if (l->fds[i].events & AUGMA_IO_OUT) ev |= POLLOUT;
        if (l->fds[i].events & AUGMA_IO_PRI) ev |= POLLPRI;
        pfds[nfds++] = (struct pollfd){ .fd = l->fds[i].fd, .events = ev };
        fd_ids[n_user++] = l->fds[i].id;
    }

    int rc = poll(pfds, nfds, wait_ms);
    if (rc < 0 && errno != EINTR) {
        return !l->quit;
    }

    if (rc > 0) {
        if (pfds[0].revents & POLLIN) drain_posts(l);
        if (pfds[1].revents & POLLIN) drain_signals(l);
        for (int u = 0; u < n_user; u++) {
            short re = pfds[2 + u].revents;
            if (!re) continue;
            uint32_t rev = 0;
            if (re & POLLIN) rev |= AUGMA_IO_IN;
            if (re & POLLOUT) rev |= AUGMA_IO_OUT;
            if (re & POLLPRI) rev |= AUGMA_IO_PRI;
            if (re & (POLLERR | POLLHUP | POLLNVAL)) rev |= AUGMA_IO_ERR;
            for (int i = 0; i < MAX_FDS; i++) {
                if (l->fds[i].active && l->fds[i].id == fd_ids[u]) {
                    AugmaFdCb cb = l->fds[i].cb;
                    int fd = l->fds[i].fd;
                    void *ud = l->fds[i].ud;
                    cb(ud, fd, rev);
                    break;
                }
            }
        }
    }

    /* Also drain any posts enqueued by callbacks or signals */
    drain_posts(l);

    now = augma_monotonic_ms();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!l->timers[i].active) continue;
        if (l->timers[i].due_ms <= now) {
            AugmaFn cb = l->timers[i].cb;
            void *ud = l->timers[i].ud;
            if (l->timers[i].repeat) {
                l->timers[i].due_ms = now + l->timers[i].interval_ms;
            } else {
                l->timers[i].active = false;
            }
            cb(ud);
        }
    }

    return !l->quit;
}

int augma_loop_run(AugmaLoop *l) {
    if (!l) return 1;
    while (!l->quit) {
        augma_loop_iterate(l, 500);
    }
    return 0;
}

void augma_loop_quit(AugmaLoop *l) {
    if (!l) return;
    l->quit = true;
    uint8_t b = 1;
    ssize_t unused = write(l->wake_w, &b, 1);
    (void)unused;
}
