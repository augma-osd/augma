#pragma once
#include <stdbool.h>

typedef enum {
    AUGMA_LOG_ERROR = 0,
    AUGMA_LOG_WARN,
    AUGMA_LOG_INFO,
    AUGMA_LOG_DEBUG,
} AugmaLogLevel;

void augma_log_set_verbose(bool verbose);
bool augma_log_is_verbose(void);
void augma_log(AugmaLogLevel level, const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#define AUGMA_ERR(tag, ...)   augma_log(AUGMA_LOG_ERROR, tag, __VA_ARGS__)
#define AUGMA_WARN(tag, ...)  augma_log(AUGMA_LOG_WARN,  tag, __VA_ARGS__)
#define AUGMA_INFO(tag, ...)  augma_log(AUGMA_LOG_INFO,  tag, __VA_ARGS__)
#define AUGMA_DEBUG(tag, ...) augma_log(AUGMA_LOG_DEBUG, tag, __VA_ARGS__)
