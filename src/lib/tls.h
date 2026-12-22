#ifndef CSOS_TLS_H
#define CSOS_TLS_H

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tls_conn tls_conn_t;

/* 在已连接的 TCP fd 上执行 TLS 1.2 握手；失败返回 NULL 并设置 errno */
tls_conn_t *tls_connect(int fd, const char *hostname, int timeout_ms);
ssize_t tls_write(tls_conn_t *t, const void *buf, size_t len);
ssize_t tls_read(tls_conn_t *t, void *buf, size_t len);
void tls_close(tls_conn_t *t);

#ifdef __cplusplus
}
#endif

#endif