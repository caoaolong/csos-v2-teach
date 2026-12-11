#ifndef CSOS_COMP_IPC_H
#define CSOS_COMP_IPC_H

#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <string.h>

#define COMP_CMD_FIFO "/pipe/comp-cmd"
#define COMP_EVT_FIFO "/pipe/comp-evt"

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

#define COMP_CMD_PAT "/pipe/comp-cmd."
#define COMP_EVT_PAT "/pipe/comp-evt."
/* 客户端私有握手管：CREATE 时把路径带给 compositor，ASSIGN 只写这条 pipe，
 * 并发启动多个程序时不会互相读到对方的窗口号。 */
#define COMP_HS_PAT "/pipe/comp-hs."

/* compositor -> init 的应用启动请求通道：compositor 只投递请求，
 * 由常驻的 init fork+exec 拉起应用（避免从体积庞大的 compositor 反复 fork） */
#define SPAWN_FIFO "/pipe/spawn-req"

/* 启动请求（定长，单次 write 投递一整条） */
typedef struct spawn_req
{
    char path[56]; /* 可执行文件路径，如 "/bin/term" */
    char name[24]; /* argv[0]，如 "term" */
} spawn_req_t;

/* 拼出私有管道路径（无 snprintf，用手写 utoa；dst 须 ≥64B） */
static inline void comp_pipe_path(char *dst, unsigned long cap,
                                  const char *base, unsigned id)
{
    unsigned long n = 0;
    unsigned long div = 1000000000ul;
    int started = 0;

    while (*base != '\0' && n + 1 < cap)
    {
        dst[n++] = *base++;
    }
    if (id == 0)
    {
        if (n + 1 < cap)
            dst[n++] = '0';
    }
    else
    {
        while (div > 0)
        {
            unsigned d = (unsigned)(id / div);

            if (d != 0 || started)
            {
                if (n + 1 >= cap)
                    break;
                dst[n++] = (char)('0' + d);
                started = 1;
                id -= d * (unsigned)div;
            }
            div /= 10;
        }
    }
    dst[n < cap ? n : cap - 1] = '\0';
}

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
            /* 阻塞 fd 上被信号打断不算失败；继续写完剩余部分 */
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (unsigned long)r;
    }
    return 0;
}

static inline long comp_read_all(int fd, void *buf, unsigned long len)
{
    char *p = (char *)buf;
    unsigned long off = 0;

    while (off < len)
    {
        long r;

        errno = 0;
        r = read(fd, p + off, len - off);
        if (r == 0)
            return -1;
        if (r < 0)
        {
            if (errno == EAGAIN)
            {
                sleep(2);
                continue;
            }
            return -1;
        }
        off += (unsigned long)r;
    }
    return 0;
}

/* 限时读完 len 字节：EAGAIN 退避最多 budget 次（每次 sleep(2)），
 * 读满回 0，超时或失败回 -1。握手阶段用它代替无限等待，
 * 把"静默卡死"变成"快速失败"（调用方 exit，INIT 会回收并打日志）。 */
static inline long comp_read_all_budget(int fd, void *buf, unsigned long len,
                                        int budget)
{
    char *p = (char *)buf;
    unsigned long off = 0;

    while (off < len)
    {
        long r;

        errno = 0;
        r = read(fd, p + off, len - off);
        if (r == 0)
            return -1;
        if (r < 0)
        {
            if (errno == EAGAIN)
            {
                if (budget-- <= 0)
                    return -1;
                sleep(2);
                continue;
            }
            return -1;
        }
        off += (unsigned long)r;
    }
    return 0;
}

/* 发一帧（阻塞写完）。
 * 注意：共享 rendezvous CMD 管道有多个客户端同时写，header 和 payload
 * 必须放进同一次 write，否则两个客户端的帧会交错，compositor 解析到
 * 坏帧后丢弃 CREATE，客户端就会静默等到超时。 */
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
    if (r == -EIO)
        return -2; /* 对端无读者：客户端已退出或还没打开事件管 */
    if (r >= 0)
        return -3; /* 短写：帧已部分写入，流不可恢复 */
    return -4;
}

#define COMP_RBUFSZ 2048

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

/* 客户端 -> compositor：声明指针在自己客户区内的形状 */
static inline long comp_set_cursor(int fd, int shape)
{
    uint8_t s = (uint8_t)shape;

    return comp_send(fd, COMP_MSG_WIN_CURSOR, &s, 1);
}

#endif
