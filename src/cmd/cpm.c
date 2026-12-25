/*
 * cpm - CSOS Package Manager
 *
 * 从 HTTP(S) 仓库（默认 OSS，可用环境变量 CPM_REPO 覆盖，
 * 或通过 /etc/cpm.conf 的 repo=<路径或URL> 配置）读取包索引 index，
 * 校验后安装到目标路径，并在 /var/lib/cpm/installed 记录已安装的文件/链接。
 *
 * 支持两种 index stanza（空行分隔）：
 *
 * 1) 单文件包（兼容 sqlite3 等）：
 *    Package: sqlite3
 *    Version: 3.55.0
 *    Description: ...
 *    Target: /bin/sqlite3
 *    File: sqlite3/3.55.0/sqlite3.elf
 *    Size: 6396944
 *    SHA256: <64 hex>
 *
 * 2) 多文件包（gcc、binutils 等）：
 *    Package: gcc
 *    Version: 13.2.0
 *    Description: ...
 *    File: gcc/13.2.0/files/usr/bin/gcc /usr/bin/gcc <size> <sha256> 755
 *    Link: /usr/bin/cc gcc
 *
 * File 行含义：<仓库相对路径> <安装绝对路径> <大小> <SHA256> [八进制权限]
 * Link 行含义：<链接绝对路径> <链接目标>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "http.h"

#define CPM_REPO_DEFAULT "https://csos-v2.oss-cn-beijing.aliyuncs.com/csos/packages"
#define CPM_HTTP_ATTEMPTS 3
#define CPM_CONFIG_FILE  "/etc/cpm.conf"
#define CPM_STATE_DIR    "/var/lib/cpm"
#define CPM_CACHE_FILE   "/var/lib/cpm/index"
#define CPM_DB_FILE      "/var/lib/cpm/installed"

#define MAX_PKGS 16
#define MAX_FILES_PER_PKG 220
#define MAX_INSTALLED 512

typedef struct pkgfile
{
    char file[192];
    char target[192];
    unsigned long long size;
    char sha256[72];
    unsigned int mode;
    int is_link;
    char link_to[192];
} pkgfile_t;

typedef struct pkg
{
    char name[64];
    char version[48];
    char desc[192];
    int nfiles;
    pkgfile_t files[MAX_FILES_PER_PKG];
} pkg_t;

typedef struct installed
{
    char name[64];
    char version[48];
    char target[192];
    char sha256[72];
} installed_t;

static pkg_t g_pkgs[MAX_PKGS];
static int g_npkgs;
static installed_t g_inst[MAX_INSTALLED];
static int g_ninst;

static const char *usage_text =
    "usage: cpm [command] [args]\n"
    "\n"
    "commands:\n"
    "  update                 refresh package index cache from repository\n"
    "  list                   list available packages\n"
    "  search <keyword>       search package name or description\n"
    "  info <package>         show package details\n"
    "  install <package>...   install package(s) into the system\n"
    "  remove <package>...    remove installed package(s)\n"
    "  installed              list installed packages\n"
    "  help                   show this help\n"
    "\n"
    "repository: $CPM_REPO, /etc/cpm.conf (repo=<dir|http(s)://...>), default " CPM_REPO_DEFAULT "\n";

/* ======================= SHA-256 ======================= */

typedef struct
{
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} sha256_ctx_t;

static const uint32_t k256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static uint32_t rotr32(uint32_t x, uint32_t n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_transform(sha256_ctx_t *ctx, const uint8_t data[64])
{
    uint32_t m[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++)
    {
        m[i] = ((uint32_t)data[i * 4] << 24) |
               ((uint32_t)data[i * 4 + 1] << 16) |
               ((uint32_t)data[i * 4 + 2] << 8) |
               ((uint32_t)data[i * 4 + 3]);
    }
    for (i = 16; i < 64; i++)
    {
        uint32_t s0 = rotr32(m[i - 15], 7) ^ rotr32(m[i - 15], 18) ^
                      (m[i - 15] >> 3);
        uint32_t s1 = rotr32(m[i - 2], 17) ^ rotr32(m[i - 2], 19) ^
                      (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }

    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    f = ctx->state[5];
    g = ctx->state[6];
    h = ctx->state[7];

    for (i = 0; i < 64; i++)
    {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + k256[i] + m[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

static void sha256_init(sha256_ctx_t *ctx)
{
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
    ctx->datalen = 0;
    ctx->bitlen = 0;
}

static void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++)
    {
        ctx->data[ctx->datalen++] = data[i];
        if (ctx->datalen == 64)
        {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static void sha256_final(sha256_ctx_t *ctx, uint8_t hash[32])
{
    size_t i = ctx->datalen;

    ctx->bitlen += (uint64_t)ctx->datalen * 8;
    ctx->data[i++] = 0x80;
    if (i > 56)
    {
        while (i < 64)
            ctx->data[i++] = 0;
        sha256_transform(ctx, ctx->data);
        i = 0;
    }
    while (i < 56)
        ctx->data[i++] = 0;
    for (i = 0; i < 8; i++)
        ctx->data[63 - i] = (uint8_t)(ctx->bitlen >> (i * 8));
    sha256_transform(ctx, ctx->data);

    for (i = 0; i < 8; i++)
    {
        hash[i * 4] = (uint8_t)(ctx->state[i] >> 24);
        hash[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        hash[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        hash[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

static void sha256_hex(const uint8_t hash[32], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    int i;

    for (i = 0; i < 32; i++)
    {
        out[i * 2] = hex[hash[i] >> 4];
        out[i * 2 + 1] = hex[hash[i] & 0xf];
    }
    out[64] = '\0';
}

/* ======================= 通用文件/字符串工具 ======================= */

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = *a;
        char cb = *b;

        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int ci_contains(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);

    if (nlen == 0)
        return 1;
    while (*haystack != '\0')
    {
        size_t i = 0;

        while (i < nlen && haystack[i] != '\0')
        {
            char ca = haystack[i];
            char cb = needle[i];

            if (ca >= 'A' && ca <= 'Z')
                ca = (char)(ca + 32);
            if (cb >= 'A' && cb <= 'Z')
                cb = (char)(cb + 32);
            if (ca != cb)
                break;
            i++;
        }
        if (i == nlen)
            return 1;
        haystack++;
    }
    return 0;
}

static void trim_eol(char *s)
{
    size_t n = strlen(s);

    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

static void trim_spaces(char *s)
{
    size_t n;
    char *p = s;

    while (*p == ' ' || *p == '\t')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

/* 按空白切分，最多 max 段，原地修改；返回段数 */
static int split_ws(char *s, char **out, int max)
{
    int n = 0;

    while (*s != '\0' && n < max)
    {
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '\0')
            break;
        out[n++] = s;
        while (*s != '\0' && *s != ' ' && *s != '\t')
            s++;
        if (*s != '\0')
            *s++ = '\0';
    }
    return n;
}

static char *read_whole_file(const char *path, size_t *out_len)
{
    int fd;
    struct stat st;
    char *buf;
    size_t cap, len = 0;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    cap = 4096;
    if (fstat(fd, &st) == 0 && st.st_size > 0)
        cap = (size_t)st.st_size + 1;
    buf = (char *)malloc(cap + 1);
    if (buf == NULL)
    {
        close(fd);
        errno = ENOMEM;
        return NULL;
    }
    for (;;)
    {
        ssize_t n;

        if (len == cap)
        {
            size_t ncap = cap * 2;
            char *nb = (char *)realloc(buf, ncap + 1);

            if (nb == NULL)
            {
                free(buf);
                close(fd);
                errno = ENOMEM;
                return NULL;
            }
            buf = nb;
            cap = ncap;
        }
        n = read(fd, buf + len, cap - len);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';
    if (out_len != NULL)
        *out_len = len;
    return buf;
}

static int write_whole_file(const char *path, const void *data, size_t len)
{
    int fd;
    const char *p = (const char *)data;
    size_t off = 0;

    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    while (off < len)
    {
        ssize_t n = write(fd, p + off, len - off);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    close(fd);
    return 0;
}

static int path_exists(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0;
}

static int ensure_dir(const char *path)
{
    char tmp[512];
    size_t len;
    size_t i;

    if (path == NULL || path[0] == '\0')
        return 0;
    len = strlen(path);
    if (len >= sizeof(tmp))
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(tmp, path, len + 1);
    while (len > 1 && tmp[len - 1] == '/')
        tmp[--len] = '\0';
    for (i = 1; i <= len; i++)
    {
        if (tmp[i] == '/' || tmp[i] == '\0')
        {
            char saved = tmp[i];

            tmp[i] = '\0';
            if (tmp[0] != '\0' && !path_exists(tmp))
            {
                if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
                    return -1;
            }
            tmp[i] = saved;
        }
    }
    return 0;
}

/* 确保 path 的父目录存在 */
static int ensure_parent_dir(const char *path)
{
    char dir[400];
    char *slash;

    if (strlen(path) >= sizeof(dir))
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    strcpy(dir, path);
    slash = strrchr(dir, '/');
    if (slash == NULL || slash == dir)
        return 0;
    *slash = '\0';
    return ensure_dir(dir);
}

static const char *get_repo_dir(void)
{
    const char *repo = getenv("CPM_REPO");

    if (repo != NULL && repo[0] != '\0')
        return repo;
    {
        static char cfg_repo[384];
        char *buf = read_whole_file(CPM_CONFIG_FILE, NULL);

        if (buf != NULL)
        {
            char *line = buf;

            while (*line != '\0')
            {
                char *nl = strchr(line, '\n');
                char *eq;
                char *val;

                if (nl != NULL)
                    *nl = '\0';
                trim_eol(line);
                trim_spaces(line);
                if (strncmp(line, "repo", 4) == 0)
                {
                    eq = strchr(line, '=');
                    if (eq != NULL)
                    {
                        val = eq + 1;
                        trim_spaces(val);
                        if (val[0] != '\0' &&
                            strlen(val) < sizeof(cfg_repo))
                        {
                            strcpy(cfg_repo, val);
                            free(buf);
                            return cfg_repo;
                        }
                    }
                }
                if (nl == NULL)
                    break;
                line = nl + 1;
            }
            free(buf);
        }
    }
    return CPM_REPO_DEFAULT;
}

/* ======================= HTTP(S) 仓库 ======================= */

static int repo_is_remote(const char *repo)
{
    return repo != NULL &&
           (strncmp(repo, "http://", 7) == 0 ||
            strncmp(repo, "https://", 8) == 0);
}

static int repo_join(const char *repo, const char *rel, char *out,
                     size_t cap)
{
    size_t n = strlen(repo);
    int slash = (n > 0 && repo[n - 1] != '/') ? 1 : 0;
    int m;

    if (slash)
        m = snprintf(out, cap, "%s/%s", repo, rel);
    else
        m = snprintf(out, cap, "%s%s", repo, rel);
    if (m < 0 || (size_t)m >= cap)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static void cpm_http_log(void *ctx, const char *msg)
{
    (void)ctx;
    fprintf(stderr, "cpm: %s\n", msg);
}

typedef struct mem_sink
{
    char *buf;
    size_t len;
    size_t cap;
    int status;
    const char *url;
} mem_sink_t;

static int mem_reserve(mem_sink_t *s, size_t extra)
{
    size_t need;
    size_t ncap;
    char *nb;

    if (extra > (size_t)-1 - s->len - 1)
    {
        errno = ENOMEM;
        return -1;
    }
    need = s->len + extra;
    if (s->buf != NULL && need + 1 <= s->cap)
        return 0;
    ncap = s->cap > 0 ? s->cap : 4096;
    while (ncap < need + 1)
    {
        if (ncap > (size_t)-1 / 2)
        {
            errno = ENOMEM;
            return -1;
        }
        ncap *= 2;
    }
    nb = (char *)realloc(s->buf, ncap);
    if (nb == NULL)
    {
        errno = ENOMEM;
        return -1;
    }
    s->buf = nb;
    s->cap = ncap;
    return 0;
}

static int mem_on_headers(void *ctx, const http_response_t *resp)
{
    mem_sink_t *s = (mem_sink_t *)ctx;

    s->status = resp->status;
    if (resp->status < 200 || resp->status >= 300)
    {
        fprintf(stderr, "cpm: HTTP status %d for %s\n", resp->status,
                s->url);
        errno = EIO;
        return -1;
    }
    s->len = 0;
    return 0;
}

static int mem_on_body(void *ctx, const uint8_t *data, size_t len)
{
    mem_sink_t *s = (mem_sink_t *)ctx;

    if (len == 0)
        return 0;
    if (mem_reserve(s, len) != 0)
        return -1;
    memcpy(s->buf + s->len, data, len);
    s->len += len;
    return 0;
}

static char *fetch_url_to_memory(const char *url, size_t *out_len)
{
    mem_sink_t sink;
    http_request_t req;
    http_response_t resp;
    int rc;

    memset(&sink, 0, sizeof(sink));
    sink.url = url;
    memset(&req, 0, sizeof(req));
    req.url = url;
    req.timeout_ms = HTTP_DEFAULT_TIMEOUT_MS;
    req.attempts = CPM_HTTP_ATTEMPTS;
    req.max_redirects = HTTP_DEFAULT_MAX_REDIRECTS;
    req.retry_delay_ms = HTTP_DEFAULT_RETRY_DELAY_MS;
    req.ctx = &sink;
    req.on_log = cpm_http_log;
    req.on_headers = mem_on_headers;
    req.on_body = mem_on_body;

    rc = http_get(&req, &resp);
    if (rc != 0)
    {
        free(sink.buf);
        errno = EIO;
        return NULL;
    }
    if (sink.buf == NULL)
    {
        sink.buf = (char *)malloc(1);
        if (sink.buf == NULL)
        {
            errno = ENOMEM;
            return NULL;
        }
        sink.cap = 1;
    }
    sink.buf[sink.len] = '\0';
    if (out_len != NULL)
        *out_len = sink.len;
    return sink.buf;
}

static int write_all_fd(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    while (off < len)
    {
        ssize_t n = write(fd, p + off, len - off);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
        {
            errno = EIO;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

typedef struct file_sink
{
    const char *url;
    const char *path;
    int fd;
    int status;
    sha256_ctx_t sha;
    unsigned long long total;
} file_sink_t;

static int file_on_headers(void *ctx, const http_response_t *resp)
{
    file_sink_t *s = (file_sink_t *)ctx;

    s->status = resp->status;
    if (s->fd >= 0)
    {
        close(s->fd);
        s->fd = -1;
    }
    if (resp->status < 200 || resp->status >= 300)
    {
        fprintf(stderr, "cpm: HTTP status %d for %s\n", resp->status,
                s->url);
        errno = EIO;
        return -1;
    }
    s->fd = open(s->path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (s->fd < 0)
    {
        fprintf(stderr, "cpm: cannot create %s: %s\n", s->path,
                strerror(errno));
        return -1;
    }
    sha256_init(&s->sha);
    s->total = 0;
    return 0;
}

static int file_on_body(void *ctx, const uint8_t *data, size_t len)
{
    file_sink_t *s = (file_sink_t *)ctx;

    sha256_update(&s->sha, data, len);
    s->total += (unsigned long long)len;
    return write_all_fd(s->fd, data, len);
}

static int download_and_hash(const char *url, const char *dst,
                             char hex_out[65], unsigned long long *size_out)
{
    file_sink_t sink;
    http_request_t req;
    http_response_t resp;
    int rc;
    uint8_t hash[32];

    memset(&sink, 0, sizeof(sink));
    sink.fd = -1;
    sink.url = url;
    sink.path = dst;
    memset(&req, 0, sizeof(req));
    req.url = url;
    req.timeout_ms = HTTP_DEFAULT_TIMEOUT_MS;
    req.attempts = CPM_HTTP_ATTEMPTS;
    req.max_redirects = HTTP_DEFAULT_MAX_REDIRECTS;
    req.retry_delay_ms = HTTP_DEFAULT_RETRY_DELAY_MS;
    req.ctx = &sink;
    req.on_log = cpm_http_log;
    req.on_headers = file_on_headers;
    req.on_body = file_on_body;

    rc = http_get(&req, &resp);
    if (sink.fd >= 0)
    {
        if (close(sink.fd) != 0 && rc == 0)
            rc = -1;
        sink.fd = -1;
    }
    if (rc != 0)
    {
        errno = EIO;
        return -1;
    }
    sha256_final(&sink.sha, hash);
    sha256_hex(hash, hex_out);
    *size_out = sink.total;
    return 0;
}

/* ======================= 索引解析 ======================= */

static void pkg_reset(pkg_t *p)
{
    p->name[0] = '\0';
    p->version[0] = '\0';
    p->desc[0] = '\0';
    p->nfiles = 0;
}

static int pkg_add_file(pkg_t *p, const char *file, const char *target,
                        unsigned long long size, const char *sha,
                        unsigned int mode)
{
    pkgfile_t *f;

    if (p->nfiles >= MAX_FILES_PER_PKG)
    {
        fprintf(stderr, "cpm: too many files in package %s\n",
                p->name[0] ? p->name : "?");
        return -1;
    }
    f = &p->files[p->nfiles++];
    memset(f, 0, sizeof(*f));
    strncpy(f->file, file, sizeof(f->file) - 1);
    strncpy(f->target, target, sizeof(f->target) - 1);
    f->size = size;
    strncpy(f->sha256, sha, sizeof(f->sha256) - 1);
    f->mode = mode;
    f->is_link = 0;
    return 0;
}

static int pkg_add_link(pkg_t *p, const char *linkpath, const char *linkto)
{
    pkgfile_t *f;

    if (p->nfiles >= MAX_FILES_PER_PKG)
    {
        fprintf(stderr, "cpm: too many entries in package %s\n",
                p->name[0] ? p->name : "?");
        return -1;
    }
    f = &p->files[p->nfiles++];
    memset(f, 0, sizeof(*f));
    strncpy(f->target, linkpath, sizeof(f->target) - 1);
    strncpy(f->link_to, linkto, sizeof(f->link_to) - 1);
    f->is_link = 1;
    return 0;
}

static int validate_stanza(pkg_t *p)
{
    int i;

    if (p->name[0] == '\0' || p->version[0] == '\0' || p->nfiles == 0)
    {
        fprintf(stderr, "cpm: incomplete package stanza in index\n");
        return -1;
    }
    for (i = 0; i < p->nfiles; i++)
    {
        pkgfile_t *f = &p->files[i];

        if (f->target[0] != '/')
        {
            fprintf(stderr, "cpm: bad target path '%s' in %s\n", f->target,
                    p->name);
            return -1;
        }
        if (f->is_link)
        {
            if (f->link_to[0] == '\0')
            {
                fprintf(stderr, "cpm: bad link entry in %s\n", p->name);
                return -1;
            }
        }
        else
        {
            if (f->file[0] == '\0' || strlen(f->sha256) != 64)
            {
                fprintf(stderr, "cpm: bad file entry for %s in %s\n",
                        f->target, p->name);
                return -1;
            }
            if (f->mode == 0)
                f->mode = 0755;
        }
    }
    return 0;
}

/* 返回 0 表示解析成功且没有非法段 */
static int parse_index(const char *text, int *out_n, int *out_bad)
{
    pkg_t *cur = NULL;
    int has_any = 0;
    int bad = 0;
    int n = 0;
    const char *p = text;
    /* 旧式单文件字段暂存 */
    char pend_target[192], pend_file[192], pend_sha[72];
    unsigned long long pend_size = 0;
    int pend_has_size = 0;

    g_npkgs = 0;
    while (*p != '\0')
    {
        const char *start = p;
        const char *nl = strchr(p, '\n');
        char line[1024];
        size_t len;
        char *colon;

        if (nl != NULL)
        {
            len = (size_t)(nl - p);
            p = nl + 1;
        }
        else
        {
            len = strlen(p);
            p += len;
        }
        if (len >= sizeof(line))
            len = sizeof(line) - 1;
        memcpy(line, start, len);
        line[len] = '\0';
        trim_eol(line);
        trim_spaces(line);
        if (line[0] == '\0')
        {
            if (has_any && cur != NULL)
            {
                if (pend_file[0] != '\0')
                {
                    if (pend_target[0] == '\0' || pend_sha[0] == '\0' ||
                        !pend_has_size ||
                        pkg_add_file(cur, pend_file, pend_target, pend_size,
                                     pend_sha, 0755) != 0)
                        bad++;
                }
                if (validate_stanza(cur) == 0)
                {
                    n++;
                    g_npkgs++;
                }
                else
                    bad++;
            }
            has_any = 0;
            cur = NULL;
            continue;
        }
        if (line[0] == '#')
            continue;
        colon = strchr(line, ':');
        if (colon == NULL)
        {
            fprintf(stderr, "cpm: bad index line: %s\n", line);
            bad++;
            continue;
        }
        *colon = '\0';
        trim_spaces(line);
        {
            char *val = colon + 1;
            char *tok[8];
            int ntok;

            trim_spaces(val);
            if (strcmp(line, "Package") == 0)
            {
                if (has_any && cur != NULL)
                {
                    if (pend_file[0] != '\0')
                    {
                        if (pend_target[0] == '\0' || pend_sha[0] == '\0' ||
                            !pend_has_size ||
                            pkg_add_file(cur, pend_file, pend_target,
                                         pend_size, pend_sha, 0755) != 0)
                            bad++;
                    }
                    if (validate_stanza(cur) == 0)
                    {
                        n++;
                        g_npkgs++;
                    }
                    else
                        bad++;
                }
                pend_target[0] = pend_file[0] = pend_sha[0] = '\0';
                pend_size = 0;
                pend_has_size = 0;
                has_any = 1;
                if (g_npkgs < MAX_PKGS)
                {
                    cur = &g_pkgs[g_npkgs];
                    pkg_reset(cur);
                    strncpy(cur->name, val, sizeof(cur->name) - 1);
                }
                else
                {
                    fprintf(stderr, "cpm: too many packages in index\n");
                    bad++;
                    cur = NULL;
                }
                continue;
            }
            if (!has_any || cur == NULL)
                continue;
            if (strcmp(line, "Version") == 0)
            {
                strncpy(cur->version, val, sizeof(cur->version) - 1);
            }
            else if (strcmp(line, "Description") == 0)
            {
                strncpy(cur->desc, val, sizeof(cur->desc) - 1);
            }
            else if (strcmp(line, "Target") == 0)
            {
                strncpy(pend_target, val, sizeof(pend_target) - 1);
            }
            else if (strcmp(line, "Size") == 0)
            {
                pend_size = strtoull(val, NULL, 10);
                pend_has_size = 1;
            }
            else if (strcmp(line, "SHA256") == 0)
            {
                strncpy(pend_sha, val, sizeof(pend_sha) - 1);
            }
            else if (strcmp(line, "File") == 0)
            {
                char copy[1024];

                strncpy(copy, val, sizeof(copy) - 1);
                copy[sizeof(copy) - 1] = '\0';
                ntok = split_ws(copy, tok, 8);
                if (ntok == 1)
                {
                    /* 旧式单文件格式，等 Target/Size/SHA256 到齐 */
                    strncpy(pend_file, tok[0], sizeof(pend_file) - 1);
                }
                else if (ntok >= 4)
                {
                    unsigned int mode = 0755;

                    if (ntok >= 5)
                        mode = (unsigned int)strtoul(tok[4], NULL, 8);
                    if (pkg_add_file(cur, tok[0], tok[1],
                                     strtoull(tok[2], NULL, 10), tok[3],
                                     mode ? mode : 0755) != 0)
                        bad++;
                }
                else
                {
                    fprintf(stderr, "cpm: bad File line: %s\n", line);
                    bad++;
                }
            }
            else if (strcmp(line, "Link") == 0)
            {
                char copy[512];

                strncpy(copy, val, sizeof(copy) - 1);
                copy[sizeof(copy) - 1] = '\0';
                ntok = split_ws(copy, tok, 4);
                if (ntok >= 2)
                {
                    if (pkg_add_link(cur, tok[0], tok[1]) != 0)
                        bad++;
                }
                else
                {
                    fprintf(stderr, "cpm: bad Link line: %s\n", line);
                    bad++;
                }
            }
        }
    }
    if (has_any && cur != NULL)
    {
        if (pend_file[0] != '\0')
        {
            if (pend_target[0] == '\0' || pend_sha[0] == '\0' ||
                !pend_has_size ||
                pkg_add_file(cur, pend_file, pend_target, pend_size,
                             pend_sha, 0755) != 0)
                bad++;
        }
        if (validate_stanza(cur) == 0)
        {
            n++;
            g_npkgs++;
        }
        else
            bad++;
    }
    if (out_bad != NULL)
        *out_bad = bad;
    if (out_n != NULL)
        *out_n = n;
    return bad == 0 ? 0 : -1;
}

static int load_index_file(const char *path, int verbose)
{
    char *text;
    int bad = 0;
    int rc;

    text = read_whole_file(path, NULL);
    if (text == NULL)
    {
        if (verbose)
            fprintf(stderr, "cpm: cannot read %s: %s\n", path,
                    strerror(errno));
        return -1;
    }
    rc = parse_index(text, NULL, &bad);
    free(text);
    return rc;
}

static int load_index_remote(const char *repo, int verbose)
{
    char url[640];
    char *text;
    int rc;

    if (repo_join(repo, "index", url, sizeof(url)) != 0)
    {
        if (verbose)
            fprintf(stderr, "cpm: repository URL too long\n");
        return -1;
    }
    text = fetch_url_to_memory(url, NULL);
    if (text == NULL)
    {
        if (verbose)
            fprintf(stderr, "cpm: cannot download repository index %s: %s\n",
                    url, strerror(errno));
        return -1;
    }
    rc = parse_index(text, NULL, NULL);
    free(text);
    return rc;
}

static int load_available(int verbose)
{
    const char *repo = get_repo_dir();
    char path[640];

    if (path_exists(CPM_CACHE_FILE))
    {
        if (load_index_file(CPM_CACHE_FILE, verbose) == 0)
            return 0;
        if (verbose)
            fprintf(stderr, "cpm: cache invalid, falling back to repository\n");
    }
    if (repo_is_remote(repo))
        return load_index_remote(repo, verbose);
    if (repo_join(repo, "index", path, sizeof(path)) != 0)
    {
        if (verbose)
            fprintf(stderr, "cpm: repository path too long\n");
        return -1;
    }
    return load_index_file(path, verbose);
}

static pkg_t *find_pkg(const char *name)
{
    int i;

    for (i = 0; i < g_npkgs; i++)
    {
        if (strcmp(g_pkgs[i].name, name) == 0)
            return &g_pkgs[i];
    }
    return NULL;
}

/* ======================= 已安装数据库 ======================= */

static void load_installed(void)
{
    char *text = read_whole_file(CPM_DB_FILE, NULL);
    char *p;

    g_ninst = 0;
    if (text == NULL)
        return;
    p = text;
    while (*p != '\0')
    {
        char *nl = strchr(p, '\n');
        char *fields[4];
        int nf = 0;
        char *s;

        if (nl != NULL)
            *nl = '\0';
        trim_eol(p);
        if (p[0] != '\0' && p[0] != '#')
        {
            s = p;
            fields[nf++] = s;
            while (*s != '\0' && nf < 4)
            {
                if (*s == '\t')
                {
                    *s = '\0';
                    fields[nf++] = s + 1;
                }
                s++;
            }
            if (nf == 4 && g_ninst < MAX_INSTALLED)
            {
                installed_t *it = &g_inst[g_ninst];

                memset(it, 0, sizeof(*it));
                strncpy(it->name, fields[0], sizeof(it->name) - 1);
                strncpy(it->version, fields[1], sizeof(it->version) - 1);
                strncpy(it->target, fields[2], sizeof(it->target) - 1);
                strncpy(it->sha256, fields[3], sizeof(it->sha256) - 1);
                g_ninst++;
            }
        }
        if (nl == NULL)
            break;
        p = nl + 1;
    }
    free(text);
}

static int save_installed(void)
{
    size_t cap = 8192;
    size_t off = 0;
    char *buf = (char *)malloc(cap);
    int i;

    if (buf == NULL)
        return -1;
    buf[0] = '\0';
    for (i = 0; i < g_ninst; i++)
    {
        int n;

        if (cap - off < 512)
        {
            size_t ncap = cap * 2;
            char *nb = (char *)realloc(buf, ncap);

            if (nb == NULL)
            {
                free(buf);
                errno = ENOMEM;
                return -1;
            }
            buf = nb;
            cap = ncap;
        }
        n = snprintf(buf + off, cap - off, "%s\t%s\t%s\t%s\n",
                     g_inst[i].name, g_inst[i].version,
                     g_inst[i].target, g_inst[i].sha256);
        if (n < 0 || (size_t)n >= cap - off)
        {
            free(buf);
            errno = ENOSPC;
            return -1;
        }
        off += (size_t)n;
    }
    if (ensure_dir(CPM_STATE_DIR) != 0)
    {
        free(buf);
        return -1;
    }
    i = write_whole_file(CPM_DB_FILE, buf, off);
    free(buf);
    return i;
}

static int count_installed_records(const char *name, const char *version)
{
    int i, cnt = 0;

    for (i = 0; i < g_ninst; i++)
    {
        if (strcmp(g_inst[i].name, name) == 0 &&
            (version == NULL || strcmp(g_inst[i].version, version) == 0))
            cnt++;
    }
    return cnt;
}

static int installed_has_name(const char *name)
{
    return count_installed_records(name, NULL) > 0;
}

/* ======================= 包复制与校验 ======================= */

static const char *g_copy_stage = "";

static int copy_and_hash(const char *src, const char *dst, char hex_out[65],
                         unsigned long long *size_out)
{
    int in = -1, out = -1;
    unsigned char buf[16384];
    sha256_ctx_t ctx;
    unsigned long long total = 0;

    g_copy_stage = "open source";
    in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    g_copy_stage = "open dest";
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (out < 0)
    {
        close(in);
        return -1;
    }
    sha256_init(&ctx);
    for (;;)
    {
        g_copy_stage = "read";
        ssize_t n = read(in, buf, sizeof(buf));

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(in);
            close(out);
            return -1;
        }
        if (n == 0)
            break;
        sha256_update(&ctx, buf, (size_t)n);
        total += (unsigned long long)n;
        {
            size_t off = 0;

            while (off < (size_t)n)
            {
                ssize_t w;

                g_copy_stage = "write";
                w = write(out, buf + off, (size_t)n - off);

                if (w < 0)
                {
                    if (errno == EINTR)
                        continue;
                    close(in);
                    close(out);
                    return -1;
                }
                off += (size_t)w;
            }
        }
    }
    g_copy_stage = "close source";
    close(in);
    g_copy_stage = "close dest";
    if (close(out) != 0)
        return -1;
    {
        uint8_t hash[32];

        sha256_final(&ctx, hash);
        sha256_hex(hash, hex_out);
    }
    *size_out = total;
    return 0;
}

/* ======================= 命令实现 ======================= */

static int cmd_update(void)
{
    const char *repo = get_repo_dir();
    char path[640];
    char *text;
    int n = 0, bad = 0;

    if (repo_join(repo, "index", path, sizeof(path)) != 0)
    {
        fprintf(stderr, "cpm: repository index path too long\n");
        return 1;
    }
    if (repo_is_remote(repo))
    {
        text = fetch_url_to_memory(path, NULL);
        if (text == NULL)
        {
            fprintf(stderr, "cpm: cannot download repository index %s: %s\n",
                    path, strerror(errno));
            return 1;
        }
    }
    else
    {
        text = read_whole_file(path, NULL);
        if (text == NULL)
        {
            fprintf(stderr, "cpm: cannot read repository index %s: %s\n",
                    path, strerror(errno));
            return 1;
        }
    }
    if (parse_index(text, &n, &bad) != 0)
    {
        free(text);
        fprintf(stderr, "cpm: repository index %s has errors\n", path);
        return 1;
    }
    if (ensure_dir(CPM_STATE_DIR) != 0)
    {
        free(text);
        fprintf(stderr, "cpm: cannot create %s: %s\n", CPM_STATE_DIR,
                strerror(errno));
        return 1;
    }
    if (write_whole_file(CPM_CACHE_FILE, text, strlen(text)) != 0)
    {
        free(text);
        fprintf(stderr, "cpm: cannot write %s: %s\n", CPM_CACHE_FILE,
                strerror(errno));
        return 1;
    }
    free(text);
    printf("Updated: %d package(s) loaded from %s\n", n, repo);
    return 0;
}

static void print_installed_mark(const pkg_t *p)
{
    if (installed_has_name(p->name))
    {
        int i;

        for (i = 0; i < g_ninst; i++)
        {
            if (strcmp(g_inst[i].name, p->name) == 0)
            {
                if (strcmp(g_inst[i].version, p->version) == 0)
                    printf(" [installed]");
                else
                    printf(" [installed: %s]", g_inst[i].version);
                break;
            }
        }
    }
}

static int cmd_list(void)
{
    int i;

    if (load_available(1) != 0)
        return 1;
    load_installed();
    if (g_npkgs == 0)
    {
        printf("No packages available. Run 'cpm update' first.\n");
        return 0;
    }
    printf("%-16s %-12s %s\n", "NAME", "VERSION", "DESCRIPTION");
    for (i = 0; i < g_npkgs; i++)
    {
        printf("%-16s %-12s %s", g_pkgs[i].name, g_pkgs[i].version,
               g_pkgs[i].desc);
        print_installed_mark(&g_pkgs[i]);
        printf("\n");
    }
    return 0;
}

static int cmd_search(const char *kw)
{
    int i, found = 0;

    if (load_available(1) != 0)
        return 1;
    load_installed();
    for (i = 0; i < g_npkgs; i++)
    {
        if (ci_contains(g_pkgs[i].name, kw) ||
            ci_contains(g_pkgs[i].desc, kw))
        {
            printf("%-16s %-12s %s\n", g_pkgs[i].name, g_pkgs[i].version,
                   g_pkgs[i].desc);
            found++;
        }
    }
    if (found == 0)
    {
        printf("No package matches '%s'.\n", kw);
        return 1;
    }
    return 0;
}

static int cmd_info(const char *name)
{
    pkg_t *p;
    int i;
    unsigned long long total = 0;
    int nfiles = 0, nlinks = 0;

    if (load_available(1) != 0)
        return 1;
    p = find_pkg(name);
    if (p == NULL)
    {
        fprintf(stderr, "cpm: package '%s' not found\n", name);
        return 1;
    }
    for (i = 0; i < p->nfiles; i++)
    {
        if (p->files[i].is_link)
            nlinks++;
        else
        {
            nfiles++;
            total += p->files[i].size;
        }
    }
    printf("Package:      %s\n", p->name);
    printf("Version:      %s\n", p->version);
    printf("Description:  %s\n", p->desc);
    if (p->nfiles == 1 && !p->files[0].is_link)
    {
        printf("Target:       %s\n", p->files[0].target);
        printf("File:         %s\n", p->files[0].file);
        printf("Size:         %llu\n", p->files[0].size);
        printf("SHA256:       %s\n", p->files[0].sha256);
    }
    else
    {
        printf("Entries:      %d file(s), %d link(s)\n", nfiles, nlinks);
        printf("Total size:   %llu\n", total);
        for (i = 0; i < p->nfiles && i < 12; i++)
        {
            if (p->files[i].is_link)
                printf("  link  %s -> %s\n", p->files[i].target,
                       p->files[i].link_to);
            else
                printf("  file  %s (%llu bytes, mode %o)\n",
                       p->files[i].target, p->files[i].size,
                       p->files[i].mode);
        }
        if (p->nfiles > 12)
            printf("  ... (%d more)\n", p->nfiles - 12);
    }
    load_installed();
    if (!installed_has_name(name))
        printf("Status:       not installed\n");
    else
    {
        for (i = 0; i < g_ninst; i++)
        {
            if (strcmp(g_inst[i].name, name) == 0)
            {
                printf("Status:       installed (%s)\n", g_inst[i].version);
                break;
            }
        }
    }
    return 0;
}

static void unlink_staged(pkg_t *p, int upto)
{
    int i;
    char tmp[420];

    for (i = 0; i < upto; i++)
    {
        if (p->files[i].is_link)
            continue;
        if (strlen(p->files[i].target) + 9 >= sizeof(tmp))
            continue;
        snprintf(tmp, sizeof(tmp), "%s.cpm-new", p->files[i].target);
        unlink(tmp);
    }
}

static int install_one(const char *name)
{
    const char *repo = get_repo_dir();
    pkg_t *p;
    unsigned long long total = 0;
    int i, single;
    int old_cnt;
    int remote = repo_is_remote(repo);

    p = find_pkg(name);
    if (p == NULL)
    {
        fprintf(stderr, "cpm: package '%s' not found\n", name);
        return 1;
    }
    load_installed();
    if (count_installed_records(p->name, p->version) == p->nfiles &&
        count_installed_records(p->name, NULL) == p->nfiles)
    {
        int all_exist = 1;

        for (i = 0; i < p->nfiles; i++)
        {
            if (!path_exists(p->files[i].target))
            {
                all_exist = 0;
                break;
            }
        }
        if (all_exist)
        {
            printf("%s %s is already installed\n", p->name, p->version);
            return 0;
        }
    }

    for (i = 0; i < p->nfiles; i++)
    {
        if (!p->files[i].is_link)
            total += p->files[i].size;
    }
    single = (p->nfiles == 1 && !p->files[0].is_link);

    if (single)
        printf("Fetching %s %s from %s/%s ...\n", p->name, p->version, repo,
               p->files[0].file);
    else
        printf("Fetching %s %s (%d files/links, %llu bytes) ...\n", p->name,
               p->version, p->nfiles, total);

    /* 阶段 1：全部文件复制到临时路径并校验 */
    for (i = 0; i < p->nfiles; i++)
    {
        pkgfile_t *f = &p->files[i];
        char src[640];
        char tmp[420];
        char hex[65];
        unsigned long long size = 0;

        if (f->is_link)
            continue;
        if (repo_join(repo, f->file, src, sizeof(src)) != 0)
        {
            fprintf(stderr, "cpm: package URL too long for %s\n", f->target);
            unlink_staged(p, i);
            return 1;
        }
        if (!remote && !path_exists(src))
        {
            fprintf(stderr, "cpm: package file missing: %s\n", src);
            unlink_staged(p, i);
            return 1;
        }
        if (ensure_parent_dir(f->target) != 0)
        {
            fprintf(stderr, "cpm: cannot create directory for %s: %s\n",
                    f->target, strerror(errno));
            unlink_staged(p, i);
            return 1;
        }
        if (strlen(f->target) + 9 >= sizeof(tmp))
        {
            fprintf(stderr, "cpm: target path too long: %s\n", f->target);
            unlink_staged(p, i);
            return 1;
        }
        snprintf(tmp, sizeof(tmp), "%s.cpm-new", f->target);
        if (remote)
        {
            if (download_and_hash(src, tmp, hex, &size) != 0)
            {
                fprintf(stderr, "cpm: download failed for %s (%s): %s\n",
                        f->target, src, strerror(errno));
                unlink_staged(p, i + 1);
                return 1;
            }
        }
        else if (copy_and_hash(src, tmp, hex, &size) != 0)
        {
            fprintf(stderr, "cpm: copy failed for %s (%s): %s\n", f->target,
                    g_copy_stage, strerror(errno));
            unlink_staged(p, i + 1);
            return 1;
        }
        if (size != f->size)
        {
            fprintf(stderr,
                    "cpm: size mismatch for %s: got %llu, expected %llu\n",
                    f->target, size, f->size);
            unlink_staged(p, i + 1);
            return 1;
        }
        if (!ci_eq(hex, f->sha256))
        {
            fprintf(stderr,
                    "cpm: SHA256 mismatch for %s\n  got:      %s\n  expected: %s\n",
                    f->target, hex, f->sha256);
            unlink_staged(p, i + 1);
            return 1;
        }
        if (chmod(tmp, (mode_t)f->mode) != 0)
        {
            fprintf(stderr, "cpm: chmod failed for %s: %s\n", f->target,
                    strerror(errno));
            unlink_staged(p, i + 1);
            return 1;
        }
    }

    /* 阶段 2：文件就位 + 创建符号链接 */
    for (i = 0; i < p->nfiles; i++)
    {
        pkgfile_t *f = &p->files[i];

        if (f->is_link)
        {
            if (ensure_parent_dir(f->target) != 0)
            {
                fprintf(stderr, "cpm: cannot create directory for %s: %s\n",
                        f->target, strerror(errno));
                return 1;
            }
            unlink(f->target);
            if (symlink(f->link_to, f->target) != 0)
            {
                fprintf(stderr, "cpm: cannot create link %s -> %s: %s\n",
                        f->target, f->link_to, strerror(errno));
                return 1;
            }
        }
        else
        {
            char tmp[420];

            snprintf(tmp, sizeof(tmp), "%s.cpm-new", f->target);
            unlink(f->target);
            if (rename(tmp, f->target) != 0)
            {
                fprintf(stderr, "cpm: cannot move %s into place: %s\n",
                        f->target, strerror(errno));
                unlink(tmp);
                return 1;
            }
        }
    }

    /* 更新已安装数据库：先删除同名旧记录 */
    {
        int r = 0, w = 0;

        for (r = 0; r < g_ninst; r++)
        {
            if (strcmp(g_inst[r].name, p->name) != 0)
            {
                if (w != r)
                    g_inst[w] = g_inst[r];
                w++;
            }
        }
        g_ninst = w;
    }
    for (i = 0; i < p->nfiles; i++)
    {
        pkgfile_t *f = &p->files[i];

        if (g_ninst >= MAX_INSTALLED)
        {
            fprintf(stderr, "cpm: installed database full\n");
            return 1;
        }
        memset(&g_inst[g_ninst], 0, sizeof(g_inst[g_ninst]));
        strncpy(g_inst[g_ninst].name, p->name,
                sizeof(g_inst[g_ninst].name) - 1);
        strncpy(g_inst[g_ninst].version, p->version,
                sizeof(g_inst[g_ninst].version) - 1);
        strncpy(g_inst[g_ninst].target, f->target,
                sizeof(g_inst[g_ninst].target) - 1);
        strncpy(g_inst[g_ninst].sha256, f->is_link ? "-" : f->sha256,
                sizeof(g_inst[g_ninst].sha256) - 1);
        g_ninst++;
    }
    if (save_installed() != 0)
    {
        fprintf(stderr, "cpm: cannot save installed database: %s\n",
                strerror(errno));
        return 1;
    }
    old_cnt = p->nfiles;
    if (single)
        printf("Installed %s %s -> %s\n", p->name, p->version,
               p->files[0].target);
    else
        printf("Installed %s %s (%d entries)\n", p->name, p->version,
               old_cnt);
    return 0;
}

static int cmd_install(int argc, char **argv, int argi)
{
    int fails = 0;

    if (argi >= argc)
    {
        fprintf(stderr, "cpm: install requires a package name\n");
        return 1;
    }
    if (load_available(1) != 0)
        return 1;
    for (; argi < argc; argi++)
        fails += install_one(argv[argi]);
    return fails ? 1 : 0;
}

static int cmd_remove(int argc, char **argv, int argi)
{
    int fails = 0;

    if (argi >= argc)
    {
        fprintf(stderr, "cpm: remove requires a package name\n");
        return 1;
    }
    load_installed();
    for (; argi < argc; argi++)
    {
        const char *name = argv[argi];
        int cnt = 0;
        int r, w = 0;
        char ver[48];
        char first_target[192];

        ver[0] = '\0';
        first_target[0] = '\0';
        for (r = 0; r < g_ninst; r++)
        {
            if (strcmp(g_inst[r].name, name) == 0)
            {
                if (cnt == 0)
                {
                    strncpy(ver, g_inst[r].version, sizeof(ver) - 1);
                    ver[sizeof(ver) - 1] = '\0';
                    strncpy(first_target, g_inst[r].target,
                            sizeof(first_target) - 1);
                    first_target[sizeof(first_target) - 1] = '\0';
                }
                cnt++;
            }
        }
        if (cnt == 0)
        {
            fprintf(stderr, "cpm: package '%s' is not installed\n", name);
            fails++;
            continue;
        }
        for (r = 0; r < g_ninst; r++)
        {
            if (strcmp(g_inst[r].name, name) == 0)
            {
                if (unlink(g_inst[r].target) != 0 && errno != ENOENT)
                {
                    fprintf(stderr, "cpm: cannot remove %s: %s\n",
                            g_inst[r].target, strerror(errno));
                    fails++;
                }
                continue;
            }
            if (w != r)
                g_inst[w] = g_inst[r];
            w++;
        }
        g_ninst = w;
        if (cnt == 1)
            printf("Removed %s %s (%s)\n", name, ver, first_target);
        else
            printf("Removed %s %s (%d entries)\n", name, ver, cnt);
        if (save_installed() != 0)
        {
            fprintf(stderr, "cpm: cannot save installed database: %s\n",
                    strerror(errno));
            fails++;
        }
    }
    return fails ? 1 : 0;
}

static int cmd_installed(void)
{
    int i, j;

    load_installed();
    if (g_ninst == 0)
    {
        printf("No packages installed.\n");
        return 0;
    }
    printf("%-16s %-12s %s\n", "NAME", "VERSION", "TARGET");
    for (i = 0; i < g_ninst; i++)
    {
        int seen = 0;
        int cnt = 0;

        for (j = 0; j < i; j++)
        {
            if (strcmp(g_inst[j].name, g_inst[i].name) == 0)
            {
                seen = 1;
                break;
            }
        }
        if (seen)
            continue;
        for (j = 0; j < g_ninst; j++)
        {
            if (strcmp(g_inst[j].name, g_inst[i].name) == 0)
                cnt++;
        }
        if (cnt == 1)
            printf("%-16s %-12s %s\n", g_inst[i].name, g_inst[i].version,
                   g_inst[i].target);
        else
            printf("%-16s %-12s %s (+%d more)\n", g_inst[i].name,
                   g_inst[i].version, g_inst[i].target, cnt - 1);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *cmd;

    if (argc < 2)
    {
        fputs(usage_text, stdout);
        return 0;
    }
    cmd = argv[1];
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 ||
        strcmp(cmd, "-h") == 0)
    {
        fputs(usage_text, stdout);
        return 0;
    }
    if (strcmp(cmd, "update") == 0)
        return cmd_update();
    if (strcmp(cmd, "list") == 0 || strcmp(cmd, "ls") == 0)
        return cmd_list();
    if (strcmp(cmd, "search") == 0)
    {
        if (argc < 3)
        {
            fprintf(stderr, "cpm: search requires a keyword\n");
            return 1;
        }
        return cmd_search(argv[2]);
    }
    if (strcmp(cmd, "info") == 0 || strcmp(cmd, "show") == 0)
    {
        if (argc < 3)
        {
            fprintf(stderr, "cpm: info requires a package name\n");
            return 1;
        }
        return cmd_info(argv[2]);
    }
    if (strcmp(cmd, "install") == 0)
        return cmd_install(argc, argv, 2);
    if (strcmp(cmd, "remove") == 0 || strcmp(cmd, "uninstall") == 0 ||
        strcmp(cmd, "rm") == 0)
        return cmd_remove(argc, argv, 2);
    if (strcmp(cmd, "installed") == 0 || strcmp(cmd, "list-installed") == 0)
        return cmd_installed();

    fprintf(stderr, "cpm: unknown command '%s'\n", cmd);
    fputs(usage_text, stderr);
    return 1;
}