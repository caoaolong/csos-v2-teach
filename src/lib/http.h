#ifndef CSOS_HTTP_H
#define CSOS_HTTP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HTTP_DEFAULT_TIMEOUT_MS 10000
#define HTTP_DEFAULT_MAX_REDIRECTS 5
#define HTTP_DEFAULT_RETRY_DELAY_MS 200
#define HTTP_URL_HOST_MAX 256
#define HTTP_URL_PATH_MAX 512
#define HTTP_LOCATION_MAX 512

typedef struct http_url
{
    char host[HTTP_URL_HOST_MAX];
    char path[HTTP_URL_PATH_MAX];
    uint16_t port;
    int use_tls;
} http_url_t;

typedef struct http_response
{
    int status;
    long content_length; /* -1 表示未知 */
    int chunked;
    char location[HTTP_LOCATION_MAX];
    http_url_t final_url;
} http_response_t;

typedef void (*http_log_fn)(void *ctx, const char *msg);
typedef int (*http_headers_fn)(void *ctx, const http_response_t *resp);
typedef int (*http_body_fn)(void *ctx, const uint8_t *data, size_t len);

typedef struct http_request
{
    const char *url;
    const char *user_agent; /* NULL 使用默认 UA */
    int timeout_ms;         /* <=0 使用默认超时 */
    int attempts;           /* <=0 按 1 次处理 */
    int max_redirects;      /* <0 使用默认值，0 表示不跟随重定向 */
    int retry_delay_ms;     /* <0 使用默认重试间隔 */
    void *ctx;
    http_log_fn on_log;         /* 可选，消息不含换行 */
    http_headers_fn on_headers; /* 可选，返回非 0 中止且不重试 */
    http_body_fn on_body;       /* 可选，返回非 0 中止本次接收 */
} http_request_t;

/* 严格解析 http://host[:port][/path] 或 https://...；成功返回 0。 */
int http_parse_url(const char *url, http_url_t *out);

/* 发起 GET 请求，内部处理重试、重定向、chunked 与 body 回调。
 * 完整收到最终响应返回 0；-1 为可重试错误耗尽；-2 为致命错误。 */
int http_get(const http_request_t *req, http_response_t *resp);

#ifdef __cplusplus
}
#endif

#endif
