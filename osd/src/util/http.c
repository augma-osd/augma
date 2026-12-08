#include "util/http.h"
#include "augma-build-config.h"
#include "util/strbuf.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void augma_http_apply_url(void *curl_handle, const char *url) {
    CURL *curl = curl_handle;
    if (url && strncmp(url, "unix://", 7) == 0) {
        const char *rest = url + 7;
        const char *sep = strstr(rest, "/api/");
        if (!sep) {
            const char *dot = strstr(rest, ".sock");
            if (dot) sep = dot + 5;
        }
        char sock_path[256];
        char http_url[1024];
        if (sep) {
            size_t slen = (size_t)(sep - rest);
            if (slen >= sizeof(sock_path)) slen = sizeof(sock_path) - 1;
            memcpy(sock_path, rest, slen);
            sock_path[slen] = '\0';
            snprintf(http_url, sizeof(http_url), "http://localhost%s", sep[0] ? sep : "/");
        } else {
            augma_strlcpy(sock_path, rest, sizeof(sock_path));
            augma_strlcpy(http_url, "http://localhost/", sizeof(http_url));
        }
        curl_easy_setopt(curl, CURLOPT_UNIX_SOCKET_PATH, sock_path);
        curl_easy_setopt(curl, CURLOPT_URL, http_url);
        return;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
}

static size_t write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    AugmaStrBuf *sb = ud;
    size_t n = size * nmemb;
    if (sb->len + n > 32 * 1024 * 1024) return 0; /* 32 MiB safety cap */
    augma_sb_append(sb, ptr, n);
    return n;
}

static bool http_request(const char *method, const char *url, const char *body,
                        const char *const *headers, size_t n_headers,
                        int32_t timeout_ms, AugmaHttpResp *resp) {
    memset(resp, 0, sizeof(*resp));
    CURL *curl = curl_easy_init();
    if (!curl) {
        augma_strlcpy(resp->error_msg, "curl_easy_init failed", sizeof(resp->error_msg));
        return false;
    }

    AugmaStrBuf sb;
    augma_sb_init(&sb);

    struct curl_slist *hlist = NULL;
    for (size_t i = 0; i < n_headers; i++) {
        if (headers && headers[i] && headers[i][0]) {
            hlist = curl_slist_append(hlist, headers[i]);
        }
    }

    augma_http_apply_url(curl, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "augma-osd/" AUGMA_VERSION);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sb);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 5000));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 5000));
    if (hlist) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);

    if (method && strcmp(method, "PUT") == 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    } else if (method && strcmp(method, "DELETE") == 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    } else if (method && strcmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body : "");
    }

    CURLcode rc = curl_easy_perform(curl);
    resp->curl_code = (int)rc;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp->http_status);
    if (rc != CURLE_OK) {
        augma_strlcpy(resp->error_msg, curl_easy_strerror(rc), sizeof(resp->error_msg));
    }

    if (hlist) curl_slist_free_all(hlist);
    curl_easy_cleanup(curl);

    resp->body = sb.data;
    resp->body_len = sb.len;
    return (rc == CURLE_OK);
}

bool augma_http_request(const char *method, const char *url,
                        const char *const *headers, size_t n_headers,
                        int32_t timeout_ms, AugmaHttpResp *resp) {
    return http_request(method, url, NULL, headers, n_headers, timeout_ms, resp);
}

bool augma_http_post_json(const char *url, const char *body, int32_t timeout_ms, AugmaHttpResp *resp) {
    const char *headers[] = { "Content-Type: application/json" };
    return http_request("POST", url, body, headers, 1, timeout_ms, resp);
}

void augma_http_resp_free(AugmaHttpResp *resp) {
    if (!resp) return;
    free(resp->body);
    resp->body = NULL;
    resp->body_len = 0;
}

struct json_object *augma_http_get_json(const char *url, int32_t timeout_ms,
                                        long *http_status, int *curl_code,
                                        char *err_buf, size_t err_len) {
    AugmaHttpResp r;
    bool ok = augma_http_request("GET", url, NULL, 0, timeout_ms, &r);
    if (http_status) *http_status = r.http_status;
    if (curl_code) *curl_code = r.curl_code;
    if (!ok) {
        if (err_buf && err_len) augma_strlcpy(err_buf, r.error_msg, err_len);
        augma_http_resp_free(&r);
        return NULL;
    }
    if (r.http_status < 200 || r.http_status >= 300) {
        if (err_buf && err_len) snprintf(err_buf, err_len, "HTTP %ld", r.http_status);
        augma_http_resp_free(&r);
        return NULL;
    }
    struct json_object *obj = r.body ? json_tokener_parse(r.body) : NULL;
    if (!obj && err_buf && err_len) {
        augma_strlcpy(err_buf, "invalid JSON", err_len);
    }
    augma_http_resp_free(&r);
    return obj;
}
