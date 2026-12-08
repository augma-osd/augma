#pragma once
#include "backend/player/router.h"
#include "core/loop.h"
#include "core/types.h"
#include <augma/protocol/ctl.h>
#include <augma/protocol/dbcast_ctl.h>

struct json_object;

typedef struct {
    void *ud;
    void (*on_ready)(void *ud);
    void (*on_video_rect)(void *ud, const AugmaVideoRectMsg *rect);
    void (*on_exited)(void *ud, AugmaDbExitReason reason, bool unexpected);
} AugmaDbCallbacks;

typedef struct AugmaDataBroadcastBackend {
    const struct AugmaDataBroadcastBackendOps *ops;
} AugmaDataBroadcastBackend;

typedef struct AugmaDataBroadcastBackendOps {
    const char *name;
    bool (*is_supported)(AugmaDataBroadcastBackend *db);
    bool (*is_active)(AugmaDataBroadcastBackend *db);
    bool (*open)(AugmaDataBroadcastBackend *db, const AugmaDbctlOpen *open_msg,
                 AugmaPlayerRouter *router, AugmaError *err);
    bool (*send_key)(AugmaDataBroadcastBackend *db, AugmaDbKey key);
    void (*close)(AugmaDataBroadcastBackend *db);
    void (*destroy)(AugmaDataBroadcastBackend *db);
} AugmaDataBroadcastBackendOps;

AugmaDataBroadcastBackend *augma_databroadcast_none_create(void);
AugmaDataBroadcastBackend *augma_databroadcast_unix_ctl_create(
    AugmaLoop *loop, struct json_object *cfg, const AugmaDbCallbacks *cbs);

AugmaDataBroadcastBackend *augma_databroadcast_create(
    AugmaLoop *loop, struct json_object *cfg, const AugmaDbCallbacks *cbs);

bool augma_action_to_db_key(AugmaAction a, AugmaDbKey *out);

static inline bool augma_databroadcast_supported(AugmaDataBroadcastBackend *db) {
    return db && db->ops && db->ops->is_supported && db->ops->is_supported(db);
}

static inline bool augma_databroadcast_active(AugmaDataBroadcastBackend *db) {
    return db && db->ops && db->ops->is_active && db->ops->is_active(db);
}

static inline bool augma_databroadcast_open(AugmaDataBroadcastBackend *db,
                                            const AugmaDbctlOpen *open_msg,
                                            AugmaPlayerRouter *router,
                                            AugmaError *err) {
    if (!db || !db->ops || !db->ops->open) return false;
    return db->ops->open(db, open_msg, router, err);
}

static inline bool augma_databroadcast_send_key(AugmaDataBroadcastBackend *db, AugmaDbKey key) {
    if (!db || !db->ops || !db->ops->send_key) return false;
    return db->ops->send_key(db, key);
}

static inline void augma_databroadcast_close(AugmaDataBroadcastBackend *db) {
    if (db && db->ops && db->ops->close) db->ops->close(db);
}

static inline void augma_databroadcast_destroy(AugmaDataBroadcastBackend *db) {
    if (db && db->ops && db->ops->destroy) db->ops->destroy(db);
}
