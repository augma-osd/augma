#include "core/worker.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>

typedef struct JobNode {
    AugmaFn run;
    AugmaFn done;
    void *job;
    struct JobNode *next;
} JobNode;

struct AugmaWorker {
    AugmaLoop *loop;
    bool is_inline;
    bool stop;
    pthread_t thread;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    JobNode *head;
    JobNode *tail;
};

static void *worker_main(void *arg) {
    AugmaWorker *w = arg;
    for (;;) {
        pthread_mutex_lock(&w->mu);
        while (!w->stop && !w->head) {
            pthread_cond_wait(&w->cv, &w->mu);
        }
        if (w->stop && !w->head) {
            pthread_mutex_unlock(&w->mu);
            break;
        }
        JobNode *n = w->head;
        w->head = n->next;
        if (!w->head) w->tail = NULL;
        pthread_mutex_unlock(&w->mu);

        if (n->run) n->run(n->job);
        if (n->done && w->loop) {
            augma_loop_post(w->loop, n->done, n->job);
        }
        free(n);
    }
    return NULL;
}

AugmaWorker *augma_worker_new(AugmaLoop *l) {
    AugmaWorker *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->loop = l;
    w->is_inline = false;
    pthread_mutex_init(&w->mu, NULL);
    pthread_cond_init(&w->cv, NULL);
    if (pthread_create(&w->thread, NULL, worker_main, w) != 0) {
        pthread_cond_destroy(&w->cv);
        pthread_mutex_destroy(&w->mu);
        free(w);
        return NULL;
    }
    return w;
}

AugmaWorker *augma_worker_new_inline(AugmaLoop *l) {
    AugmaWorker *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->loop = l;
    w->is_inline = true;
    return w;
}

void augma_worker_free(AugmaWorker *w) {
    if (!w) return;
    if (!w->is_inline) {
        pthread_mutex_lock(&w->mu);
        w->stop = true;
        pthread_cond_broadcast(&w->cv);
        pthread_mutex_unlock(&w->mu);
        pthread_join(w->thread, NULL);
        pthread_cond_destroy(&w->cv);
        pthread_mutex_destroy(&w->mu);
    }
    free(w);
}

void augma_worker_submit(AugmaWorker *w, AugmaFn run, AugmaFn done, void *job) {
    if (!w) return;
    if (w->is_inline) {
        if (run) run(job);
        if (done) done(job);
        return;
    }
    JobNode *n = malloc(sizeof(*n));
    if (!n) return;
    n->run = run;
    n->done = done;
    n->job = job;
    n->next = NULL;

    pthread_mutex_lock(&w->mu);
    if (w->tail) {
        w->tail->next = n;
        w->tail = n;
    } else {
        w->head = w->tail = n;
    }
    pthread_cond_signal(&w->cv);
    pthread_mutex_unlock(&w->mu);
}
