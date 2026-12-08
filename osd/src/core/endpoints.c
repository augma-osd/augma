#include "core/endpoints.h"
#include "core/tuner_hotplug.h"
#include "util/json_util.h"
#include <stdio.h>
#include <string.h>

bool augma_endpoints_load(AugmaConfig *cfg) {
    if (!cfg) return false;
    struct json_object *root = json_object_from_file("/var/lib/augma/mirakc/sources.json");
    if (!root) return false;
    struct json_object *items = augma_json_get_arr(root, "remote-sources");
    for (size_t i = 0; i < cfg->n_endpoints; i++) {
        if (!strcmp(cfg->endpoints[i].name, "local")) { cfg->endpoints[0] = cfg->endpoints[i]; break; }
    }
    cfg->n_endpoints = 1;
    augma_strlcpy(cfg->endpoints[0].name, "local", sizeof(cfg->endpoints[0].name));
    for (size_t i = 0; items && i < json_object_array_length(items) && cfg->n_endpoints < AUGMA_MAX_ENDPOINTS; i++) {
        struct json_object *item = json_object_array_get_idx(items, i), *v, *limits;
        AugmaTvEndpoint *ep = &cfg->endpoints[cfg->n_endpoints++];
        memset(ep, 0, sizeof(*ep));
        augma_strlcpy(ep->name, augma_json_get_str(item, "id", ""), sizeof(ep->name));
        augma_strlcpy(ep->url, augma_json_get_str(item, "url", ""), sizeof(ep->url));
        ep->decoded = true;
        ep->gr = ep->bs_cs = ep->bs4k = -1;
        if (json_object_object_get_ex(item, "decoded", &v)) ep->decoded = json_object_get_boolean(v);
        if (json_object_object_get_ex(item, "stream-format", &v)) ep->stream_tlv = !strcmp(json_object_get_string(v), "tlv");
        if (json_object_object_get_ex(item, "tuner-enabled", &v)) ep->tuner_enabled = json_object_get_boolean(v);
        if (json_object_object_get_ex(item, "limits", &limits)) {
            if (json_object_object_get_ex(limits, "gr", &v)) ep->gr = json_object_get_int(v);
            if (json_object_object_get_ex(limits, "bs-cs", &v)) ep->bs_cs = json_object_get_int(v);
            if (json_object_object_get_ex(limits, "bs4k", &v)) ep->bs4k = json_object_get_int(v);
        }
    }
    json_object_put(root);
    return true;
}

bool augma_endpoints_save(const AugmaConfig *cfg) {
    struct json_object *items = json_object_new_array();
    for (size_t i = 1; i < cfg->n_endpoints; i++) {
        const AugmaTvEndpoint *ep = &cfg->endpoints[i];
        struct json_object *item = json_object_new_object(), *limits = json_object_new_object();
        json_object_object_add(item, "id", json_object_new_string(ep->name));
        json_object_object_add(item, "url", json_object_new_string(ep->url));
        json_object_object_add(item, "decoded", json_object_new_boolean(ep->decoded));
        json_object_object_add(item, "stream-format", json_object_new_string(ep->stream_tlv ? "tlv" : "ts"));
        json_object_object_add(item, "tuner-enabled", json_object_new_boolean(ep->tuner_enabled));
        if (ep->gr >= 0) json_object_object_add(limits, "gr", json_object_new_int(ep->gr));
        if (ep->bs_cs >= 0) json_object_object_add(limits, "bs-cs", json_object_new_int(ep->bs_cs));
        if (ep->bs4k >= 0) json_object_object_add(limits, "bs4k", json_object_new_int(ep->bs4k));
        json_object_object_add(item, "limits", limits);
        json_object_array_add(items, item);
    }
    char error[256] = {0};
    bool ok = augma_tuner_config_upsert("sources", json_object_to_json_string(items), "", "", error, sizeof(error));
    json_object_put(items);
    return ok;
}
