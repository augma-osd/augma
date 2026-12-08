#include "backend/databroadcast/databroadcast.h"
#include "util/json_util.h"
#include <stdlib.h>
#include <string.h>

static bool none_is_supported(AugmaDataBroadcastBackend *db) {
    (void)db;
    return false;
}

static bool none_is_active(AugmaDataBroadcastBackend *db) {
    (void)db;
    return false;
}

static bool none_open(AugmaDataBroadcastBackend *db, const AugmaDbctlOpen *open_msg,
                      AugmaPlayerRouter *router, AugmaError *err) {
    (void)db; (void)open_msg; (void)router;
    if (err) {
        augma_error_set(err, AUGMA_ERR_DBCAST_UNAVAILABLE, "databroadcast disabled");
    }
    return false;
}

static bool none_send_key(AugmaDataBroadcastBackend *db, AugmaDbKey key) {
    (void)db; (void)key;
    return false;
}

static void none_close(AugmaDataBroadcastBackend *db) {
    (void)db;
}

static void none_destroy(AugmaDataBroadcastBackend *db) {
    free(db);
}

static const AugmaDataBroadcastBackendOps NONE_OPS = {
    .name = "none",
    .is_supported = none_is_supported,
    .is_active = none_is_active,
    .open = none_open,
    .send_key = none_send_key,
    .close = none_close,
    .destroy = none_destroy,
};

AugmaDataBroadcastBackend *augma_databroadcast_none_create(void) {
    AugmaDataBroadcastBackend *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->ops = &NONE_OPS;
    return db;
}

AugmaDataBroadcastBackend *augma_databroadcast_create(
    AugmaLoop *loop, struct json_object *cfg, const AugmaDbCallbacks *cbs) {
    const char *adapter = augma_json_get_str(cfg, "adapter", "auto");
    if (adapter && strcmp(adapter, "none") == 0) {
        return augma_databroadcast_none_create();
    }
    return augma_databroadcast_unix_ctl_create(loop, cfg, cbs);
}

bool augma_action_to_db_key(AugmaAction a, AugmaDbKey *out) {
    AugmaDbKey k;
    switch (a) {
    case ACT_UP:           k = AUGMA_DB_KEY_UP;     break;
    case ACT_DOWN:         k = AUGMA_DB_KEY_DOWN;   break;
    case ACT_LEFT:         k = AUGMA_DB_KEY_LEFT;   break;
    case ACT_RIGHT:        k = AUGMA_DB_KEY_RIGHT;  break;
    case ACT_OK:           k = AUGMA_DB_KEY_ENTER;  break;
    case ACT_BACK:         k = AUGMA_DB_KEY_BACK;   break;
    case ACT_DATA:         k = AUGMA_DB_KEY_DATA;   break;
    case ACT_COLOR_BLUE:   k = AUGMA_DB_KEY_BLUE;   break;
    case ACT_COLOR_RED:    k = AUGMA_DB_KEY_RED;    break;
    case ACT_COLOR_GREEN:  k = AUGMA_DB_KEY_GREEN;  break;
    case ACT_COLOR_YELLOW: k = AUGMA_DB_KEY_YELLOW; break;
    case ACT_DIGIT_0:      k = AUGMA_DB_KEY_0;      break;
    case ACT_DIGIT_1:      k = AUGMA_DB_KEY_1;      break;
    case ACT_DIGIT_2:      k = AUGMA_DB_KEY_2;      break;
    case ACT_DIGIT_3:      k = AUGMA_DB_KEY_3;      break;
    case ACT_DIGIT_4:      k = AUGMA_DB_KEY_4;      break;
    case ACT_DIGIT_5:      k = AUGMA_DB_KEY_5;      break;
    case ACT_DIGIT_6:      k = AUGMA_DB_KEY_6;      break;
    case ACT_DIGIT_7:      k = AUGMA_DB_KEY_7;      break;
    case ACT_DIGIT_8:      k = AUGMA_DB_KEY_8;      break;
    case ACT_DIGIT_9:      k = AUGMA_DB_KEY_9;      break;
    case ACT_DIGIT_11:     k = AUGMA_DB_KEY_11;     break;
    case ACT_DIGIT_12:     k = AUGMA_DB_KEY_12;     break;
    default:               return false;
    }
    if (out) *out = k;
    return true;
}
