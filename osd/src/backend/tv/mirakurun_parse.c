#include "backend/tv/tv.h"
#include "util/json_util.h"
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint16_t network_id;
    AugmaStreamFormat fmt;
} StreamIdEntry;

typedef struct {
    char type[8];
    int order;
} BandOrder;

typedef struct {
    BandOrder bands[12];
    size_t n_bands;
} SortCtx;

static SortCtx g_sort_ctx;

static int band_rank(const char *type) {
    for (size_t i = 0; i < g_sort_ctx.n_bands; i++) {
        if (strcmp(g_sort_ctx.bands[i].type, type) == 0) return g_sort_ctx.bands[i].order;
    }
    return 999;
}

static int cmp_service(const void *a, const void *b) {
    const AugmaService *sa = a;
    const AugmaService *sb = b;
    int ra = band_rank(sa->type);
    int rb = band_rank(sb->type);
    if (ra != rb) return (ra < rb) ? -1 : 1;
    if (sa->number != sb->number) return (sa->number < sb->number) ? -1 : 1;
    if (sa->id != sb->id) return (sa->id < sb->id) ? -1 : 1;
    return 0;
}

static bool int_in_list(int v, const int *arr, size_t n) {
    if (n == 0) return true;
    for (size_t i = 0; i < n; i++) {
        if (arr[i] == v) return true;
    }
    return false;
}

static bool str_in_list(const char *s, char arr[][8], size_t n) {
    if (n == 0) return true;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(arr[i], s) == 0) return true;
    }
    return false;
}

static uint8_t bs_remote_key(uint16_t sid) {
    if (sid >= 101 && sid <= 102) return 1;
    if (sid >= 103 && sid <= 104) return 3;
    if (sid >= 141 && sid <= 189 && sid % 10 != 0) return (uint8_t)(sid / 10 - 10);
    if (sid >= 191 && sid <= 193) return 9;
    if (sid >= 200 && sid <= 202) return 10;
    if (sid == 211) return 11;
    if (sid == 222) return 12;
    return 0;
}

static uint8_t bs4k_remote_key(uint16_t sid) {
    switch (sid) {
    case 101: return 1;
    case 102: return 2;
    case 141: return 4;
    case 151: return 5;
    case 161: return 6;
    case 171: return 7;
    case 181: return 8;
    case 211: return 11;
    case 221: return 12;
    default: return 0;
    }
}

size_t augma_mirakurun_parse_streamids(struct json_object *arr, StreamIdEntry *out, size_t max) {
    if (!arr || !json_object_is_type(arr, json_type_array)) return 0;
    size_t n = json_object_array_length(arr);
    size_t count = 0;
    for (size_t i = 0; i < n && count < max; i++) {
        struct json_object *o = json_object_array_get_idx(arr, i);
        int32_t nid = augma_json_get_int(o, "networkId", -1);
        const char *sf = augma_json_get_str(o, "streamFormat", "");
        if (nid < 0) continue;
        AugmaStreamFormat fmt = (strcmp(sf, "tlv") == 0) ? AUGMA_FMT_TLV : AUGMA_FMT_TS;
        out[count++] = (StreamIdEntry){ .network_id = (uint16_t)nid, .fmt = fmt };
    }
    return count;
}

size_t augma_mirakurun_parse_services(struct json_object *arr,
                                      char allowed_types[][8], size_t n_types,
                                      const int *allowed_stypes, size_t n_stypes,
                                      const StreamIdEntry *sids, size_t n_sids,
                                      AugmaService *out, size_t max) {
    if (!arr || !json_object_is_type(arr, json_type_array)) return 0;
    size_t n = json_object_array_length(arr);
    size_t count = 0;
    for (size_t i = 0; i < n && count < max; i++) {
        struct json_object *o = json_object_array_get_idx(arr, i);
        if (!o || !json_object_is_type(o, json_type_object)) continue;

        int stype = augma_json_get_int(o, "type", 1);
        if (!int_in_list(stype, allowed_stypes, n_stypes)) continue;

        struct json_object *ch = augma_json_get_obj(o, "channel");
        const char *ctype = ch ? augma_json_get_str(ch, "type", "") : "";
        const char *cchan = ch ? augma_json_get_str(ch, "channel", "") : "";
        if (!ctype[0] || !str_in_list(ctype, allowed_types, n_types)) continue;

        AugmaService *s = &out[count++];
        memset(s, 0, sizeof(*s));
        s->id = (uint64_t)augma_json_get_int64(o, "id", 0);
        s->network_id = (uint16_t)augma_json_get_int(o, "networkId", 0);
        s->service_id = (uint16_t)augma_json_get_int(o, "serviceId", 0);
        s->stream_id = (uint32_t)augma_json_get_int64(o, "streamId", 0);
        s->remote_key = (uint8_t)augma_json_get_int(o, "remoteControlKeyId", 0);
        s->service_type = (uint8_t)stype;
        s->has_logo = augma_json_get_bool(o, "hasLogoData", false);
        augma_strlcpy(s->type, ctype, sizeof(s->type));
        if (strcmp(s->type, "BS") == 0 && s->remote_key == 0)
            s->remote_key = bs_remote_key(s->service_id);
        if (strcmp(s->type, "BS4K") == 0 && s->remote_key == 0)
            s->remote_key = bs4k_remote_key(s->service_id);
        augma_strlcpy(s->channel, cchan, sizeof(s->channel));
        augma_strlcpy(s->name, augma_json_get_str(o, "name", "Unknown"), sizeof(s->name));

        /* ARIB TR-B14 3-digit channel number (#52 §5.5) */
        if ((strcmp(s->type, "GR") == 0 || strcmp(s->type, "GR-ALT") == 0) && s->remote_key > 0) {
            s->number = (uint16_t)(s->remote_key * 10 + (s->service_id & 7) + 1);
        } else {
            s->number = s->service_id;
        }

        s->native_format = (strcmp(s->type, "BS4K") == 0 || strcmp(s->type, "CS4K") == 0)
                           ? AUGMA_FMT_TLV : AUGMA_FMT_TS;
        for (size_t k = 0; k < n_sids; k++) {
            if (sids[k].network_id == s->network_id) {
                s->native_format = sids[k].fmt;
                break;
            }
        }
        if (s->native_format == AUGMA_FMT_TLV && cchan[0]) {
            s->sole_channel_service = true;
            for (size_t k = 0; k < n; k++) {
                if (k == i) continue;
                struct json_object *other = augma_json_get_obj(json_object_array_get_idx(arr, k), "channel");
                if (other && !strcmp(ctype, augma_json_get_str(other, "type", "")) &&
                    !strcmp(cchan, augma_json_get_str(other, "channel", ""))) {
                    s->sole_channel_service = false;
                    break;
                }
            }
        }
    }

    g_sort_ctx.n_bands = n_types < 12 ? n_types : 12;
    for (size_t i = 0; i < g_sort_ctx.n_bands; i++) {
        augma_strlcpy(g_sort_ctx.bands[i].type, allowed_types[i], 8);
        g_sort_ctx.bands[i].order = (int)i;
    }
    if (count > 1) qsort(out, count, sizeof(AugmaService), cmp_service);
    return count;
}

static int cmp_program(const void *a, const void *b) {
    const AugmaProgram *pa = a;
    const AugmaProgram *pb = b;
    if (pa->start_ms != pb->start_ms) return (pa->start_ms < pb->start_ms) ? -1 : 1;
    return 0;
}

size_t augma_mirakurun_parse_programs(struct json_object *arr, uint64_t svc_id, int64_t now_ms,
                                      AugmaProgram *out, size_t max) {
    if (!arr || !json_object_is_type(arr, json_type_array)) return 0;
    int64_t win_start = now_ms - 3600LL * 1000LL;
    int64_t win_end   = now_ms + 12LL * 3600LL * 1000LL;
    size_t n = json_object_array_length(arr);
    size_t count = 0;

    for (size_t i = 0; i < n && count < max; i++) {
        struct json_object *o = json_object_array_get_idx(arr, i);
        if (!o || !json_object_is_type(o, json_type_object)) continue;

        int64_t start = augma_json_get_int64(o, "startAt", 0);
        int32_t dur   = augma_json_get_int(o, "duration", 0);
        int64_t end   = start + (dur > 1 ? dur : 3600000);
        if (end < win_start || start > win_end) continue;

        AugmaProgram *p = &out[count++];
        memset(p, 0, sizeof(*p));
        p->id = (uint64_t)augma_json_get_int64(o, "id", 0);
        p->service = svc_id;
        p->event_id = (uint32_t)augma_json_get_int(o, "eventId", 0);
        p->start_ms = start;
        p->duration_ms = dur;
        p->is_free = augma_json_get_bool(o, "isFree", true);
        augma_strlcpy(p->title, augma_json_get_str(o, "name", ""), sizeof(p->title));
        augma_strlcpy(p->synopsis, augma_json_get_str(o, "description", ""), sizeof(p->synopsis));

        struct json_object *vid = augma_json_get_obj(o, "video");
        if (vid) {
            const char *res = augma_json_get_str(vid, "resolution", "");
            const char *vtype = augma_json_get_str(vid, "type", "");
            if (res[0] || vtype[0]) {
                snprintf(p->video, sizeof(p->video), "%s%s%s",
                         res, (res[0] && vtype[0]) ? " " : "", vtype);
            }
            augma_strlcpy(p->transfer, augma_json_get_str(vid, "transferCharacteristics", ""),
                          sizeof(p->transfer));
        }
    }

    if (count > 1) qsort(out, count, sizeof(AugmaProgram), cmp_program);
    return count;
}
