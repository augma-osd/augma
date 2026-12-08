#include "backend/databroadcast/databroadcast.h"
#include "core/log.h"
#include "util/json_util.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define DB_MAX_ARGV 16
#define DB_DEFAULT_SOCKET "/run/augma/databroadcast.sock"

typedef enum {
    DB_MODE_AUTO = 0,
    DB_MODE_SOCKET,
    DB_MODE_EXEC,
} DbConnectMode;

typedef struct {
    AugmaDataBroadcastBackend base;
    AugmaLoop *loop;
    AugmaDbCallbacks cbs;

    DbConnectMode mode;
    char socket_path[108];
    char argv_buf[DB_MAX_ARGV][192];
    size_t argc;

    int ctl_fd;
    int ctl_watch;
    AugmaCtlReader reader;
    pid_t child_pid;
    int reap_timer_id;

    AugmaPlayerRouter *router;
    uint32_t seq;
    bool active;
    bool closing;
} UnixCtlDb;

static void cancel_reap_timer(UnixCtlDb *db) {
    if (db->reap_timer_id > 0 && db->loop) {
        augma_loop_cancel_timer(db->loop, db->reap_timer_id);
        db->reap_timer_id = 0;
    }
}

static void on_reap_timer(void *ud) {
    UnixCtlDb *db = ud;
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

static void detach_transport(UnixCtlDb *db, bool kill_child_now) {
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

static int connect_unix_socket(const char *path) {
    if (!path || !path[0]) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(sa.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(sa.sun_path, path, strlen(path) + 1);

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    return fd;
}

static int spawn_exec_host(UnixCtlDb *db) {
    if (db->argc == 0) {
        errno = ENOENT;
        return -1;
    }
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return -1;

    char *argv_exec[DB_MAX_ARGV + 1];
    for (size_t i = 0; i < db->argc; i++) argv_exec[i] = db->argv_buf[i];
    argv_exec[db->argc] = NULL;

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
        execvp(argv_exec[0], argv_exec);
        fprintf(stderr, "execvp(%s): %s\n", argv_exec[0], strerror(errno));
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

static void finish_exited(UnixCtlDb *db, AugmaDbExitReason reason, bool unexpected) {
    bool was_active = db->active;
    db->active = false;
    db->closing = false;
    if (db->router) {
        augma_player_router_detach_feed(db->router);
        db->router = NULL;
    }
    detach_transport(db, false);
    if (was_active && db->cbs.on_exited) {
        db->cbs.on_exited(db->cbs.ud, reason, unexpected);
    }
}

static void on_ctl_readable(void *ud, int fd, uint32_t events) {
    UnixCtlDb *db = ud;
    (void)events;
    for (;;) {
        AugmaCtlFrame frame;
        int rc = augma_ctl_reader_step(&db->reader, fd, &frame);
        if (rc == 1) {
            uint16_t type = frame.hdr.type;
            uint32_t size = frame.hdr.size;
            switch (type) {
            case AUGMA_DBCTL_READY:
                if (db->cbs.on_ready) db->cbs.on_ready(db->cbs.ud);
                break;

            case AUGMA_DBCTL_VIDEO_RECT:
                if (size == sizeof(AugmaVideoRectMsg) && db->cbs.on_video_rect) {
                    AugmaVideoRectMsg rect;
                    memcpy(&rect, frame.payload, sizeof(rect));
                    db->cbs.on_video_rect(db->cbs.ud, &rect);
                }
                break;

            case AUGMA_DBCTL_EXITED: {
                uint32_t reason = AUGMA_DB_EXIT_NORMAL;
                if (size == sizeof(uint32_t)) {
                    memcpy(&reason, frame.payload, sizeof(reason));
                }
                augma_ctl_frame_close_fds(&frame);
                bool unexpected = (reason != AUGMA_DB_EXIT_NORMAL && reason != AUGMA_DB_EXIT_APP);
                finish_exited(db, (AugmaDbExitReason)reason, unexpected);
                return;
            }

            default:
                AUGMA_DEBUG("databroadcast", "ignoring unknown dbctl frame 0x%04x", type);
                break;
            }
            augma_ctl_frame_close_fds(&frame);
            if (db->ctl_fd < 0) return;
        } else if (rc == 0) {
            return;
        } else {
            bool unexpected = db->active && !db->closing;
            finish_exited(db, AUGMA_DB_EXIT_ERROR, unexpected);
            return;
        }
    }
}

static bool unix_ctl_is_supported(AugmaDataBroadcastBackend *b) {
    UnixCtlDb *db = (UnixCtlDb *)b;
    if (!db) return false;
    if (db->mode == DB_MODE_EXEC) return db->argc > 0;
    if (db->mode == DB_MODE_SOCKET) return db->socket_path[0] != '\0';
    return db->socket_path[0] != '\0' || db->argc > 0;
}

static bool unix_ctl_is_active(AugmaDataBroadcastBackend *b) {
    return b && ((UnixCtlDb *)b)->active;
}

static void unix_ctl_close(AugmaDataBroadcastBackend *b) {
    UnixCtlDb *db = (UnixCtlDb *)b;
    if (!db) return;
    if (!db->active && db->ctl_fd < 0 && db->child_pid <= 0) return;
    db->closing = true;
    db->active = false;
    if (db->ctl_fd >= 0) {
        (void)augma_ctl_send(db->ctl_fd, AUGMA_DBCTL_CLOSE, db->seq, NULL, 0, NULL, 0);
    }
    if (db->router) {
        augma_player_router_detach_feed(db->router);
        db->router = NULL;
    }
    detach_transport(db, false);
    db->closing = false;
}

static bool unix_ctl_open(AugmaDataBroadcastBackend *b, const AugmaDbctlOpen *open_msg,
                          AugmaPlayerRouter *router, AugmaError *err) {
    UnixCtlDb *db = (UnixCtlDb *)b;
    if (!db || !open_msg || !router) return false;

    if (db->active || db->ctl_fd >= 0) {
        unix_ctl_close(b);
    }
    if (db->child_pid > 0) {
        detach_transport(db, true);
    }

    int fd = -1;
    int last_err = 0;
    if (db->mode == DB_MODE_AUTO || db->mode == DB_MODE_SOCKET) {
        fd = connect_unix_socket(db->socket_path);
        if (fd < 0) last_err = errno;
    }
    if (fd < 0 && (db->mode == DB_MODE_EXEC ||
                   (db->mode == DB_MODE_AUTO && db->argc > 0 &&
                    (last_err == ENOENT || last_err == ECONNREFUSED || last_err == EACCES)))) {
        fd = spawn_exec_host(db);
        if (fd < 0) last_err = errno;
    }
    if (fd < 0) {
        if (err) {
            augma_error_set(err, AUGMA_ERR_DBCAST_UNAVAILABLE, "%s (%s)",
                            db->socket_path[0] ? db->socket_path : "exec",
                            last_err ? strerror(last_err) : "unavailable");
        }
        return false;
    }

    int feed_pair[2] = { -1, -1 };
#ifdef __linux__
    if (pipe2(feed_pair, O_CLOEXEC) != 0) {
#else
    if (pipe(feed_pair) != 0) {
#endif
        int saved = errno;
        close(fd);
        detach_transport(db, true);
        if (err) augma_error_set(err, AUGMA_ERR_DBCAST_UNAVAILABLE, "pipe: %s", strerror(saved));
        return false;
    }
#ifndef __linux__
    fcntl(feed_pair[0], F_SETFD, FD_CLOEXEC);
    fcntl(feed_pair[1], F_SETFD, FD_CLOEXEC);
#endif

    db->ctl_fd = fd;
    db->seq++;

    /* Broker data feed via pipe (avoids XNU unp_gc race on in-flight socketpair fds):
     * feed_pair[0] (read end) -> DB host (DBCTL_OPEN),
     * feed_pair[1] (write end) -> Player (PCTL_FEED_ATTACH),
     * then close both in OSD immediately for zero OSD data copy. */
    int host_fds[1] = { feed_pair[0] };
    int rc = augma_ctl_send(db->ctl_fd, AUGMA_DBCTL_OPEN, db->seq,
                            open_msg, sizeof(*open_msg), host_fds, 1);
    close(feed_pair[0]);
    if (rc != 0) {
        int saved = errno;
        close(feed_pair[1]);
        detach_transport(db, true);
        if (err) augma_error_set(err, AUGMA_ERR_DBCAST_UNAVAILABLE, "send OPEN: %s", strerror(saved));
        return false;
    }

    bool attached = augma_player_router_attach_feed(router, feed_pair[1]);
    close(feed_pair[1]);
    if (!attached) {
        (void)augma_ctl_send(db->ctl_fd, AUGMA_DBCTL_CLOSE, db->seq, NULL, 0, NULL, 0);
        detach_transport(db, true);
        if (err) augma_error_set(err, AUGMA_ERR_DBCAST_UNAVAILABLE, "player feed attach failed");
        return false;
    }

    db->router = router;
    db->active = true;
    db->closing = false;
    if (db->loop) {
        db->ctl_watch = augma_loop_add_fd(db->loop, db->ctl_fd,
                                          AUGMA_IO_IN | AUGMA_IO_ERR, on_ctl_readable, db);
    }
    return true;
}

static bool unix_ctl_send_key(AugmaDataBroadcastBackend *b, AugmaDbKey key) {
    UnixCtlDb *db = (UnixCtlDb *)b;
    if (!db || !db->active || db->ctl_fd < 0) return false;
    uint32_t k = (uint32_t)key;
    return augma_ctl_send(db->ctl_fd, AUGMA_DBCTL_KEY, db->seq, &k, sizeof(k), NULL, 0) == 0;
}

static void unix_ctl_destroy(AugmaDataBroadcastBackend *b) {
    UnixCtlDb *db = (UnixCtlDb *)b;
    if (!db) return;
    db->closing = true;
    db->active = false;
    if (db->ctl_fd >= 0) {
        (void)augma_ctl_send(db->ctl_fd, AUGMA_DBCTL_CLOSE, db->seq, NULL, 0, NULL, 0);
    }
    if (db->router) {
        augma_player_router_detach_feed(db->router);
        db->router = NULL;
    }
    cancel_reap_timer(db);
    detach_transport(db, true);
    augma_ctl_reader_destroy(&db->reader);
    free(db);
}

static const AugmaDataBroadcastBackendOps UNIX_CTL_OPS = {
    .name = "unix-ctl",
    .is_supported = unix_ctl_is_supported,
    .is_active = unix_ctl_is_active,
    .open = unix_ctl_open,
    .send_key = unix_ctl_send_key,
    .close = unix_ctl_close,
    .destroy = unix_ctl_destroy,
};

AugmaDataBroadcastBackend *augma_databroadcast_unix_ctl_create(
    AugmaLoop *loop, struct json_object *cfg, const AugmaDbCallbacks *cbs) {
    UnixCtlDb *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->base.ops = &UNIX_CTL_OPS;
    db->loop = loop;
    if (cbs) db->cbs = *cbs;
    db->ctl_fd = -1;
    db->child_pid = -1;
    augma_ctl_reader_init(&db->reader);

    const char *adapter = augma_json_get_str(cfg, "adapter", "auto");
    if (adapter && strcmp(adapter, "socket") == 0) db->mode = DB_MODE_SOCKET;
    else if (adapter && strcmp(adapter, "exec") == 0) db->mode = DB_MODE_EXEC;
    else db->mode = DB_MODE_AUTO;

    const char *sock = augma_json_get_str(cfg, "socket", DB_DEFAULT_SOCKET);
    augma_strlcpy(db->socket_path, (sock && sock[0]) ? sock : DB_DEFAULT_SOCKET, sizeof(db->socket_path));

    struct json_object *argv = augma_json_get_arr(cfg, "argv");
    if (argv) {
        size_t n = json_object_array_length(argv);
        for (size_t i = 0; i < n && db->argc < DB_MAX_ARGV; i++) {
            struct json_object *item = json_object_array_get_idx(argv, i);
            if (item && json_object_is_type(item, json_type_string)) {
                augma_strlcpy(db->argv_buf[db->argc++], json_object_get_string(item), sizeof(db->argv_buf[0]));
            }
        }
    }
    return &db->base;
}
