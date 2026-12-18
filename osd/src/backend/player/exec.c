#include "core/i18n.h"
#ifdef __linux__
#define _GNU_SOURCE
#include <sched.h>
#include <sys/resource.h>
#endif
#include "backend/player/player.h"
#include "backend/player/media_reader.h"
#include "augma-build-config.h"
#include "core/log.h"
#include "core/loop.h"
#include "util/json_util.h"
#include <augma/protocol/ctl.h>
#include <augma/protocol/player_ctl.h>
#ifdef AUGMA_HAVE_CURL
#include "util/stream_pump.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_ARGV 32
#define MAX_ENV  16
#define MAX_STOP_CBS 4

typedef struct {
    AugmaPlayerDoneCb cb;
    void *ud;
} StopCbSlot;

typedef struct {
    AugmaPlayerBackend base;
    AugmaHost *host;
    AugmaExecHooks hooks;
    bool has_hooks;

    char argv_tpl[MAX_ARGV][192];
    size_t argc_tpl;
    char env_k[MAX_ENV][64];
    char env_v[MAX_ENV][192];
    size_t n_env;
    bool input_stdin;
    bool player_url;
    int media_fd, media_watch;
    AugmaMediaReader media_reader;
    bool resident;
    uint32_t resident_seq, resident_inflight;
    bool resident_pending;
    bool resident_inflight_stop;
    bool resident_need_stop;
    uint32_t formats;
    int32_t stop_timeout_ms;
    int32_t max_retries;

    /* Live process state */
    pid_t pid;
    int control_fd;
    int control_watch;
    AugmaCtlReader ctl_reader;
    uint32_t player_caps;
    bool hello_received;
    char impl_name[32];

    bool has_volume;
    uint8_t volume;
    bool muted;
    uint16_t gain_q15;

    int64_t clock_pts_us, clock_mono_us;
    int stderr_fd;
    int stderr_watch_id;
    char stderr_lines[4][128];
    size_t n_stderr_lines;
    char stderr_partial[128];
    size_t stderr_partial_len;

#ifdef AUGMA_HAVE_CURL
    AugmaStreamPump *pump;
#endif
    bool pump_threshold_met;
    bool pump_failed;
    AugmaError pump_err;

    AugmaPlayerStatus st;
    AugmaService cur_svc;
    AugmaStreamRequest cur_req;
    bool has_cur;

    /* Coalesced next request (waits until old child is fully reaped!) */
    bool has_queued;
    AugmaService queued_svc;
    AugmaStreamRequest queued_req;

    /* Chained stop callbacks (never overwritten, always drained before respawn) */
    StopCbSlot stop_cbs[MAX_STOP_CBS];
    size_t n_stop_cbs;

    int kill_timer_id;
    int alive_timer_id;
    int video_timer_id;
    int retry_timer_id;
    int retry_count;
    bool video_locked;
    bool no_video_alerted;
    bool intentional_stop;
} ExecPlayer;

static ExecPlayer *g_exec_players[8];

static void register_exec_player(ExecPlayer *p) {
    for (int i = 0; i < 8; i++) {
        if (!g_exec_players[i]) { g_exec_players[i] = p; return; }
    }
}

static void unregister_exec_player(ExecPlayer *p) {
    for (int i = 0; i < 8; i++) {
        if (g_exec_players[i] == p) { g_exec_players[i] = NULL; return; }
    }
}

static int make_pipe_cloexec(int fds[2]) {
#ifdef __linux__
    return pipe2(fds, O_CLOEXEC);
#else
    if (pipe(fds) != 0) return -1;
    for (int i = 0; i < 2; i++) {
        int fl = fcntl(fds[i], F_GETFD, 0);
        if (fl >= 0) fcntl(fds[i], F_SETFD, fl | FD_CLOEXEC);
    }
    return 0;
#endif
}

static void emit_state(ExecPlayer *p) {
    if (p->host && p->host->emit) {
        p->host->emit(p->host, AUGMA_EV_PLAYER_STATE, &p->st);
    }
}

static void send_cached_volume(ExecPlayer *p) {
    if (!p || !p->has_volume || p->control_fd < 0) return;
    if (p->hello_received && !(p->player_caps & AUGMA_CAP_VOLUME)) return;
    AugmaPctlVolume msg = {
        .volume = p->volume,
        .muted = p->muted ? 1u : 0u,
        .gain_q15 = p->gain_q15,
    };
    (void)augma_ctl_send(p->control_fd, AUGMA_PCTL_VOLUME, 0, &msg, sizeof(msg), NULL, 0);
}

static void drain_stop_cbs(ExecPlayer *p) {
    StopCbSlot local[MAX_STOP_CBS];
    size_t n = p->n_stop_cbs;
    if (n == 0) return;
    memcpy(local, p->stop_cbs, n * sizeof(StopCbSlot));
    p->n_stop_cbs = 0;
    for (size_t i = 0; i < n; i++) {
        if (local[i].cb) local[i].cb(local[i].ud);
    }
}

static void cancel_timers(ExecPlayer *p) {
    if (!p->host || !p->host->loop) return;
    if (p->kill_timer_id > 0) { augma_loop_cancel_timer(p->host->loop, p->kill_timer_id); p->kill_timer_id = 0; }
    if (p->alive_timer_id > 0) { augma_loop_cancel_timer(p->host->loop, p->alive_timer_id); p->alive_timer_id = 0; }
    if (p->video_timer_id > 0) { augma_loop_cancel_timer(p->host->loop, p->video_timer_id); p->video_timer_id = 0; }
    if (p->retry_timer_id > 0) { augma_loop_cancel_timer(p->host->loop, p->retry_timer_id); p->retry_timer_id = 0; }
}

static void close_stderr_watch(ExecPlayer *p) {
    if (p->stderr_watch_id > 0 && p->host && p->host->loop) {
        augma_loop_remove_fd(p->host->loop, p->stderr_watch_id);
        p->stderr_watch_id = 0;
    }
    if (p->stderr_fd >= 0) {
        close(p->stderr_fd);
        p->stderr_fd = -1;
    }
}

static void close_control(ExecPlayer *p) {
    if (p->control_watch > 0 && p->host && p->host->loop) {
        augma_loop_remove_fd(p->host->loop, p->control_watch);
        p->control_watch = 0;
    }
    if (p->control_fd >= 0) {
        close(p->control_fd);
        p->control_fd = -1;
    }
    augma_ctl_reader_reset(&p->ctl_reader);
    p->player_caps = 0;
    p->hello_received = false;
    p->impl_name[0] = '\0';
}

static void mark_video_locked(ExecPlayer *p) {
    if (p->video_locked) return;
    p->video_locked = true;
    if (p->video_timer_id > 0 && p->host && p->host->loop) {
        augma_loop_cancel_timer(p->host->loop, p->video_timer_id);
        p->video_timer_id = 0;
    }
    if ((p->no_video_alerted || (p->player_url && p->st.state == AUGMA_PLAYER_STARTING)) &&
        p->pid > 0 && !p->intentional_stop) {
        p->no_video_alerted = false;
        p->st.state = AUGMA_PLAYER_PLAYING;
        emit_state(p);
    }
}

static void on_video_timeout(void *ud) {
    ExecPlayer *p = ud;
    p->video_timer_id = 0;
    if (p->pid <= 0 || p->intentional_stop || p->video_locked ||
        p->pump_failed || p->st.state == AUGMA_PLAYER_FAILED) return;
    p->no_video_alerted = true;
    AugmaError err;
    if (p->st.bytes_in > 0) {
        augma_error_set(&err, AUGMA_ERR_STREAM_OPEN,
                        _("player.video.not_detected"));
    } else {
        augma_error_set(&err, AUGMA_ERR_NO_SIGNAL, "no stream data");
    }
    AUGMA_WARN("exec-player", "no video lock after 6s (bytes_in=%llu) for service %llu",
               (unsigned long long)p->st.bytes_in, (unsigned long long)p->cur_svc.id);
    if (p->host && p->host->emit) {
        p->host->emit(p->host, AUGMA_EV_ERROR, &err);
    }
}

static void push_stderr_line(ExecPlayer *p, const char *line) {
    if (!line || !line[0]) return;
    AUGMA_DEBUG("player-stderr", "%s", line);
    if (!p->video_locked && strstr(line, "VIDEO_FIRST_FRAME")) {
        mark_video_locked(p);
    }
    if (p->n_stderr_lines < 4) {
        augma_strlcpy(p->stderr_lines[p->n_stderr_lines++], line, 128);
    } else {
        for (int i = 0; i < 3; i++) memcpy(p->stderr_lines[i], p->stderr_lines[i + 1], 128);
        augma_strlcpy(p->stderr_lines[3], line, 128);
    }
}

static void on_stderr_readable(void *ud, int fd, uint32_t revents) {
    ExecPlayer *p = ud;
    char buf[256];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\n' || c == '\r') {
                if (p->stderr_partial_len > 0) {
                    p->stderr_partial[p->stderr_partial_len] = '\0';
                    push_stderr_line(p, p->stderr_partial);
                    p->stderr_partial_len = 0;
                }
            } else if (p->stderr_partial_len < sizeof(p->stderr_partial) - 1) {
                p->stderr_partial[p->stderr_partial_len++] = c;
            }
        }
    }
    if ((n == 0) || (revents & AUGMA_IO_ERR)) {
        close_stderr_watch(p);
    }
}

static void expand_arg(ExecPlayer *p, const char *tpl, const AugmaService *s,
                       const AugmaStreamRequest *req, char *out, size_t n) {
    size_t oi = 0;
    for (size_t i = 0; tpl[i] && oi + 1 < n; ) {
        if (tpl[i] == '$' && tpl[i + 1] == '{') {
            const char *end = strchr(tpl + i + 2, '}');
            if (end) {
                char var[48] = {0};
                size_t vlen = (size_t)(end - (tpl + i + 2));
                if (vlen >= sizeof(var)) vlen = sizeof(var) - 1;
                memcpy(var, tpl + i + 2, vlen);

                char val[384] = {0};
                if (strcmp(var, "url") == 0) augma_strlcpy(val, req->url, sizeof(val));
                else if (strcmp(var, "format") == 0) augma_strlcpy(val, req->format == AUGMA_FMT_TLV ? "tlv" : "ts", sizeof(val));
                else if (strcmp(var, "service_id") == 0) snprintf(val, sizeof(val), "%u", (unsigned)s->service_id);
                else if (strcmp(var, "network_id") == 0) snprintf(val, sizeof(val), "%u", (unsigned)s->network_id);
                else if (strcmp(var, "channel_type") == 0) augma_strlcpy(val, s->type, sizeof(val));
                else if (strcmp(var, "channel") == 0) augma_strlcpy(val, s->channel, sizeof(val));
                else if (strcmp(var, "channel_spec") == 0) augma_strlcpy(val, req->channel_spec, sizeof(val));
                else if (p->has_hooks && p->hooks.expand) {
                    p->hooks.expand(p->hooks.ud, var, val, sizeof(val));
                }

                for (size_t k = 0; val[k] && oi + 1 < n; k++) out[oi++] = val[k];
                i = (size_t)(end - tpl) + 1;
                continue;
            }
        }
        out[oi++] = tpl[i++];
    }
    out[oi] = '\0';
}

static void spawn_child(ExecPlayer *p);
static int resident_start_stream(ExecPlayer *p);
static void resident_dispatch(ExecPlayer *p);

static void on_alive_timer(void *ud) {
    ExecPlayer *p = ud;
    p->alive_timer_id = 0;
    if (p->pid > 0 && p->st.state == AUGMA_PLAYER_STARTING) {
        if (!p->player_url && (!p->input_stdin || p->pump_threshold_met)) {
            p->st.state = AUGMA_PLAYER_PLAYING;
            p->retry_count = 0;
            emit_state(p);
        }
    }
}

#ifdef AUGMA_HAVE_CURL
static void on_pump_progress(void *ud, uint64_t bytes_in) {
    ExecPlayer *p = ud;
    p->st.bytes_in = bytes_in;
    if (bytes_in >= 188 * 1024) {
        p->pump_threshold_met = true;
        if (p->pid > 0 && p->st.state == AUGMA_PLAYER_STARTING && p->alive_timer_id == 0) {
            p->st.state = AUGMA_PLAYER_PLAYING;
            p->retry_count = 0;
            emit_state(p);
        }
    }
}

static void on_kill_timeout(void *ud);

static void on_pump_done(void *ud, bool ok, const AugmaError *err) {
    ExecPlayer *p = ud;
    if (!ok && err && !p->intentional_stop) {
        p->pump_failed = true;
        p->pump_err = *err;
        AUGMA_WARN("exec-player", "stream pump failed: %s (%s)", err->code, err->detail);
        if (p->pid > 0) {
            kill(-p->pid, SIGTERM);
            if (p->kill_timer_id == 0 && p->host && p->host->loop) {
                int32_t to = p->stop_timeout_ms > 0 ? p->stop_timeout_ms : 3000;
                p->kill_timer_id = augma_loop_add_timer(p->host->loop, (uint32_t)to, false, on_kill_timeout, p);
            }
        }
    }
}
#endif

static void on_retry_timer(void *ud) {
    ExecPlayer *p = ud;
    p->retry_timer_id = 0;
    if (p->has_cur && p->pid <= 0) {
        AUGMA_INFO("exec-player", "restarting player (attempt %d/%d)", p->retry_count, p->max_retries);
        spawn_child(p);
    }
}

static void on_kill_timeout(void *ud) {
    ExecPlayer *p = ud;
    p->kill_timer_id = 0;
    if (p->pid > 0) {
        AUGMA_WARN("exec-player", "player pid %d did not exit on SIGTERM; sending SIGKILL", (int)p->pid);
        kill(-p->pid, SIGKILL);
    }
}

static void initiate_stop(ExecPlayer *p) {
    cancel_timers(p);
    p->intentional_stop = true;
    p->st.state = AUGMA_PLAYER_STOPPING;
    emit_state(p);

    if (p->pid > 0) {
        kill(-p->pid, SIGTERM);
        int32_t to = p->stop_timeout_ms > 0 ? p->stop_timeout_ms : 3000;
        if (p->host && p->host->loop) {
            p->kill_timer_id = augma_loop_add_timer(p->host->loop, (uint32_t)to, false, on_kill_timeout, p);
        }
    }

#ifdef AUGMA_HAVE_CURL
    if (p->pump) {
        augma_pump_cancel(p->pump);
        p->pump = NULL;
    }
#endif
}

static void close_media(ExecPlayer *p) {
    if (p->media_watch > 0 && p->host && p->host->loop) augma_loop_remove_fd(p->host->loop, p->media_watch);
    if (p->media_fd >= 0) close(p->media_fd);
    p->media_watch = 0;
    p->media_fd = -1;
    augma_media_reader_reset(&p->media_reader);
}

static void media_readable(void *ud, int fd, uint32_t events) {
    ExecPlayer *p = ud;
    (void)events;
    if (!augma_media_reader_read(&p->media_reader, fd, p->host)) close_media(p);
}

static void handle_child_reaped(ExecPlayer *p, int wstatus) {
    close_media(p);
    p->pid = -1;
    p->resident_inflight = 0;
    p->resident_pending = false;
    close_control(p);
    p->clock_mono_us = 0;
    cancel_timers(p);
    close_stderr_watch(p);
#ifdef AUGMA_HAVE_CURL
    if (p->pump) {
        augma_pump_cancel(p->pump);
        p->pump = NULL;
    }
#endif

    drain_stop_cbs(p);

    if (p->has_queued) {
        p->cur_svc = p->queued_svc;
        p->cur_req = p->queued_req;
        p->has_cur = true;
        p->has_queued = false;
        p->retry_count = 0;
        spawn_child(p);
        return;
    }

    if (p->intentional_stop) {
        p->intentional_stop = false;
        p->st.state = AUGMA_PLAYER_IDLE;
        p->st.service = 0;
        emit_state(p);
        return;
    }

    if (!p->pump_failed && p->retry_count < p->max_retries && p->has_cur && p->host && p->host->loop) {
        static const uint32_t BACKOFF[2] = { 1000, 3000 };
        uint32_t delay = BACKOFF[p->retry_count < 2 ? p->retry_count : 1];
        p->retry_count++;
        p->st.state = AUGMA_PLAYER_STARTING;
        emit_state(p);
        p->retry_timer_id = augma_loop_add_timer(p->host->loop, delay, false, on_retry_timer, p);
        return;
    }

    p->st.state = AUGMA_PLAYER_FAILED;
    if (p->pump_failed) {
        p->st.error = p->pump_err;
    } else {
        const char *last_err = (p->n_stderr_lines > 0) ? p->stderr_lines[p->n_stderr_lines - 1] : "no stderr";
        int code = WIFEXITED(wstatus) ? WEXITSTATUS(wstatus)
                 : (WIFSIGNALED(wstatus) ? (128 + WTERMSIG(wstatus)) : -1);
        augma_error_set(&p->st.error, AUGMA_ERR_PLAYER_EXIT, "exit %d: %s", code, last_err);
    }
    emit_state(p);
    if (p->host && p->host->emit) {
        p->host->emit(p->host, AUGMA_EV_ERROR, &p->st.error);
    }
}

static void on_sigchld(void *ud) {
    (void)ud;
    for (int i = 0; i < 8; i++) {
        ExecPlayer *p = g_exec_players[i];
        if (!p || p->pid <= 0) continue;
        int wstatus = 0;
        pid_t r = waitpid(p->pid, &wstatus, WNOHANG);
        if (r == p->pid) {
            handle_child_reaped(p, wstatus);
        }
    }
}

static void handle_ctl_frame(ExecPlayer *p, const AugmaCtlFrame *frame) {
    const uint32_t seq = frame->hdr.seq;
    const uint32_t size = frame->hdr.size;

    switch (frame->hdr.type) {
    case AUGMA_PCTL_HELLO: {
        if (size != sizeof(AugmaPctlHello)) break;
        AugmaPctlHello hello;
        memcpy(&hello, frame->payload, sizeof(hello));
        hello.impl_name[sizeof(hello.impl_name) - 1] = '\0';
        p->player_caps = hello.caps;
        p->hello_received = true;
        augma_strlcpy(p->impl_name, hello.impl_name, sizeof(p->impl_name));
        AUGMA_INFO("exec-player", "hello from '%s' caps=0x%x", p->impl_name, p->player_caps);
        send_cached_volume(p);
        break;
    }

    case AUGMA_PCTL_READY:
        if (!p->resident || seq != p->resident_inflight) break;
        {
            bool stopped = p->resident_inflight_stop;
            p->resident_inflight = 0;
            if (stopped && !p->has_cur) {
                p->st.state = AUGMA_PLAYER_IDLE;
                p->st.service = 0;
                emit_state(p);
            }
            if (stopped) drain_stop_cbs(p);
            if (p->resident_pending && !p->resident_inflight) resident_dispatch(p);
        }
        break;

    case AUGMA_PCTL_BYTES:
        if (size != sizeof(uint64_t)) break;
        if (p->has_cur && (!p->resident || (seq == p->resident_seq && !p->resident_pending))) {
            uint64_t bytes = 0;
            memcpy(&bytes, frame->payload, sizeof(bytes));
            p->st.bytes_in = bytes;
        }
        break;

    case AUGMA_PCTL_STREAM_ERROR: {
        if (size != sizeof(AugmaPctlError)) break;
        if (!p->has_cur || (p->resident && (seq != p->resident_seq || p->resident_pending))) break;
        AugmaPctlError pe;
        memcpy(&pe, frame->payload, sizeof(pe));
        pe.code[sizeof(pe.code) - 1] = '\0';
        pe.detail[sizeof(pe.detail) - 1] = '\0';
        const char *code = pe.code[0] ? pe.code : AUGMA_ERR_STREAM_OPEN;
        if (strcmp(code, AUGMA_ERR_STREAM_OPEN) == 0 && p->st.bytes_in == 0 &&
            (strstr(pe.detail, "timeout") || strstr(pe.detail, "timed out") || strstr(pe.detail, "empty"))) {
            code = AUGMA_ERR_NO_SIGNAL;
        }
        augma_error_set(&p->st.error, code, "%s", pe.detail);
        cancel_timers(p);
        p->st.state = AUGMA_PLAYER_FAILED;
        emit_state(p);
        if (p->host && p->host->emit) p->host->emit(p->host, AUGMA_EV_ERROR, &p->st.error);
        break;
    }

    case AUGMA_PCTL_SESSION_ERROR: {
        if (!p->has_cur || (p->resident && (seq != p->resident_seq || p->resident_pending))) break;
        if (p->st.state == AUGMA_PLAYER_FAILED) break;
        if (size == sizeof(AugmaPctlError)) {
            AugmaPctlError pe;
            memcpy(&pe, frame->payload, sizeof(pe));
            pe.code[sizeof(pe.code) - 1] = '\0';
            pe.detail[sizeof(pe.detail) - 1] = '\0';
            augma_error_set(&p->st.error, pe.code[0] ? pe.code : AUGMA_ERR_PLAYER_EXIT,
                            "%s", pe.detail[0] ? pe.detail : "player session failed");
        } else {
            augma_error_set(&p->st.error, AUGMA_ERR_PLAYER_EXIT, "player session %u failed", seq);
        }
        cancel_timers(p);
        p->st.state = AUGMA_PLAYER_FAILED;
        emit_state(p);
        if (p->host && p->host->emit) p->host->emit(p->host, AUGMA_EV_ERROR, &p->st.error);
        break;
    }

    case AUGMA_PCTL_VIDEO_STALLED:
        if (!p->has_cur || (p->resident && (seq != p->resident_seq || p->resident_inflight || p->resident_pending))) break;
        p->st.state = AUGMA_PLAYER_STALLED;
        emit_state(p);
        break;

    case AUGMA_PCTL_VIDEO_RESUMED:
        if (!p->has_cur || (p->resident && (seq != p->resident_seq || p->resident_inflight || p->resident_pending))) break;
        p->st.state = AUGMA_PLAYER_PLAYING;
        emit_state(p);
        break;

    case AUGMA_PCTL_FIRST_FRAME:
        if (p->resident && (seq != p->resident_seq || p->resident_inflight || p->resident_pending || !p->has_cur)) break;
        if (p->st.state == AUGMA_PLAYER_STALLED) {
            p->st.state = AUGMA_PLAYER_PLAYING;
            emit_state(p);
        }
        mark_video_locked(p);
        break;

    case AUGMA_PCTL_CLOCK: {
        if (size != sizeof(AugmaPctlClock)) break;
        if (p->resident && (seq != p->resident_seq || p->resident_inflight || p->resident_pending || !p->has_cur)) break;
        AugmaPctlClock clk;
        memcpy(&clk, frame->payload, sizeof(clk));
        p->clock_pts_us = clk.pts_us;
        p->clock_mono_us = clk.mono_us;
        mark_video_locked(p);
        break;
    }

    case AUGMA_PCTL_AUDIO_STATUS: {
        if (size != sizeof(AugmaPctlAudioStatus)) break;
        AugmaPctlAudioStatus st;
        memcpy(&st, frame->payload, sizeof(st));
        if (p->host && p->host->emit) {
            AugmaAudioTrackStatus track = { .index = st.index, .count = st.count };
            p->host->emit(p->host, AUGMA_EV_AUDIO_TRACK, &track);
        }
        break;
    }

    case AUGMA_PCTL_AUDIO_MONO: {
        if (size != sizeof(uint32_t)) break;
        uint32_t mode = 0;
        memcpy(&mode, frame->payload, sizeof(mode));
        if (p->host && p->host->emit) {
            unsigned int umode = mode;
            p->host->emit(p->host, AUGMA_EV_AUDIO_MONO, &umode);
        }
        break;
    }

    case AUGMA_PCTL_DESKTOP_CLOSED:
        AUGMA_INFO("exec-player", "desktop window closed by player");
        break;

    default:
        AUGMA_DEBUG("exec-player", "ignoring unknown control frame type=0x%04x size=%u",
                    frame->hdr.type, size);
        break;
    }
}

static void on_control_readable(void *ud, int fd, uint32_t events) {
    ExecPlayer *p = ud;
    (void)events;
    for (;;) {
        AugmaCtlFrame frame;
        int rc = augma_ctl_reader_step(&p->ctl_reader, fd, &frame);
        if (rc == 1) {
            handle_ctl_frame(p, &frame);
            augma_ctl_frame_close_fds(&frame);
            if (p->control_fd < 0) return;
        } else if (rc == 0) {
            return;
        } else {
            if (errno != 0) {
                AUGMA_WARN("exec-player", "control socket error: %s", strerror(errno));
            }
            close_control(p);
            return;
        }
    }
}

static void spawn_child(ExecPlayer *p) {
    if (p->argc_tpl == 0) return;

    int in_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    int control[2] = {-1, -1};
    if (make_pipe_cloexec(err_pipe) != 0) return;
    if (p->input_stdin && !p->resident && make_pipe_cloexec(in_pipe) != 0) {
        close(err_pipe[0]); close(err_pipe[1]);
        return;
    }
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, control) != 0) {
        close(err_pipe[0]); close(err_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        return;
    }

    char expanded[MAX_ARGV][384];
    char *argv_exec[MAX_ARGV + 1];
    for (size_t i = 0; i < p->argc_tpl; i++) {
        expand_arg(p, p->argv_tpl[i], &p->cur_svc, &p->cur_req, expanded[i], sizeof(expanded[i]));
        argv_exec[i] = expanded[i];
    }
    argv_exec[p->argc_tpl] = NULL;

    pid_t pid = fork();
    if (pid < 0) {
        close(control[0]); close(control[1]);
        close(err_pipe[0]); close(err_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        return;
    }

    if (pid == 0) {
        close(control[0]);
        char control_env[24];
        snprintf(control_env, sizeof(control_env), "%d", control[1]);
        setenv("AUGMA_CONTROL_FD", control_env, 1);
        setpgid(0, 0);
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, NULL);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT,  SIG_DFL);
        signal(SIGCHLD, SIG_DFL);

        if (p->input_stdin && !p->resident) {
            dup2(in_pipe[0], STDIN_FILENO);
            close(in_pipe[0]);
            close(in_pipe[1]);
        }
        dup2(err_pipe[1], STDERR_FILENO);
        close(err_pipe[0]);
        close(err_pipe[1]);

        for (size_t i = 0; i < p->n_env; i++) {
            setenv(p->env_k[i], p->env_v[i], 1);
        }
#ifdef __linux__
        (void)setpriority(PRIO_PROCESS, 0, 0);
        long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
        if (ncpu >= 2) {
            cpu_set_t set;
            CPU_ZERO(&set);
            for (long c = 1; c < ncpu && c < CPU_SETSIZE; c++) CPU_SET((int)c, &set);
            (void)sched_setaffinity(0, sizeof(set), &set);
        }
#endif
        execvp(argv_exec[0], argv_exec);
        fprintf(stderr, "execvp(%s): %s\n", argv_exec[0], strerror(errno));
        _exit(127);
    }

    /* Parent */
    close(control[1]);
    close_control(p);
    p->control_fd = control[0];
    fcntl(p->control_fd, F_SETFL, O_NONBLOCK);
    fcntl(p->control_fd, F_SETFD, FD_CLOEXEC);
    p->clock_mono_us = 0;
    if (p->host && p->host->loop) {
        p->control_watch = augma_loop_add_fd(p->host->loop, p->control_fd,
                                             AUGMA_IO_IN | AUGMA_IO_ERR, on_control_readable, p);
    }
    setpgid(pid, pid);
    close(err_pipe[1]);
    int fl = fcntl(err_pipe[0], F_GETFL, 0);
    if (fl >= 0) fcntl(err_pipe[0], F_SETFL, fl | O_NONBLOCK);
    p->stderr_fd = err_pipe[0];
    p->n_stderr_lines = 0;
    p->stderr_partial_len = 0;
    if (p->host && p->host->loop) {
        p->stderr_watch_id = augma_loop_add_fd(p->host->loop, p->stderr_fd,
                                               AUGMA_IO_IN | AUGMA_IO_ERR, on_stderr_readable, p);
    }

    p->pid = pid;
    p->intentional_stop = false;
    p->pump_threshold_met = false;
    p->pump_failed = false;
    p->video_locked = false;
    p->no_video_alerted = false;
    p->st.state = AUGMA_PLAYER_STARTING;
    p->st.service = p->cur_svc.id;
    p->st.since_ms = (int64_t)augma_monotonic_ms();
    p->st.bytes_in = 0;
    emit_state(p);

    /* Send cached initial volume immediately; will also be re-sent after HELLO. */
    send_cached_volume(p);

    if (p->resident) {
        p->resident_pending = true;
        resident_dispatch(p);
    } else if (p->input_stdin) {
        close(in_pipe[0]);
#ifdef AUGMA_HAVE_CURL
        AugmaPumpCallbacks pcbs = {
            .ud = p,
            .on_progress = on_pump_progress,
            .on_done = on_pump_done,
        };
        AugmaStreamTap taps[4];
        size_t n_taps = p->host->n_stream_taps;
        if (n_taps > 4) n_taps = 4;
        if (n_taps) memcpy(taps, p->host->stream_taps, n_taps * sizeof(*taps));
        if (p->host->prepare_stream)
            n_taps += p->host->prepare_stream(p->host, p->cur_svc.service_id, taps + n_taps, 4 - n_taps);
        p->pump = augma_pump_start(p->host->loop, &p->cur_req, in_pipe[1], &pcbs,
                                   taps, n_taps);
#else
        close(in_pipe[1]);
#endif
    }

    if (p->host && p->host->loop) {
        p->alive_timer_id = augma_loop_add_timer(p->host->loop, 1000, false, on_alive_timer, p);
        p->video_timer_id = augma_loop_add_timer(p->host->loop, 6000, false, on_video_timeout, p);
    }
    AUGMA_INFO("exec-player", "spawned pid=%d (%s) for service %llu",
               (int)pid, argv_exec[0], (unsigned long long)p->cur_svc.id);
}

static uint32_t exec_formats(AugmaPlayerBackend *b) {
    return ((ExecPlayer *)b)->formats;
}

static uint32_t exec_caps(AugmaPlayerBackend *b) {
    ExecPlayer *p = (ExecPlayer *)b;
    return (p && p->pid > 0 && p->control_fd >= 0) ? p->player_caps : 0;
}

static int resident_start_stream(ExecPlayer *p) {
    if (p->control_fd < 0) return -1;
    uint8_t fmt = (p->cur_req.format == AUGMA_FMT_TLV) ? AUGMA_STREAM_FMT_TLV : AUGMA_STREAM_FMT_TS;

    if (p->player_url) {
        const AugmaStreamRequest *r = &p->cur_req;
        const char *hdrs[16];
        uint16_t n_hdrs = 0;
        bool has_agent = false;
        char ua_buf[96];

        for (size_t i = 0; i < r->n_headers && n_hdrs < 15; i++) {
            if (!strncasecmp(r->headers[i], "User-Agent:", 11)) has_agent = true;
            hdrs[n_hdrs++] = r->headers[i];
        }
        if (!has_agent) {
            snprintf(ua_buf, sizeof(ua_buf), "User-Agent: augma-osd/%s", AUGMA_VERSION);
            hdrs[n_hdrs++] = ua_buf;
        }

        int fds[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) return -1;
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);

        int rc = augma_pctl_send_play_url(p->control_fd, p->resident_inflight, fds[0],
                                          fmt, p->cur_svc.service_id,
                                          r->url, r->expect_content_type, hdrs, n_hdrs);
        close(fds[0]);
        if (rc != 0) {
            close(fds[1]);
            return -1;
        }

        p->media_fd = fds[1];
        if (p->host && p->host->begin_media_events) {
            p->host->begin_media_events(p->host, p->cur_svc.service_id);
        }
        p->media_watch = augma_loop_add_fd(p->host->loop, p->media_fd,
                                           AUGMA_IO_IN | AUGMA_IO_ERR, media_readable, p);
        if (p->media_watch <= 0) {
            close_media(p);
            return -1;
        }
        return 0;
    }

#ifdef AUGMA_HAVE_CURL
    int fds[2];
    if (make_pipe_cloexec(fds) != 0) return -1;
    AugmaPctlPlay play_msg = {
        .format = fmt,
        .service_id = p->cur_svc.service_id,
        .network_id = p->cur_svc.network_id,
    };
    int send_fds[1] = { fds[0] };
    int rc = augma_ctl_send(p->control_fd, AUGMA_PCTL_PLAY, p->resident_inflight,
                            &play_msg, sizeof(play_msg), send_fds, 1);
    close(fds[0]);
    if (rc != 0) {
        close(fds[1]);
        return -1;
    }

    AugmaPumpCallbacks pcbs = { .ud = p, .on_progress = on_pump_progress, .on_done = on_pump_done };
    AugmaStreamTap taps[4];
    size_t n = p->host->n_stream_taps;
    if (n > 4) n = 4;
    if (n) memcpy(taps, p->host->stream_taps, n * sizeof(*taps));
    if (p->host->prepare_stream)
        n += p->host->prepare_stream(p->host, p->cur_svc.service_id, taps + n, 4 - n);
    p->pump = augma_pump_start(p->host->loop, &p->cur_req, fds[1], &pcbs, taps, n);
    if (!p->pump) return -1;
    return 0;
#else
    return -1;
#endif
}

static void resident_dispatch(ExecPlayer *p) {
    if (p->resident_inflight || !p->resident_pending) return;
    p->resident_pending = false;
    p->resident_inflight = ++p->resident_seq;
    p->resident_inflight_stop = p->resident_need_stop;
    p->resident_need_stop = false;
    int rc;
    if (!p->resident_inflight_stop) {
        rc = resident_start_stream(p);
    } else {
        rc = augma_ctl_send(p->control_fd, AUGMA_PCTL_STOP, p->resident_inflight,
                            NULL, 0, NULL, 0);
        if (p->has_cur) p->resident_pending = true;
    }
    if (rc < 0) {
        p->resident_inflight = 0;
        p->pump_failed = true;
        augma_error_set(&p->pump_err, AUGMA_ERR_PLAYER_EXIT, "resident control or stream setup failed");
        if (p->pid > 0) kill(-p->pid, SIGTERM);
    }
}

static void exec_play(AugmaPlayerBackend *b, const AugmaService *s, const AugmaStreamRequest *req) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (!p || !s || !req) return;
    close_media(p);

    if (p->resident && p->pid > 0 && p->control_fd >= 0) {
#ifdef AUGMA_HAVE_CURL
        if (p->pump) { augma_pump_cancel(p->pump); p->pump = NULL; }
#endif
        cancel_timers(p);
        p->cur_svc = *s; p->cur_req = *req; p->has_cur = true;
        p->intentional_stop = false; p->clock_mono_us = 0;
        p->video_locked = false; p->pump_threshold_met = false; p->pump_failed = false;
        p->st.state = AUGMA_PLAYER_STARTING; p->st.service = s->id; p->st.bytes_in = 0;
        emit_state(p);
        p->resident_pending = true;
        resident_dispatch(p);
        if (p->host && p->host->loop) {
            p->alive_timer_id = augma_loop_add_timer(p->host->loop, 1000, false, on_alive_timer, p);
            p->video_timer_id = augma_loop_add_timer(p->host->loop, 6000, false, on_video_timeout, p);
        }
        return;
    }

    if (p->pid > 0) {
        p->queued_svc = *s;
        p->queued_req = *req;
        p->has_queued = true;
        if (p->st.state != AUGMA_PLAYER_STOPPING) {
            initiate_stop(p);
        }
        return;
    }

    cancel_timers(p);
    p->cur_svc = *s;
    p->cur_req = *req;
    p->has_cur = true;
    p->has_queued = false;
    p->retry_count = 0;
    spawn_child(p);
}

static void exec_stop(AugmaPlayerBackend *b, AugmaPlayerDoneCb cb, void *ud) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (!p) { if (cb) cb(ud); return; }
    p->has_queued = false;
    p->has_cur = false;
    close_media(p);
    if (p->resident && p->pid > 0 && p->control_fd >= 0) {
        if (cb && p->n_stop_cbs < MAX_STOP_CBS) p->stop_cbs[p->n_stop_cbs++] = (StopCbSlot){ .cb = cb, .ud = ud };
        cancel_timers(p);
#ifdef AUGMA_HAVE_CURL
        if (p->pump) { augma_pump_cancel(p->pump); p->pump = NULL; }
#endif
        p->st.state = AUGMA_PLAYER_STOPPING; p->clock_mono_us = 0; emit_state(p);
        p->resident_need_stop = true;
        p->resident_pending = true;
        resident_dispatch(p);
        return;
    }
    if (p->pid <= 0) {
        cancel_timers(p);
        p->st.state = AUGMA_PLAYER_IDLE;
        p->st.service = 0;
        emit_state(p);
        if (cb) cb(ud);
        return;
    }
    if (cb && p->n_stop_cbs < MAX_STOP_CBS) {
        p->stop_cbs[p->n_stop_cbs++] = (StopCbSlot){ .cb = cb, .ud = ud };
    }
    if (p->st.state != AUGMA_PLAYER_STOPPING) {
        initiate_stop(p);
    }
}

static void exec_status(AugmaPlayerBackend *b, AugmaPlayerStatus *out) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (out) *out = p->st;
}

static bool exec_clock(AugmaPlayerBackend *b, int64_t *pts_us) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (p->control_fd < 0 || !pts_us) return false;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    if (!p->clock_mono_us || now - p->clock_mono_us > 1000000) return false;
    *pts_us = p->clock_pts_us + now - p->clock_mono_us;
    return true;
}

static bool exec_audio_next(AugmaPlayerBackend *b) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (p->control_fd < 0 || !(p->player_caps & AUGMA_CAP_AUDIO_NEXT)) return false;
    return augma_ctl_send(p->control_fd, AUGMA_PCTL_AUDIO_NEXT,
                          p->resident ? p->resident_seq : 0, NULL, 0, NULL, 0) == 0;
}

static bool exec_set_video_rect(AugmaPlayerBackend *b, const AugmaVideoRectMsg *rect) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (!rect || p->control_fd < 0 || !(p->player_caps & AUGMA_CAP_VIDEO_RECT)) return false;
    return augma_ctl_send(p->control_fd, AUGMA_PCTL_VIDEO_RECT,
                          p->resident ? p->resident_seq : 0,
                          rect, sizeof(*rect), NULL, 0) == 0;
}

static bool exec_set_volume(AugmaPlayerBackend *b, uint8_t volume, bool muted, uint16_t gain_q15) {
    ExecPlayer *p = (ExecPlayer *)b;
    p->has_volume = true;
    p->volume = volume;
    p->muted = muted;
    p->gain_q15 = gain_q15;
    if (p->control_fd < 0) return true;
    if (p->hello_received && !(p->player_caps & AUGMA_CAP_VOLUME)) return false;
    AugmaPctlVolume msg = {
        .volume = volume,
        .muted = muted ? 1u : 0u,
        .gain_q15 = gain_q15,
    };
    return augma_ctl_send(p->control_fd, AUGMA_PCTL_VOLUME, 0, &msg, sizeof(msg), NULL, 0) == 0;
}

static bool exec_attach_feed(AugmaPlayerBackend *b, int feed_fd) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (feed_fd < 0 || p->control_fd < 0 || !(p->player_caps & AUGMA_CAP_DBCAST_FEED)) return false;
    int fds[1] = { feed_fd };
    return augma_ctl_send(p->control_fd, AUGMA_PCTL_FEED_ATTACH,
                          p->resident ? p->resident_seq : 0,
                          NULL, 0, fds, 1) == 0;
}

static bool exec_detach_feed(AugmaPlayerBackend *b) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (p->control_fd < 0 || !(p->player_caps & AUGMA_CAP_DBCAST_FEED)) return false;
    return augma_ctl_send(p->control_fd, AUGMA_PCTL_FEED_DETACH,
                          p->resident ? p->resident_seq : 0,
                          NULL, 0, NULL, 0) == 0;
}

static AugmaStreamFormat exec_stream_format(AugmaPlayerBackend *b) {
    return ((ExecPlayer *)b)->cur_req.format;
}

static const AugmaSettingsProvider *exec_settings(AugmaPlayerBackend *b) {
    ExecPlayer *p = (ExecPlayer *)b;
    return p->has_hooks ? p->hooks.settings : NULL;
}

static size_t exec_badges(AugmaPlayerBackend *b, AugmaBadge *out, size_t max) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (p->has_hooks && p->hooks.badges && p->st.state == AUGMA_PLAYER_PLAYING) {
        return p->hooks.badges(p->hooks.ud, p->cur_req.format, out, max);
    }
    return 0;
}

static void exec_destroy(AugmaPlayerBackend *b) {
    ExecPlayer *p = (ExecPlayer *)b;
    if (!p) return;
    cancel_timers(p);
    p->has_queued = false;
    p->n_stop_cbs = 0;
    if (p->pid > 0) {
        kill(-p->pid, SIGTERM);
    }
#ifdef AUGMA_HAVE_CURL
    if (p->pump) {
        augma_pump_cancel(p->pump);
        p->pump = NULL;
    }
#endif
    if (p->pid > 0) {
        uint64_t deadline = augma_monotonic_ms() + (uint64_t)(p->stop_timeout_ms > 0 ? p->stop_timeout_ms : 3000);
        while (augma_monotonic_ms() < deadline) {
            int wst = 0;
            if (waitpid(p->pid, &wst, WNOHANG) == p->pid) {
                p->pid = -1;
                break;
            }
            usleep(20000);
        }
        if (p->pid > 0) {
            kill(-p->pid, SIGKILL);
            waitpid(p->pid, NULL, 0);
            p->pid = -1;
        }
    }
    close_stderr_watch(p);
    close_control(p);
    augma_ctl_reader_destroy(&p->ctl_reader);
    unregister_exec_player(p);
    close_media(p);
    free(p);
}

static const AugmaPlayerBackendOps EXEC_OPS = {
    .name = "exec",
    .destroy = exec_destroy,
    .accepted_formats = exec_formats,
    .caps = exec_caps,
    .play = exec_play,
    .stop = exec_stop,
    .status = exec_status,
    .clock = exec_clock,
    .audio_next = exec_audio_next,
    .set_video_rect = exec_set_video_rect,
    .set_volume = exec_set_volume,
    .attach_feed = exec_attach_feed,
    .detach_feed = exec_detach_feed,
    .stream_format = exec_stream_format,
    .settings = exec_settings,
    .badges = exec_badges,
};

AugmaPlayerBackend *augma_exec_player_create(AugmaHost *h, struct json_object *cfg,
                                             const AugmaExecHooks *hooks, AugmaError *err) {
    const char *input = augma_json_get_str(cfg, "input", "stdin");
    bool is_stdin = (strcmp(input, "stdin") == 0);
#ifndef AUGMA_HAVE_CURL
    if (is_stdin) {
        if (err) augma_error_set(err, AUGMA_ERR_CONFIG, "exec input:stdin requires libcurl");
        return NULL;
    }
#endif
    struct json_object *argv = augma_json_get_arr(cfg, "argv");
    if (!argv || json_object_array_length(argv) == 0) {
        if (err) augma_error_set(err, AUGMA_ERR_CONFIG, "exec player missing argv[]");
        return NULL;
    }

    ExecPlayer *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->base.ops = &EXEC_OPS;
    p->host = h;
    if (hooks) { p->hooks = *hooks; p->has_hooks = true; }
    p->pid = -1;
    p->stderr_fd = -1;
    p->control_fd = -1;
    p->media_fd = -1;
    augma_ctl_reader_init(&p->ctl_reader);
    p->input_stdin = is_stdin;
    p->player_url = !strcmp(input, "player-url");
    p->resident = augma_json_get_bool(cfg, "resident", false);
    p->stop_timeout_ms = augma_json_get_int(cfg, "stop_timeout_ms", 3000);
    p->max_retries = augma_json_get_int(cfg, "restart_on_exit", 2);

    size_t n = json_object_array_length(argv);
    for (size_t i = 0; i < n && p->argc_tpl < MAX_ARGV; i++) {
        struct json_object *v = json_object_array_get_idx(argv, i);
        if (v) augma_strlcpy(p->argv_tpl[p->argc_tpl++], json_object_get_string(v), 192);
    }

    struct json_object *env = augma_json_get_obj(cfg, "env");
    if (env) {
        json_object_object_foreach(env, k, v) {
            if (p->n_env >= MAX_ENV) break;
            if (v && json_object_is_type(v, json_type_string)) {
                augma_strlcpy(p->env_k[p->n_env], k, 64);
                augma_strlcpy(p->env_v[p->n_env], json_object_get_string(v), 192);
                p->n_env++;
            }
        }
    }

    struct json_object *fmts = augma_json_get_arr(cfg, "formats");
    if (fmts) {
        size_t nf = json_object_array_length(fmts);
        for (size_t i = 0; i < nf; i++) {
            struct json_object *v = json_object_array_get_idx(fmts, i);
            const char *s = v ? json_object_get_string(v) : "";
            if (strcmp(s, "tlv") == 0) p->formats |= AUGMA_FMT_TLV;
            else if (strcmp(s, "ts") == 0) p->formats |= AUGMA_FMT_TS;
        }
    }
    if (p->formats == 0) p->formats = AUGMA_FMT_TS | AUGMA_FMT_TLV;

    register_exec_player(p);
    if (h && h->loop) {
        augma_loop_on_signal(h->loop, SIGCHLD, on_sigchld, NULL);
    }
    return &p->base;
}

static AugmaPlayerBackend *exec_create_plain(AugmaHost *h, struct json_object *cfg, AugmaError *err) {
    return augma_exec_player_create(h, cfg, NULL, err);
}

const AugmaPlayerBackendOps augma_player_exec = {
    .name = "exec",
    .create = exec_create_plain,
    .destroy = exec_destroy,
    .accepted_formats = exec_formats,
    .caps = exec_caps,
    .play = exec_play,
    .stop = exec_stop,
    .status = exec_status,
    .clock = exec_clock,
    .audio_next = exec_audio_next,
    .set_video_rect = exec_set_video_rect,
    .set_volume = exec_set_volume,
    .attach_feed = exec_attach_feed,
    .detach_feed = exec_detach_feed,
    .stream_format = exec_stream_format,
    .settings = exec_settings,
    .badges = exec_badges,
};
