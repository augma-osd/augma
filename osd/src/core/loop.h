#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct AugmaLoop AugmaLoop;

enum {
    AUGMA_IO_IN  = 1u << 0,
    AUGMA_IO_OUT = 1u << 1,
    AUGMA_IO_ERR = 1u << 2,
    AUGMA_IO_PRI = 1u << 3,
};

typedef void (*AugmaFdCb)(void *ud, int fd, uint32_t revents);
typedef void (*AugmaFn)(void *ud);

AugmaLoop *augma_loop_new(void);
void       augma_loop_free(AugmaLoop *l);
int        augma_loop_add_fd(AugmaLoop *l, int fd, uint32_t events, AugmaFdCb cb, void *ud);
void       augma_loop_set_fd_events(AugmaLoop *l, int id, uint32_t events);
void       augma_loop_remove_fd(AugmaLoop *l, int id);
int        augma_loop_add_timer(AugmaLoop *l, uint32_t ms, bool repeat, AugmaFn cb, void *ud);
void       augma_loop_cancel_timer(AugmaLoop *l, int id);
void       augma_loop_post(AugmaLoop *l, AugmaFn fn, void *ud);
void       augma_loop_on_signal(AugmaLoop *l, int signo, AugmaFn fn, void *ud);
bool       augma_loop_iterate(AugmaLoop *l, int timeout_ms);
int        augma_loop_run(AugmaLoop *l);
void       augma_loop_quit(AugmaLoop *l);

uint64_t   augma_monotonic_ms(void);
int64_t    augma_wall_ms(void);
void       augma_wall_set_fixed(int64_t ms_or_neg1);
