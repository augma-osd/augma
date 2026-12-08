#include "core/log.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static bool g_verbose = false;

void augma_log_set_verbose(bool verbose) {
    g_verbose = verbose;
}

bool augma_log_is_verbose(void) {
    return g_verbose;
}

void augma_log(AugmaLogLevel level, const char *tag, const char *fmt, ...) {
    if (level == AUGMA_LOG_DEBUG && !g_verbose) return;
    static const char *const LVL[] = { "ERROR", "WARN", "INFO", "DEBUG" };
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    fprintf(stderr, "%02d:%02d:%02d.%03ld %-5s [%s] ",
            tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000L,
            LVL[level], tag ? tag : "augma");
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
