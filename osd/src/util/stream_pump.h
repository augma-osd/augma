#pragma once
#include "backend/tv/tv.h"
#include "core/loop.h"
#include "plugin/overlay.h"

typedef struct AugmaStreamPump AugmaStreamPump;

typedef struct {
    void *ud;
    void (*on_progress)(void *ud, uint64_t bytes_in);
    void (*on_done)(void *ud, bool ok, const AugmaError *err);
} AugmaPumpCallbacks;

/* Starts a background curl pump that takes ownership of write_fd (only the pump
   thread closes write_fd). Non-blocking cancellation via augma_pump_cancel();
   the pump frees itself safely on the loop thread after all queued callbacks drain. */
AugmaStreamPump *augma_pump_start(AugmaLoop *loop, const AugmaStreamRequest *req,
                                  int write_fd, const AugmaPumpCallbacks *cbs,
                                  const AugmaStreamTap *taps, size_t n_taps);
void             augma_pump_cancel(AugmaStreamPump *p);
