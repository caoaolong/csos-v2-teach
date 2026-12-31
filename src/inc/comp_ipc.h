#ifndef CSOS_COMP_IPC_H
#define CSOS_COMP_IPC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <string.h>
#include <poll.h>

#define COMP_SOCK "/run/compositor"

#define COMP_IPC_MAGIC 0x43504943u

#define COMP_FONT_W 8
#define COMP_FONT_H 16

#define COMP_MSG_FILL 1
#define COMP_MSG_TEXT 2
#define COMP_MSG_CREATE 3
#define COMP_MSG_DESTROY 4
#define COMP_MSG_MOVE_REQ 5
#define COMP_MSG_WIN_GEOM 3
#define COMP_MSG_FOCUS 4
#define COMP_MSG_EXPOSE 5
#define COMP_MSG_EVTS 2
#define COMP_MSG_CURSOR 6
#define COMP_MSG_CLOSE 7
#define COMP_MSG_WIN_ASSIGN 8
#define COMP_MSG_FRAME_DONE 9
#define COMP_MSG_WIN_CURSOR 10 /* 客户端上报指针形状：1 字节 shape */
#define COMP_MSG_FRAME_BEGIN 11 /* C->S：开始一批绘制，compositor 暂不上屏 */
#define COMP_MSG_FRAME_END 12   /* C->S：结束绘制批，compositor 合成并上屏 */
#define COMP_MSG_SCROLL_UP 13   /* C->S：窗口缓冲区内上滚并填充底部 */
#define COMP_MSG_LOCALE 14      /* S->C：当前语言 lang(1 字节：0=en 1=zh) */
#define COMP_MSG_SET_LOCALE 15  /* C->S：设置语言 lang(1 字节)，由 compositor 广播 */
#define COMP_MSG_SET_TIMEZONE 16 /* C->S：设置时区偏移（4 字节小端有符号分钟数） */

/* 客户端光标形状（与 compositor 的 CURSOR_SHAPE_* 一一对应） */
#define COMP_CURSOR_ARROW 0
#define COMP_CURSOR_IBEAM 1
#define COMP_CURSOR_HAND 2
#define COMP_CURSOR_MOVE 3
#define COMP_CURSOR_EW 4
#define COMP_CURSOR_NS 5
#define COMP_CURSOR_NESW 6
#define COMP_CURSOR_NWSE 7
#define COMP_CURSOR_COUNT 8

#define COMP_SPAWN_SOCK "/run/spawn"

#define COMP_SPAWN_MAGIC 0x5350574Eu /* 'SPWN' */
#define COMP_SPAWN_VERSION 2u
#define COMP_SPAWN_OP 1u

typedef struct spawn_req
{
    uint32_t magic;
    uint16_t version;
    uint16_t op;
    uint32_t req_id;
    uint32_t flags;
    char path[56]; /* 可执行文件路径，如 "/bin/terminal" */
    char name[24]; /* argv[0]，如 "terminal" */
    uint32_t uid;  /* 登录会话用户（0=root） */
    uint32_t gid;
    char user[24];
} spawn_req_t;

typedef struct spawn_resp
{
    uint32_t magic;
    uint16_t version;
    uint16_t op;
    uint32_t req_id;
    int32_t status; /* 0=已 fork；<0 = -errno */
    int32_t pid;    /* status==0 时的子进程 pid */
} spawn_resp_t;

#define COMP_MAX_PAYLOAD 2048

typedef struct comp_hdr
{
    uint32_t magic;
    uint16_t type;
    uint16_t len; /* payload 字节数 */
} comp_hdr_t;

typedef struct comp_rect
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} comp_rect_t;

typedef struct comp_win
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    uint32_t scale;
} comp_win_t;

typedef struct comp_scroll
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    uint32_t dy;
    uint32_t color;
} comp_scroll_t;

typedef struct comp_create_req
{
    uint32_t w;
    uint32_t h;
    uint32_t cookie; /* 客户端选的握手 nonce；compositor 原样回在 ASSIGN 里 */
    char name[32];
} comp_create_req_t;

/* WIN_ASSIGN 负载：窗口号 + 回显的 cookie（客户端借此认领自己的 ASSIGN，
   忽略并发/残留握手的错配帧） */
typedef struct comp_assign
{
    uint32_t win_id;
    uint32_t cookie;
} comp_assign_t;

typedef struct comp_cursor
{
    uint32_t x;
    uint32_t y;
} comp_cursor_t;

/* 阻塞等待单个 socket fd 可读（或超时）；用于客户端事件循环。 */
static inline void comp_wait_socket(int fd, int timeout_ms)
{
    struct pollfd pfd;

    if (fd < 0)
    {
        if (timeout_ms > 0)
            sleep((unsigned long)timeout_ms);
        return;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    for (;;)
    {
        int r = poll(&pfd, 1, timeout_ms);

        if (r >= 0)
            return;
        if (errno != EINTR)
            return;
    }
}

/* 阻塞写完 len 字节 */
static inline long comp_write_all(int fd, const void *buf, unsigned long len)
{
    const char *p = (const char *)buf;
    unsigned long off = 0;

    while (off < len)
    {
        long r = write(fd, p + off, len - off);

        if (r == 0)
            return -1;
        if (r < 0)
        {
            /* 信号打断或非阻塞写暂时没有空间：继续写完剩余部分。
             * 现在客户端连接是 SOCK_NONBLOCK，EAGAIN 是正常背压。 */
            if (errno == EINTR || errno == EAGAIN)
            {
                if (errno == EAGAIN)
                {
                    struct pollfd pfd;

                    pfd.fd = fd;
                    pfd.events = POLLOUT;
                    pfd.revents = 0;
                    if (poll(&pfd, 1, 100) > 0 &&
                        (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
                        return -1;
                }
                continue;
            }
            return -1;
        }
        off += (unsigned long)r;
    }
    return 0;
}

static inline long comp_send(int fd, uint16_t type, const void *payload,
                             unsigned long len)
{
    uint8_t buf[sizeof(comp_hdr_t) + COMP_MAX_PAYLOAD];
    unsigned long total;

    if (len > COMP_MAX_PAYLOAD)
        return -1;
    buf[0] = (uint8_t)COMP_IPC_MAGIC;
    buf[1] = (uint8_t)(COMP_IPC_MAGIC >> 8);
    buf[2] = (uint8_t)(COMP_IPC_MAGIC >> 16);
    buf[3] = (uint8_t)(COMP_IPC_MAGIC >> 24);
    buf[4] = (uint8_t)type;
    buf[5] = (uint8_t)(type >> 8);
    buf[6] = (uint8_t)len;
    buf[7] = (uint8_t)(len >> 8);
    if (len > 0)
        memcpy(buf + sizeof(comp_hdr_t), payload, len);
    total = sizeof(comp_hdr_t) + len;
    return comp_write_all(fd, buf, total);
}

/* 批量绘制：BEGIN 与 END 之间 compositor 只更新窗口后备缓冲，不合成上屏，
 * 避免客户端分多条 FILL/TEXT 重绘时露出半成品帧。 */
static inline long comp_begin_frame(int fd)
{
    return comp_send(fd, COMP_MSG_FRAME_BEGIN, NULL, 0);
}

static inline long comp_end_frame(int fd)
{
    return comp_send(fd, COMP_MSG_FRAME_END, NULL, 0);
}

static inline long comp_scroll_up(int fd, const comp_scroll_t *scroll)
{
    return comp_send(fd, COMP_MSG_SCROLL_UP, scroll, sizeof(*scroll));
}

static inline int comp_try_send(int fd, uint16_t type, const void *payload,
                                unsigned long len, uint8_t *scratch)
{
    unsigned long i;
    unsigned long total;
    long r;

    if (len > COMP_MAX_PAYLOAD || scratch == NULL)
        return -1;
    scratch[0] = (uint8_t)COMP_IPC_MAGIC;
    scratch[1] = (uint8_t)(COMP_IPC_MAGIC >> 8);
    scratch[2] = (uint8_t)(COMP_IPC_MAGIC >> 16);
    scratch[3] = (uint8_t)(COMP_IPC_MAGIC >> 24);
    scratch[4] = (uint8_t)type;
    scratch[5] = (uint8_t)(type >> 8);
    scratch[6] = (uint8_t)len;
    scratch[7] = (uint8_t)(len >> 8);
    for (i = 0; i < len; i++)
        scratch[8 + i] = ((const uint8_t *)payload)[i];
    total = 8 + len;
    errno = 0;
    r = write(fd, scratch, total);
    if (r == (long)total)
        return 0;
    if (r < 0 && errno == EAGAIN)
        return 1;
    if (r < 0 && errno == EIO)
        return -2; /* 对端无读者：客户端已退出或还没打开事件端 */
    if (r >= 0)
        return -3; /* 短写：帧已部分写入，流不可恢复 */
    return -4;
}

#define COMP_RBUFSZ (COMP_MAX_PAYLOAD + sizeof(comp_hdr_t))

typedef struct comp_reader
{
    uint8_t buf[COMP_RBUFSZ];
    unsigned long n; /* 已缓存字节数 */
} comp_reader_t;

static inline void comp_reader_init(comp_reader_t *r)
{
    r->n = 0;
}

/* 非阻塞拉一帧：1=拿到，0=稍后重试，-1=对端关闭 */
/* payload 超 cap 时整帧丢弃 */
/* 先解析缓存里已有的字节，不足一帧才读管道：这样缓冲填满时不会用
   read(fd, buf, 0) 去探测（返回 0 会被误当对端关闭，导致客户端假重连）。 */
static inline int comp_reader_feed(comp_reader_t *r, int fd, comp_hdr_t *hdr_out,
                                   uint8_t *payload_out, unsigned long payload_cap)
{
    unsigned long i;
    unsigned long off;
    long rr;
    comp_hdr_t h;
    unsigned long total;
    unsigned long space;

    for (;;)
    {
        off = 0;
        while (off + sizeof(comp_hdr_t) <= r->n)
        {
            uint32_t m = (uint32_t)r->buf[off] |
                         ((uint32_t)r->buf[off + 1] << 8) |
                         ((uint32_t)r->buf[off + 2] << 16) |
                         ((uint32_t)r->buf[off + 3] << 24);

            if (m == COMP_IPC_MAGIC)
                break;
            off++;
        }
        if (off > 0)
        {
            for (i = 0; i + off < r->n; i++)
                r->buf[i] = r->buf[i + off];
            r->n -= off;
        }
        if (r->n >= sizeof(comp_hdr_t))
        {
            h.magic = (uint32_t)r->buf[0] |
                      ((uint32_t)r->buf[1] << 8) |
                      ((uint32_t)r->buf[2] << 16) |
                      ((uint32_t)r->buf[3] << 24);
            h.type = (uint16_t)(r->buf[4] | ((uint16_t)r->buf[5] << 8));
            h.len = (uint16_t)(r->buf[6] | ((uint16_t)r->buf[7] << 8));
            total = sizeof(comp_hdr_t) + h.len;
            if (h.len > COMP_MAX_PAYLOAD || total > COMP_RBUFSZ)
            {
                r->n = 0;
                return 0;
            }
            if (r->n >= total)
            {
                if ((unsigned long)h.len > payload_cap)
                {
                    for (i = 0; i + total < r->n; i++)
                        r->buf[i] = r->buf[i + total];
                    r->n -= total;
                    return 0;
                }
                for (i = 0; i < (unsigned long)h.len; i++)
                    payload_out[i] = r->buf[sizeof(comp_hdr_t) + i];
                for (i = 0; i + total < r->n; i++)
                    r->buf[i] = r->buf[i + total];
                r->n -= total;
                *hdr_out = h;
                return 1;
            }
        }

        space = COMP_RBUFSZ - r->n;
        if (space == 0)
        {
            /* 满缓冲仍拼不出一个合法帧：流已损坏，丢弃缓存重新同步 */
            r->n = 0;
            return 0;
        }
        errno = 0;
        rr = read(fd, r->buf + r->n, space);
        if (rr == 0)
            return -1;
        if (rr < 0)
        {
            if (errno == EAGAIN || errno == EINTR)
                return 0;
            return -1;
        }
        r->n += (unsigned long)rr;
    }
}

/* 等待一条指定类型/长度的帧。SOCK_SEQPACKET 下 read 一次就是一条完整
 * 消息，不能再用“读 8 字节头 + 读负载”的方式拆包。 */
static inline int comp_wait_frame(int fd, comp_reader_t *r, uint16_t type,
                                  uint8_t *payload, unsigned long cap,
                                  unsigned long want_len, int budget)
{
    int tries;

    for (tries = 0; tries < budget; tries++)
    {
        comp_hdr_t h;
        int fr = comp_reader_feed(r, fd, &h, payload, cap);

        if (fr < 0)
            return -1;
        if (fr == 0)
        {
            comp_wait_socket(fd, 2);
            continue;
        }
        if (h.type == type && (unsigned long)h.len == want_len)
            return 0;
    }
    return -1;
}

/* 客户端 -> compositor：声明指针在自己客户区内的形状 */
static inline long comp_set_cursor(int fd, int shape)
{
    uint8_t s = (uint8_t)shape;

    return comp_send(fd, COMP_MSG_WIN_CURSOR, &s, 1);
}

/* 客户端 -> compositor：设置任务栏时钟时区偏移（分钟，东区为正） */
static inline long comp_send_timezone(int fd, int minutes)
{
    uint32_t v = (uint32_t)minutes;
    uint8_t p[4];

    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
    return comp_send(fd, COMP_MSG_SET_TIMEZONE, p, 4);
}

#ifdef __cplusplus
}
#endif

#endif
