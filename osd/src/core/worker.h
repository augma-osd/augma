#pragma once
#include "core/loop.h"

typedef struct AugmaWorker AugmaWorker;

AugmaWorker *augma_worker_new(AugmaLoop *l);
AugmaWorker *augma_worker_new_inline(AugmaLoop *l);
void         augma_worker_free(AugmaWorker *w);
void         augma_worker_submit(AugmaWorker *w, AugmaFn run, AugmaFn done, void *job);
