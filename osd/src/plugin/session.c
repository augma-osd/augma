#include "plugin/session.h"
#include "core/log.h"
#include "core/types.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

struct AugmaPluginSessionHost {
    AugmaLoop *loop;
    AugmaPluginSessionCallbacks cbs;

    char executable[512];
    char locale[64];
    unsigned capabilities;
    int cpu_quota_percent;
    int cpu_core;

    int ctl_fd;
    int ctl_watch;
    AugmaCtlReader reader;
    pid_t child_pid;
    int reap_timer_id;

    bool feed_attached;
    uint32_t seq;
    bool active;
    bool closing;
};

static void cancel_reap_timer(AugmaPluginSessionHost *db) {
    if (db->reap_timer_id > 0 && db->loop) {
        augma_loop_cancel_timer(db->loop, db->reap_timer_id);
        db->reap_timer_id = 0;
    }
}

static void on_reap_timer(void *ud) {
    AugmaPluginSessionHost *db = ud;
    db->reap_timer_id = 0;
    if (db->child_pid <= 0) return;
    int st = 0;
    pid_t r = waitpid(db->child_pid, &st, WNOHANG);
    if (r == db->child_pid || (r < 0 && errno == ECHILD)) {
        db->child_pid = -1;
        return;
    }
    kill(-db->child_pid, SIGTERM);
    r = waitpid(db->child_pid, &st, WNOHANG);
    if (r == db->child_pid || (r < 0 && errno == ECHILD)) {
        db->child_pid = -1;
        return;
    }
    if (db->loop) {
        db->reap_timer_id = augma_loop_add_timer(db->loop, 500, false, on_reap_timer, db);
    }
}

static void detach_transport(AugmaPluginSessionHost *db, bool kill_child_now) {
    if (db->ctl_watch > 0 && db->loop) {
        augma_loop_remove_fd(db->loop, db->ctl_watch);
        db->ctl_watch = 0;
    }
    if (db->ctl_fd >= 0) {
        close(db->ctl_fd);
        db->ctl_fd = -1;
    }
    augma_ctl_reader_reset(&db->reader);

    if (db->child_pid > 0) {
        int st = 0;
        pid_t r = waitpid(db->child_pid, &st, WNOHANG);
        if (r == db->child_pid || (r < 0 && errno == ECHILD)) {
            db->child_pid = -1;
            cancel_reap_timer(db);
        } else if (kill_child_now) {
            cancel_reap_timer(db);
            kill(-db->child_pid, SIGTERM);
            usleep(50000);
            if (waitpid(db->child_pid, &st, WNOHANG) != db->child_pid) {
                kill(-db->child_pid, SIGKILL);
                waitpid(db->child_pid, &st, 0);
            }
            db->child_pid = -1;
        } else if (db->loop && db->reap_timer_id <= 0) {
            db->reap_timer_id = augma_loop_add_timer(db->loop, 300, false, on_reap_timer, db);
        }
    }
}

static int spawn_exec_host(AugmaPluginSessionHost *db) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(sv[0]);
        close(sv[1]);
        errno = saved;
        return -1;
    }
    if (pid == 0) {
        close(sv[0]);
        setpgid(0, 0);
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, NULL);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGCHLD, SIG_DFL);
        dup2(sv[1], STDIN_FILENO);
        dup2(sv[1], STDOUT_FILENO);
        if (sv[1] > 1) close(sv[1]);
        setenv("AUGMA_LOCALE", db->locale, 1);
        if (db->cpu_quota_percent > 0) {
            char quota[32], core[16], locale_env[96];
            snprintf(quota, sizeof(quota), "CPUQuota=%d%%", db->cpu_quota_percent);
            snprintf(core, sizeof(core), "%d", db->cpu_core);
            snprintf(locale_env, sizeof(locale_env), "AUGMA_LOCALE=%s", db->locale);
            execlp("systemd-run", "systemd-run", "--scope", "--quiet", "--setenv", locale_env, "-p", quota,
                   "taskset", "-c", core, db->executable, (char *)NULL);
        } else {
            execl(db->executable, db->executable, (char *)NULL);
        }
        fprintf(stderr, "exec(%s): %s\n", db->executable, strerror(errno));
        _exit(127);
    }

    close(sv[1]);
    setpgid(pid, pid);
    fcntl(sv[0], F_SETFD, FD_CLOEXEC);
    int fl = fcntl(sv[0], F_GETFL, 0);
    if (fl >= 0) fcntl(sv[0], F_SETFL, fl | O_NONBLOCK);
    db->child_pid = pid;
    return sv[0];
}

static void finish_exited(AugmaPluginSessionHost *db, AugmaPluginExitReason reason, bool unexpected) {
    bool was_active = db->active;
    db->active = false;
    db->closing = false;
    if (db->feed_attached) {
        db->cbs.detach_feed(db->cbs.ud);
        db->feed_attached = false;
    }
    detach_transport(db, false);
    if (was_active && db->cbs.on_exited) {
        db->cbs.on_exited(db->cbs.ud, reason, unexpected);
    }
}

static void on_ctl_readable(void *ud, int fd, uint32_t events) {
    AugmaPluginSessionHost *db = ud;
    (void)events;
    for (;;) {
        AugmaCtlFrame frame;
        int rc = augma_ctl_reader_step(&db->reader, fd, &frame);
        if (rc == 1) {
            uint16_t type = frame.hdr.type;
            uint32_t size = frame.hdr.size;
            switch (type) {
            case AUGMA_PLUGIN_CTL_READY:
                if (db->cbs.on_ready) db->cbs.on_ready(db->cbs.ud);
                break;

            case AUGMA_PLUGIN_CTL_VIDEO_RECT:
                if ((db->capabilities & AUGMA_PLUGIN_VIDEO) && size == sizeof(AugmaVideoRectMsg) && db->cbs.on_video_rect) {
                    AugmaVideoRectMsg rect;
                    memcpy(&rect, frame.payload, sizeof(rect));
                    db->cbs.on_video_rect(db->cbs.ud, &rect);
                }
                break;

            case AUGMA_PLUGIN_CTL_CAPTION_SUBSCRIPTION:
                if (size == sizeof(uint32_t) && db->cbs.on_caption_subscription) {
                    uint32_t subscribed;
                    memcpy(&subscribed, frame.payload, sizeof(subscribed));
                    db->cbs.on_caption_subscription(db->cbs.ud, subscribed != 0);
                }
                break;

            case AUGMA_PLUGIN_CTL_EXITED: {
                uint32_t reason = AUGMA_PLUGIN_EXIT_NORMAL;
                if (size == sizeof(uint32_t)) {
                    memcpy(&reason, frame.payload, sizeof(reason));
                }
                augma_ctl_frame_close_fds(&frame);
                bool unexpected = (reason != AUGMA_PLUGIN_EXIT_NORMAL && reason != AUGMA_PLUGIN_EXIT_APP);
                finish_exited(db, (AugmaPluginExitReason)reason, unexpected);
                return;
            }

            default:
                AUGMA_DEBUG("plugins", "ignoring unknown session frame 0x%04x", type);
                break;
            }
            augma_ctl_frame_close_fds(&frame);
            if (db->ctl_fd < 0) return;
        } else if (rc == 0) {
            return;
        } else {
            bool unexpected = db->active && !db->closing;
            finish_exited(db, AUGMA_PLUGIN_EXIT_ERROR, unexpected);
            return;
        }
    }
}

bool augma_plugin_session_active(AugmaPluginSessionHost *b) {
    return b && ((AugmaPluginSessionHost *)b)->active;
}

void augma_plugin_session_close(AugmaPluginSessionHost *b) {
    AugmaPluginSessionHost *db = (AugmaPluginSessionHost *)b;
    if (!db) return;
    if (!db->active && db->ctl_fd < 0 && db->child_pid <= 0) return;
    db->closing = true;
    db->active = false;
    if (db->ctl_fd >= 0) {
        (void)augma_ctl_send(db->ctl_fd, AUGMA_PLUGIN_CTL_CLOSE, db->seq, NULL, 0, NULL, 0);
    }
    if (db->feed_attached) {
        db->cbs.detach_feed(db->cbs.ud);
        db->feed_attached = false;
    }
    detach_transport(db, false);
    db->closing = false;
}

bool augma_plugin_session_open(AugmaPluginSessionHost *b, const AugmaPluginSession *open_msg,
                          AugmaError *err) {
    AugmaPluginSessionHost *db = (AugmaPluginSessionHost *)b;
    if (!db || !open_msg) return false;

    if (db->active || db->ctl_fd >= 0) {
        augma_plugin_session_close(b);
    }
    if (db->child_pid > 0) {
        detach_transport(db, true);
    }

    int fd = spawn_exec_host(db);
    if (fd < 0) {
        if (err) {
            augma_error_set(err, AUGMA_ERR_PLUGIN_UNAVAILABLE, "%s (%s)",
                            db->executable, strerror(errno));
        }
        return false;
    }

    int feed_pair[2] = { -1, -1 };
    if (db->capabilities & AUGMA_PLUGIN_FEED) {
#ifdef __linux__
        if (pipe2(feed_pair, O_CLOEXEC) != 0) {
#else
        if (pipe(feed_pair) != 0) {
#endif
            int saved = errno;
            close(fd);
            detach_transport(db, true);
            if (err) augma_error_set(err, AUGMA_ERR_PLUGIN_UNAVAILABLE, "pipe: %s", strerror(saved));
            return false;
        }
#ifndef __linux__
        fcntl(feed_pair[0], F_SETFD, FD_CLOEXEC);
        fcntl(feed_pair[1], F_SETFD, FD_CLOEXEC);
#endif
    }

    db->ctl_fd = fd;
    db->seq++;

    bool feed = (db->capabilities & AUGMA_PLUGIN_FEED) != 0;
    int rc = augma_ctl_send(db->ctl_fd, AUGMA_PLUGIN_CTL_OPEN, db->seq,
                            open_msg, sizeof(*open_msg), feed ? &feed_pair[0] : NULL, feed ? 1 : 0);
    if (feed) close(feed_pair[0]);
    if (rc != 0) {
        int saved = errno;
        if (feed) close(feed_pair[1]);
        detach_transport(db, true);
        if (err) augma_error_set(err, AUGMA_ERR_PLUGIN_UNAVAILABLE, "send OPEN: %s", strerror(saved));
        return false;
    }

    if (feed) {
        bool attached = db->cbs.attach_feed(db->cbs.ud, feed_pair[1]);
        close(feed_pair[1]);
        if (!attached) {
            (void)augma_ctl_send(db->ctl_fd, AUGMA_PLUGIN_CTL_CLOSE, db->seq, NULL, 0, NULL, 0);
            detach_transport(db, true);
            if (err) augma_error_set(err, AUGMA_ERR_PLUGIN_UNAVAILABLE, "feed attach failed");
            return false;
        }
        db->feed_attached = true;
    }
    db->active = true;
    db->closing = false;
    if (db->loop) {
        db->ctl_watch = augma_loop_add_fd(db->loop, db->ctl_fd,
                                          AUGMA_IO_IN | AUGMA_IO_ERR, on_ctl_readable, db);
    }
    return true;
}

bool augma_plugin_session_key(AugmaPluginSessionHost *b, AugmaPluginKey key) {
    AugmaPluginSessionHost *db = (AugmaPluginSessionHost *)b;
    if (!db || !db->active || !(db->capabilities & AUGMA_PLUGIN_KEYS) || db->ctl_fd < 0) return false;
    uint32_t k = (uint32_t)key;
    return augma_ctl_send(db->ctl_fd, AUGMA_PLUGIN_CTL_KEY, db->seq, &k, sizeof(k), NULL, 0) == 0;
}

void augma_plugin_session_free(AugmaPluginSessionHost *b) {
    AugmaPluginSessionHost *db = (AugmaPluginSessionHost *)b;
    if (!db) return;
    db->closing = true;
    db->active = false;
    if (db->ctl_fd >= 0) {
        (void)augma_ctl_send(db->ctl_fd, AUGMA_PLUGIN_CTL_CLOSE, db->seq, NULL, 0, NULL, 0);
    }
    if (db->feed_attached) {
        db->cbs.detach_feed(db->cbs.ud);
        db->feed_attached = false;
    }
    cancel_reap_timer(db);
    detach_transport(db, true);
    augma_ctl_reader_destroy(&db->reader);
    free(db);
}

AugmaPluginSessionHost *augma_plugin_session_new(
    AugmaLoop *loop, const char *executable, const char *locale, unsigned capabilities, int cpu_quota_percent, int cpu_core,
    const AugmaPluginSessionCallbacks *cbs) {
    AugmaPluginSessionHost *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->loop = loop;
    snprintf(db->locale, sizeof(db->locale), "%s", locale);
    db->capabilities = capabilities;
    db->cpu_quota_percent = cpu_quota_percent;
    db->cpu_core = cpu_core;
    if (cbs) db->cbs = *cbs;
    db->ctl_fd = -1;
    db->child_pid = -1;
    augma_ctl_reader_init(&db->reader);

    snprintf(db->executable, sizeof(db->executable), "%s", executable);
    return db;
}
