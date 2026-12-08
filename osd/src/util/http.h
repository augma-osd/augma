#pragma once
#include "core/types.h"
#include <json-c/json.h>

typedef struct {
    long http_status;
    int curl_code;
    char error_msg[160];
    char *body;
    size_t body_len;
} AugmaHttpResp;

void augma_http_apply_url(void *curl_handle, const char *url);

bool augma_http_request(const char *method, const char *url,
                        const char *const *headers, size_t n_headers,
                        int32_t timeout_ms, AugmaHttpResp *resp);
bool augma_http_post_json(const char *url, const char *body, int32_t timeout_ms, AugmaHttpResp *resp);
void augma_http_resp_free(AugmaHttpResp *resp);

struct json_object *augma_http_get_json(const char *url, int32_t timeout_ms,
                                        long *http_status, int *curl_code,
                                        char *err_buf, size_t err_len);
