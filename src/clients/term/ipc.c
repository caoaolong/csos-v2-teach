#include "term.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

int g_cmdfd = -1; /* 写：渲染命令 */
int g_evtfd = -1; /* 读：输入事件 */
comp_reader_t g_evtr;

/* 事件负载缓冲放 bss（用户栈仅一页） */
uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
comp_hdr_t g_evth;

/* 建窗请求：0,0=最大化；name 进标题栏 */
static int send_create(uint32_t w, uint32_t h, const char *name)
{
    uint8_t p[8 + 32];
    unsigned long n = 0;

    p[0] = (uint8_t)w;
    p[1] = (uint8_t)(w >> 8);
    p[2] = (uint8_t)(w >> 16);
    p[3] = (uint8_t)(w >> 24);
    p[4] = (uint8_t)h;
    p[5] = (uint8_t)(h >> 8);
    p[6] = (uint8_t)(h >> 16);
    p[7] = (uint8_t)(h >> 24);
    while (n < 31 && name[n] != '\0')
    {
        p[8 + n] = (uint8_t)name[n];
        n++;
    }
    p[8 + n] = 0;
    return (int)comp_send(g_cmdfd, COMP_MSG_CREATE, p, 8 + n + 1);
}

/* 有界读：语义同 comp_read_all，但 EAGAIN 空转超限则放弃。
 * rendezvous 上的 ASSIGN 若丢失（compositor 没处理 CREATE），无限等
 * 只会静默卡死；超限返回 -1 并由调用方报错，term 退出后用户点一下即可重建。 */
static int read_all_timeout(int fd, void *buf, unsigned long len)
{
    char *p = (char *)buf;
    unsigned long off = 0;
    int tries = 0;

    while (off < len)
    {
        long r;

        errno = 0;
        r = read(fd, p + off, len - off);
        if (r == 0)
            return -1; /* 对端关闭 */
        if (r < 0)
        {
            if (errno == EAGAIN)
            {
                if (++tries >= 600) /* 约 30s，与 open 超时同量级 */
                    return -1;
                sleep(50);
                continue;
            }
            return -1;
        }
        off += (unsigned long)r;
    }
    return 0;
}

/* 与 compositor 握手：rendezvous 发 CREATE 取 ASSIGN，切私有对后等 WIN_GEOM */
int term_handshake(void)
{
    comp_hdr_t h;
    comp_win_t w;
    int tries;
    uint32_t scale;

    if (g_cmdfd >= 0)
        close(g_cmdfd);
    if (g_evtfd >= 0)
        close(g_evtfd);
    g_cmdfd = -1;
    g_evtfd = -1;
    {
        int open_err = 0;

        for (tries = 0; tries < 600; tries++)
        {
            g_cmdfd = (int)open(COMP_CMD_FIFO, O_WRONLY);
            if (g_cmdfd >= 0)
                break;
            open_err = errno;
            sleep(50);
        }
        if (g_cmdfd < 0)
        {
            printf("term: open cmd timeout (errno=%d)\n", open_err);
            return -1;
        }
        for (tries = 0; tries < 600; tries++)
        {
            g_evtfd = (int)open(COMP_EVT_FIFO, O_RDONLY | O_NONBLOCK);
            if (g_evtfd >= 0)
                break;
            open_err = errno;
            sleep(50);
        }
        if (g_evtfd < 0)
        {
            printf("term: open evt timeout (errno=%d)\n", open_err);
            close(g_cmdfd);
            g_cmdfd = -1;
            return -1;
        }
    }
    comp_reader_init(&g_evtr);
    /* 先发 CREATE，rendezvous 上等 ASSIGN（u32 win_id），再切私有对 */
    if (send_create(0, 0, "term") != 0)
        return -1;
    if (read_all_timeout(g_evtfd, &h, sizeof(h)) != 0)
    {
        printf("term: ASSIGN timeout\n");
        return -1;
    }
    if (h.magic != COMP_IPC_MAGIC || h.type != COMP_MSG_WIN_ASSIGN ||
        h.len != sizeof(uint32_t))
        return -1;
    {
        uint32_t win_id;
        char cpath[64];
        char epath[64];

        if (read_all_timeout(g_evtfd, &win_id, sizeof(win_id)) != 0)
        {
            printf("term: ASSIGN timeout\n");
            return -1;
        }
        /* win_id 为服务端序号（不设上限）：直接拼私有管道路径 */
        comp_pipe_path(cpath, sizeof(cpath), COMP_CMD_PAT, win_id);
        comp_pipe_path(epath, sizeof(epath), COMP_EVT_PAT, win_id);
        close(g_cmdfd);
        close(g_evtfd);
        g_cmdfd = -1;
        g_evtfd = -1;
        for (tries = 0; tries < 600; tries++)
        {
            g_cmdfd = (int)open(cpath, O_WRONLY);
            if (g_cmdfd >= 0)
                break;
            sleep(50);
        }
        if (g_cmdfd < 0)
        {
            printf("term: open priv cmd timeout\n");
            return -1;
        }
        for (tries = 0; tries < 600; tries++)
        {
            g_evtfd = (int)open(epath, O_RDONLY | O_NONBLOCK);
            if (g_evtfd >= 0)
                break;
            sleep(50);
        }
        if (g_evtfd < 0)
        {
            printf("term: open priv evt timeout\n");
            close(g_cmdfd);
            g_cmdfd = -1;
            return -1;
        }
        comp_reader_init(&g_evtr);
        printf("term: assigned window %u\n", win_id);
    }
    /* 私有对上等首个 WIN_GEOM；中途混入的其它帧只管跳过（至多 16 帧） */
    for (tries = 0; tries < 16; tries++)
    {
        if (comp_read_all(g_evtfd, &h, sizeof(h)) != 0)
            return -1;
        if (h.magic != COMP_IPC_MAGIC)
            return -1;
        if (h.type == COMP_MSG_WIN_GEOM && h.len == sizeof(w))
            break;
        if (h.len > sizeof(g_evt_payload))
            return -1;
        if (h.len > 0 && comp_read_all(g_evtfd, g_evt_payload, h.len) != 0)
            return -1;
        if (tries >= 15)
            return -1;
    }
    if (comp_read_all(g_evtfd, &w, sizeof(w)) != 0)
        return -1;
    g_wx = w.x;
    g_wy = w.y;
    g_ww = w.w;
    g_wh = w.h;
    scale = w.scale < 1 ? 1 : w.scale;
    if (scale > 4)
        scale = 4;
    g_cw = COMP_FONT_W * scale;
    g_ch = COMP_FONT_H * scale;
    g_cols = w.w / g_cw;
    g_rows = w.h / g_ch;
    if (g_cols == 0 || g_rows < 2)
        return -1;
    if (g_cols > TERM_MAX_COLS)
        g_cols = TERM_MAX_COLS;
    if (g_rows > TERM_MAX_ROWS)
        g_rows = TERM_MAX_ROWS;
    /* 左上锚定：网格从 (0,0) 起排，多余像素只留右/下（现代终端铁律） */
    g_ox = 0;
    g_oy = 0;
    /* 关掉从父进程继承的无关 fd（只留标准输入输出与私有对）：
     * 否则每个 term 都攥着历史窗口的管道，既耗尽 FD_MAX，
     * 又让对端永远收不到 EOF（僵尸窗口判不死）。
     * 上限须覆盖内核 FD_MAX（256）。 */
    {
        int fd;

        for (fd = 3; fd < 256; fd++)
        {
            if (fd != g_cmdfd && fd != g_evtfd)
                close(fd);
        }
    }
    printf("term: win %ux%u scale %u grid %ux%u\n",
           w.w, w.h, scale, g_cols, g_rows);
    return 0;
}
