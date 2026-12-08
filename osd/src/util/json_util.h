#pragma once
#include <json-c/json.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct json_object *augma_json_load_file(const char *path, char *err_buf, size_t err_len);
bool augma_json_save_file(const char *path, struct json_object *obj);

/* Deep-merge src object into dst object (returns new owned json_object). */
struct json_object *augma_json_merge(struct json_object *dst, struct json_object *src);

const char *augma_json_get_str(struct json_object *obj, const char *key, const char *def);
int32_t     augma_json_get_int(struct json_object *obj, const char *key, int32_t def);
int64_t     augma_json_get_int64(struct json_object *obj, const char *key, int64_t def);
double      augma_json_get_double(struct json_object *obj, const char *key, double def);
bool        augma_json_get_bool(struct json_object *obj, const char *key, bool def);
struct json_object *augma_json_get_obj(struct json_object *obj, const char *key);
struct json_object *augma_json_get_arr(struct json_object *obj, const char *key);
