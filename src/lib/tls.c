#include <tls.h>
#include <crypto.h>
#include <x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>

extern long wall_time(void);

#define TLS_MAX_RECORD 18432u
#define TLS_MAX_HANDSHAKE 65536u
#define TLS_CIPHER_ECDHE_RSA_AES128_GCM_SHA256 0xC02Fu

struct tls_conn
{
    int fd;
    int timeout_ms;
    char host[256];

    uint8_t client_random[32];
    uint8_t server_random[32];
    uint8_t master[48];
    uint8_t cw_key[16];
    uint8_t sw_key[16];
    uint8_t cw_iv[4];
    uint8_t sw_iv[4];
    uint64_t rd_seq;
    uint64_t wr_seq;
    int rd_enc;
    int wr_enc;

    cs_x509_cert_t leaf;
    uint8_t server_pub[32];
    cs_sha256_ctx_t transcript;

    uint8_t raw[TLS_MAX_RECORD];
    uint8_t app[16384];
    size_t app_pos;
    size_t app_len;
};

static unsigned long long tls_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000ull +
           (unsigned long long)ts.tv_nsec / 1000000ull;
}

static int raw_send_all(tls_conn_t *t, const uint8_t *p, size_t len)
{
    unsigned long long deadline = tls_now_ms() + (unsigned long long)t->timeout_ms;
    size_t off = 0;

    while (off < len)
    {
        ssize_t n = send(t->fd, p + off, len - off, 0);

        if (n > 0)
        {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EINTR))
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            if (tls_now_ms() >= deadline)
            {
                errno = ETIMEDOUT;
                return -1;
            }
            sleep(10);
            continue;
        }
        return -1;
    }
    return 0;
}

static int raw_recv_all(tls_conn_t *t, uint8_t *buf, size_t len)
{
    unsigned long long deadline = tls_now_ms() + (unsigned long long)t->timeout_ms;
    size_t off = 0;

    while (off < len)
    {
        ssize_t n = recv(t->fd, buf + off, len - off, 0);

        if (n > 0)
        {
            off += (size_t)n;
            continue;
        }
        if (n == 0)
            return 0;
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            if (tls_now_ms() >= deadline)
            {
                errno = ETIMEDOUT;
                return -1;
            }
            sleep(10);
            continue;
        }
        return -1;
    }
    return 1;
}

static void put_be64(uint8_t *p, uint64_t v)
{
    int i;

    for (i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (56 - i * 8));
}

static int tls_send_record(tls_conn_t *t, uint8_t type, const uint8_t *data,
                           size_t len)
{
    uint8_t hdr[5];
    uint8_t aad[13];
    uint8_t explicit_nonce[8];
    uint8_t nonce[12];
    uint8_t tag[16];
    uint8_t *out;
    size_t out_len;

    if (len > 16384)
        return -1;
    out = (uint8_t *)malloc(len + 8 + 16);
    if (out == NULL)
        return -1;
    if (t->wr_enc)
    {
        put_be64(explicit_nonce, t->wr_seq);
        memcpy(nonce, t->cw_iv, 4);
        memcpy(nonce + 4, explicit_nonce, 8);
        put_be64(aad, t->wr_seq);
        aad[8] = type;
        aad[9] = 0x03;
        aad[10] = 0x03;
        aad[11] = (uint8_t)(len >> 8);
        aad[12] = (uint8_t)len;
        memcpy(out, explicit_nonce, 8);
        cs_aes128_gcm_seal(t->cw_key, nonce, aad, 13, data, len, out + 8,
                           tag);
        memcpy(out + 8 + len, tag, 16);
        out_len = 8 + len + 16;
    }
    else
    {
        memcpy(out, data, len);
        out_len = len;
    }
    t->wr_seq++;
    hdr[0] = type;
    hdr[1] = 0x03;
    hdr[2] = 0x03;
    hdr[3] = (uint8_t)(out_len >> 8);
    hdr[4] = (uint8_t)out_len;
    if (raw_send_all(t, hdr, 5) != 0 ||
        raw_send_all(t, out, out_len) != 0)
    {
        free(out);
        return -1;
    }
    free(out);
    return 0;
}

static int tls_recv_record(tls_conn_t *t, uint8_t *type, uint8_t *out,
                           size_t cap, size_t *out_len)
{
    uint8_t hdr[5];
    size_t len;
    int rc;

    rc = raw_recv_all(t, hdr, 5);
    if (rc <= 0)
        return rc;
    len = ((size_t)hdr[3] << 8) | hdr[4];
    if (len > TLS_MAX_RECORD - 5)
    {
        errno = EPROTO;
        return -1;
    }
    rc = raw_recv_all(t, t->raw, len);
    if (rc <= 0)
        return rc;
    *type = hdr[0];
    if (t->rd_enc)
    {
        uint8_t aad[13];
        uint8_t nonce[12];
        size_t ct_len;

        if (len < 24)
        {
            errno = EPROTO;
            return -1;
        }
        ct_len = len - 8 - 16;
        if (ct_len > cap)
        {
            errno = EPROTO;
            return -1;
        }
        memcpy(nonce, t->sw_iv, 4);
        memcpy(nonce + 4, t->raw, 8);
        put_be64(aad, t->rd_seq);
        aad[8] = hdr[0];
        aad[9] = hdr[1];
        aad[10] = hdr[2];
        aad[11] = (uint8_t)(ct_len >> 8);
        aad[12] = (uint8_t)ct_len;
        if (cs_aes128_gcm_open(t->sw_key, nonce, aad, 13, t->raw + 8,
                               ct_len, t->raw + 8 + ct_len, out) != 0)
        {
            errno = EPROTO;
            return -1;
        }
        *out_len = ct_len;
    }
    else
    {
        if (len > cap)
        {
            errno = EPROTO;
            return -1;
        }
        memcpy(out, t->raw, len);
        *out_len = len;
    }
    t->rd_seq++;
    return 1;
}

static int tls_send_handshake(tls_conn_t *t, const uint8_t *msg, size_t len)
{
    if (tls_send_record(t, 22, msg, len) != 0)
        return -1;
    cs_sha256_update(&t->transcript, msg, len);
    return 0;
}

typedef struct
{
    uint8_t *buf;
    size_t cap;
    size_t len;
    size_t off;
} hs_reader_t;

static int hs_read_more(hs_reader_t *hr, tls_conn_t *t)
{
    uint8_t type;
    uint8_t *tmp;
    size_t n = 0;
    int rc;

    tmp = (uint8_t *)malloc(TLS_MAX_RECORD);
    if (tmp == NULL)
        return -1;
    for (;;)
    {
        rc = tls_recv_record(t, &type, tmp, TLS_MAX_RECORD, &n);
        if (rc <= 0)
        {
            free(tmp);
            return -1;
        }
        if (type == 22)
            break;
        if (type == 21)
        {
            free(tmp);
            errno = EPROTO;
            return -1;
        }
    }
    if (hr->off > 0)
    {
        if (hr->off < hr->len)
            memmove(hr->buf, hr->buf + hr->off, hr->len - hr->off);
        hr->len -= hr->off;
        hr->off = 0;
    }
    if (hr->len + n > hr->cap)
    {
        size_t ncap = hr->cap ? hr->cap * 2 : 4096;

        while (ncap < hr->len + n)
            ncap *= 2;
        if (ncap > TLS_MAX_HANDSHAKE)
            ncap = TLS_MAX_HANDSHAKE;
        if (ncap < hr->len + n)
        {
            free(tmp);
            errno = EPROTO;
            return -1;
        }
        {
            uint8_t *nb = (uint8_t *)realloc(hr->buf, ncap);

            if (nb == NULL)
            {
                free(tmp);
                return -1;
            }
            hr->buf = nb;
            hr->cap = ncap;
        }
    }
    memcpy(hr->buf + hr->len, tmp, n);
    hr->len += n;
    free(tmp);
    return 0;
}

static int hs_next(hs_reader_t *hr, tls_conn_t *t, uint8_t **msg,
                   size_t *msg_len)
{
    size_t need;

    while (hr->len - hr->off < 4)
    {
        if (hs_read_more(hr, t) != 0)
            return -1;
    }
    need = 4u + ((size_t)hr->buf[hr->off + 1] << 16) +
           ((size_t)hr->buf[hr->off + 2] << 8) + hr->buf[hr->off + 3];
    while (hr->len - hr->off < need)
    {
        if (hs_read_more(hr, t) != 0)
            return -1;
    }
    *msg = hr->buf + hr->off;
    *msg_len = need;
    hr->off += need;
    return 0;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put24(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 16);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)v;
}

static uint32_t get16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | p[1];
}

static uint32_t get24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

static int build_client_hello(tls_conn_t *t, uint8_t *out, size_t cap,
                              size_t *out_len)
{
    uint8_t *p = out + 4;
    size_t host_len = strlen(t->host);
    size_t ext_len_pos;
    size_t body_len;

    if (host_len == 0 || host_len > 253)
        return -1;
    out[0] = 1; /* ClientHello */
    put16(p, 0x0303); /* legacy/ClientHello version */
    p += 2;
    cs_random_bytes(t->client_random, 32);
    memcpy(p, t->client_random, 32);
    p += 32;
    *p++ = 0; /* session id length */
    put16(p, 2); /* cipher suites length */
    p += 2;
    *p++ = 0xC0;
    *p++ = 0x2F;
    *p++ = 1; /* compression methods length */
    *p++ = 0;
    ext_len_pos = (size_t)(p - out);
    p += 2;
    /* SNI */
    put16(p, 0); /* server_name */
    p += 2;
    put16(p, (uint32_t)(5 + host_len));
    p += 2;
    put16(p, (uint32_t)(3 + host_len));
    p += 2;
    *p++ = 0; /* host_name */
    put16(p, (uint32_t)host_len);
    p += 2;
    memcpy(p, t->host, host_len);
    p += host_len;
    /* supported_groups: x25519 */
    put16(p, 10);
    p += 2;
    put16(p, 4);
    p += 2;
    put16(p, 2);
    p += 2;
    put16(p, 0x001d);
    p += 2;
    /* signature_algorithms: rsa_pkcs1_sha256 */
    put16(p, 13);
    p += 2;
    put16(p, 4);
    p += 2;
    put16(p, 2);
    p += 2;
    put16(p, 0x0401);
    p += 2;
    put16(out + ext_len_pos, (uint32_t)((size_t)(p - out) - ext_len_pos - 2));
    body_len = (size_t)(p - out) - 4;
    put24(out + 1, (uint32_t)body_len);
    *out_len = (size_t)(p - out);
    if (*out_len > cap)
        return -1;
    return 0;
}

static int handle_certificate(tls_conn_t *t, const uint8_t *body,
                              size_t body_len)
{
    uint32_t list_len;
    const uint8_t *p;
    const uint8_t *end;
    const uint8_t *ders[8];
    size_t lens[8];
    int count = 0;

    if (body_len < 3)
        return -1;
    list_len = get24(body);
    if ((size_t)list_len + 3 != body_len)
        return -1;
    p = body + 3;
    end = p + list_len;
    while (p < end && count < 8)
    {
        uint32_t clen;

        if ((size_t)(end - p) < 3)
            return -1;
        clen = get24(p);
        p += 3;
        if ((size_t)(end - p) < clen)
            return -1;
        ders[count] = p;
        lens[count] = clen;
        count++;
        p += clen;
    }
    if (count == 0 || p != end)
        return -1;
    if (cs_x509_verify_chain(ders, lens, count, t->host,
                             (int64_t)wall_time(), &t->leaf) != 0)
    {
        errno = EPROTO;
        return -1;
    }
    return 0;
}

static int handle_server_key_exchange(tls_conn_t *t, const uint8_t *body,
                                      size_t body_len)
{
    size_t param_len = 36;
    uint32_t sig_len;
    uint8_t signed_data[32 + 32 + 36];
    uint32_t alg;

    if (body_len < param_len + 4)
        return -1;
    if (body[0] != 3 || get16(body + 1) != 0x001d ||
        body[3] != 32)
        return -1;
    memcpy(t->server_pub, body + 4, 32);
    alg = get16(body + param_len);
    if (alg != 0x0401)
        return -1;
    sig_len = get16(body + param_len + 2);
    if (param_len + 4 + sig_len != body_len)
        return -1;
    memcpy(signed_data, t->client_random, 32);
    memcpy(signed_data + 32, t->server_random, 32);
    memcpy(signed_data + 64, body, param_len);
    if (cs_x509_rsa_verify_sha256(&t->leaf, signed_data,
                                  sizeof(signed_data),
                                  body + param_len + 4, sig_len) != 0)
    {
        errno = EPROTO;
        return -1;
    }
    return 0;
}

static void transcript_hash(tls_conn_t *t, uint8_t out[32])
{
    cs_sha256_ctx_t copy = t->transcript;

    cs_sha256_final(&copy, out);
}

tls_conn_t *tls_connect(int fd, const char *hostname, int timeout_ms)
{
    tls_conn_t *t;
    hs_reader_t hr;
    uint8_t *ch;
    size_t ch_len = 0;
    uint8_t *msg;
    size_t msg_len;
    int done_cert = 0, done_ske = 0, done_shd = 0;
    uint8_t th[32];
    uint8_t verify[12];
    uint8_t cke[4 + 1 + 32];
    uint8_t priv[32], pub[32], shared[32];
    uint8_t keyblock[40];
    uint8_t seed[64];
    uint8_t finished[16];
    uint8_t type;
    size_t n = 0;
    int ok = 0;

    if (hostname == NULL || strlen(hostname) >= 256)
    {
        errno = EINVAL;
        return NULL;
    }
    t = (tls_conn_t *)calloc(1, sizeof(*t));
    if (t == NULL)
        return NULL;
    t->fd = fd;
    t->timeout_ms = timeout_ms;
    strcpy(t->host, hostname);
    cs_sha256_init(&t->transcript);
    memset(&hr, 0, sizeof(hr));

    ch = (uint8_t *)malloc(512);
    if (ch == NULL)
        goto fail;
    if (build_client_hello(t, ch, 512, &ch_len) != 0)
        goto fail;
    if (tls_send_record(t, 22, ch, ch_len) != 0)
        goto fail;
    cs_sha256_update(&t->transcript, ch, ch_len);

    /* ServerHello */
    if (hs_next(&hr, t, &msg, &msg_len) != 0)
        goto fail;
    if (msg[0] != 2 || msg_len < 4 + 2 + 32 + 1)
        goto fail;
    {
        const uint8_t *p = msg + 4;
        const uint8_t *end = msg + msg_len;
        uint32_t sid_len;
        uint32_t cipher;

        cs_sha256_update(&t->transcript, msg, msg_len);
        if (get16(p) != 0x0303)
            goto fail;
        p += 2;
        memcpy(t->server_random, p, 32);
        p += 32;
        if (p >= end)
            goto fail;
        sid_len = *p++;
        if ((size_t)(end - p) < sid_len + 3)
            goto fail;
        p += sid_len;
        cipher = get16(p);
        p += 2;
        if (cipher != TLS_CIPHER_ECDHE_RSA_AES128_GCM_SHA256)
        {
            errno = EPROTONOSUPPORT;
            goto fail;
        }
        if (*p != 0)
            goto fail;
    }

    /* Certificate / ServerKeyExchange / ServerHelloDone */
    while (!done_shd)
    {
        if (hs_next(&hr, t, &msg, &msg_len) != 0)
            goto fail;
        if (msg_len < 4)
            goto fail;
        if (msg[0] == 11) /* Certificate */
        {
            if (done_cert)
                goto fail;
            if (handle_certificate(t, msg + 4, msg_len - 4) != 0)
                goto fail;
            done_cert = 1;
        }
        else if (msg[0] == 12) /* ServerKeyExchange */
        {
            if (!done_cert || done_ske)
                goto fail;
            if (handle_server_key_exchange(t, msg + 4, msg_len - 4) != 0)
                goto fail;
            done_ske = 1;
        }
        else if (msg[0] == 14) /* ServerHelloDone */
        {
            if (!done_cert || !done_ske)
                goto fail;
            done_shd = 1;
        }
        else if (msg[0] == 4) /* NewSessionTicket */
        {
            /* 未请求 session ticket，忽略 */
        }
        else
        {
            errno = EPROTO;
            goto fail;
        }
        cs_sha256_update(&t->transcript, msg, msg_len);
    }

    /* ClientKeyExchange */
    cs_random_bytes(priv, 32);
    if (cs_x25519_public(pub, priv) != 0 ||
        cs_x25519(shared, priv, t->server_pub) != 0)
        goto fail;
    cke[0] = 16;
    put24(cke + 1, 33);
    cke[4] = 32;
    memcpy(cke + 5, pub, 32);
    if (tls_send_handshake(t, cke, sizeof(cke)) != 0)
        goto fail;

    memcpy(seed, t->client_random, 32);
    memcpy(seed + 32, t->server_random, 32);
    cs_tls12_prf(shared, 32, "master secret", seed, 64, t->master, 48);
    memcpy(seed, t->server_random, 32);
    memcpy(seed + 32, t->client_random, 32);
    cs_tls12_prf(t->master, 48, "key expansion", seed, 64, keyblock, 40);
    memcpy(t->cw_key, keyblock, 16);
    memcpy(t->sw_key, keyblock + 16, 16);
    memcpy(t->cw_iv, keyblock + 32, 4);
    memcpy(t->sw_iv, keyblock + 36, 4);

    /* Client Finished */
    transcript_hash(t, th);
    cs_tls12_prf(t->master, 48, "client finished", th, 32, verify, 12);
    finished[0] = 20;
    finished[1] = 0;
    finished[2] = 0;
    finished[3] = 12;
    memcpy(finished + 4, verify, 12);
    if (tls_send_record(t, 20, (const uint8_t *)"\x01", 1) != 0)
        goto fail;
    /* 新连接状态激活后记录序列号归零 */
    t->wr_seq = 0;
    t->wr_enc = 1;
    if (tls_send_handshake(t, finished, sizeof(finished)) != 0)
        goto fail;

    /* Server CCS, 可能夹带 NewSessionTicket 等明文握手消息 */
    for (;;)
    {
        int rc = tls_recv_record(t, &type, t->raw, TLS_MAX_RECORD, &n);

        if (rc <= 0)
            goto fail;
        if (type == 20 && n == 1 && t->raw[0] == 1)
            break;
        if (type == 22)
            continue; /* 忽略 NewSessionTicket */
        if (type == 21)
        {
            errno = EPROTO;
            goto fail;
        }
    }
    t->rd_seq = 0;
    t->rd_enc = 1;

    /* Server Finished */
    {
        int rc = tls_recv_record(t, &type, t->raw, TLS_MAX_RECORD, &n);

        if (rc <= 0 || type != 22 || n != 16 || t->raw[0] != 20 ||
            t->raw[1] != 0 || t->raw[2] != 0 || t->raw[3] != 12)
            goto fail;
        transcript_hash(t, th);
        cs_tls12_prf(t->master, 48, "server finished", th, 32, verify, 12);
        if (memcmp(t->raw + 4, verify, 12) != 0)
        {
            errno = EPROTO;
            goto fail;
        }
    }
    ok = 1;
    free(hr.buf);
    free(ch);
    return t;

fail:
    free(hr.buf);
    free(ch);
    if (errno == 0)
        errno = EPROTO;
    free(t);
    return NULL;
}

ssize_t tls_write(tls_conn_t *t, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    while (off < len)
    {
        size_t chunk = len - off > 16384 ? 16384 : len - off;

        if (tls_send_record(t, 23, p + off, chunk) != 0)
            return -1;
        off += chunk;
    }
    return (ssize_t)off;
}

ssize_t tls_read(tls_conn_t *t, void *buf, size_t len)
{
    uint8_t *out = (uint8_t *)buf;

    if (len == 0)
        return 0;
    while (t->app_pos >= t->app_len)
    {
        uint8_t type;
        size_t n = 0;
        int rc = tls_recv_record(t, &type, t->app, sizeof(t->app), &n);

        if (rc <= 0)
            return rc;
        if (type == 23)
        {
            t->app_pos = 0;
            t->app_len = n;
            break;
        }
        if (type == 21)
        {
            if (n >= 2 && t->app[1] == 0)
                return 0; /* close_notify */
            errno = EPROTO;
            return -1;
        }
        /* 忽略握手/CCS 等非应用数据 */
    }
    {
        size_t avail = t->app_len - t->app_pos;
        size_t take = len < avail ? len : avail;

        memcpy(out, t->app + t->app_pos, take);
        t->app_pos += take;
        return (ssize_t)take;
    }
}

void tls_close(tls_conn_t *t)
{
    if (t == NULL)
        return;
    (void)tls_send_record(t, 21, (const uint8_t *)"\x01\x00", 2);
    free(t);
}