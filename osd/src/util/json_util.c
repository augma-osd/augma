#include "util/json_util.h"
#include "core/log.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct json_object *augma_json_load_file(const char *path, char *err_buf, size_t err_len) {
    if (!path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (err_buf && err_len) snprintf(err_buf, err_len, "open %s: %s", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || sz > 4 * 1024 * 1024) {
        fclose(f);
        if (err_buf && err_len) snprintf(err_buf, err_len, "%s: invalid size", path);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t nr = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[nr] = '\0';

    enum json_tokener_error jerr = json_tokener_success;
    struct json_object *obj = json_tokener_parse_verbose(buf, &jerr);
    free(buf);
    if (!obj) {
        if (err_buf && err_len) {
            snprintf(err_buf, err_len, "%s: %s", path, json_tokener_error_desc(jerr));
        }
        return NULL;
    }
    return obj;
}

static void mkdir_p(const char *dir) {
    char tmp[512];
    size_t len = strlen(dir);
    if (len == 0 || len >= sizeof(tmp)) return;
    memcpy(tmp, dir, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

bool augma_json_save_file(const char *path, struct json_object *obj) {
    if (!path || !obj) return false;
    const char *slash = strrchr(path, '/');
    if (slash && slash > path) {
        char dir[512];
        size_t n = (size_t)(slash - path);
        if (n < sizeof(dir)) {
            memcpy(dir, path, n);
            dir[n] = '\0';
            mkdir_p(dir);
        }
    }
    char tmp_path[528];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    const char *text = json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PRETTY);
    if (!text) return false;
    FILE *f = fopen(tmp_path, "wb");
    if (!f) return false;
    size_t len = strlen(text);
    bool ok = (fwrite(text, 1, len, f) == len) && (fputc('\n', f) != EOF);
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        remove(tmp_path);
        return false;
    }
    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return false;
    }
    return true;
}

static struct json_object *clone_json(struct json_object *src) {
    if (!src) return NULL;
    struct json_object *copy = NULL;
    if (json_object_deep_copy(src, &copy, NULL) == 0) return copy;
    return json_object_get(src);
}

struct json_object *augma_json_merge(struct json_object *dst, struct json_object *src) {
    if (!src) return dst ? clone_json(dst) : json_object_new_object();
    if (!dst || !json_object_is_type(dst, json_type_object) ||
        !json_object_is_type(src, json_type_object)) {
        return clone_json(src);
    }
    struct json_object *out = clone_json(dst);
    json_object_object_foreach(src, key, val) {
        struct json_object *existing = NULL;
        if (json_object_object_get_ex(out, key, &existing) &&
            existing && val &&
            json_object_is_type(existing, json_type_object) &&
            json_object_is_type(val, json_type_object)) {
            struct json_object *merged = augma_json_merge(existing, val);
            json_object_object_add(out, key, merged);
        } else {
            json_object_object_add(out, key, clone_json(val));
        }
    }
    return out;
}

const char *augma_json_get_str(struct json_object *obj, const char *key, const char *def) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return def;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return def;
    if (!json_object_is_type(v, json_type_string)) return def;
    return json_object_get_string(v);
}

int32_t augma_json_get_int(struct json_object *obj, const char *key, int32_t def) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return def;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return def;
    if (!json_object_is_type(v, json_type_int)) return def;
    return json_object_get_int(v);
}

int64_t augma_json_get_int64(struct json_object *obj, const char *key, int64_t def) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return def;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return def;
    if (!json_object_is_type(v, json_type_int)) return def;
    return json_object_get_int64(v);
}

double augma_json_get_double(struct json_object *obj, const char *key, double def) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return def;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return def;
    if (!json_object_is_type(v, json_type_double) && !json_object_is_type(v, json_type_int)) return def;
    return json_object_get_double(v);
}

bool augma_json_get_bool(struct json_object *obj, const char *key, bool def) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return def;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return def;
    if (!json_object_is_type(v, json_type_boolean)) return def;
    return json_object_get_boolean(v);
}

struct json_object *augma_json_get_obj(struct json_object *obj, const char *key) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return NULL;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return NULL;
    if (!json_object_is_type(v, json_type_object)) return NULL;
    return v;
}

struct json_object *augma_json_get_arr(struct json_object *obj, const char *key) {
    if (!obj || !json_object_is_type(obj, json_type_object)) return NULL;
    struct json_object *v = NULL;
    if (!json_object_object_get_ex(obj, key, &v) || !v) return NULL;
    if (!json_object_is_type(v, json_type_array)) return NULL;
    return v;
}
