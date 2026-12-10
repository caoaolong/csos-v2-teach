#include "term.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

int g_cmdfd = -1;
int g_evtfd = -1;
comp_reader_t g_evtr;

uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
comp_hdr_t g_evth;

/* 本次握手的 nonce：高位是 pid（区分并发进程），低 8 位是进程内
   握手序号（区分同进程重连）。ASSIGN 必须回显它才认领。 */
static uint32_t hs_cookie(void)
{
    static unsigned long seq = 0;
    uint32_t pid = (uint32_t)(unsigned long)getpid();

    return (pid << 8) | ((uint32_t)(++seq) & 0xFFu);
}

static int send_create(uint32_t w, uint32_t h, uint32_t cookie,
                       const char *name)
{
    uint8_t p[12 + 32];
    unsigned long n = 0;

    p[0] = (uint8_t)w;
    p[1] = (uint8_t)(w >> 8);
    p[2] = (uint8_t)(w >> 16);
    p[3] = (uint8_t)(w >> 24);
    p[4] = (uint8_t)h;
    p[5] = (uint8_t)(h >> 8);
    p[6] = (uint8_t)(h >> 16);
    p[7] = (uint8_t)(h >> 24);
    p[8] = (uint8_t)cookie;
    p[9] = (uint8_t)(cookie >> 8);
    p[10] = (uint8_t)(cookie >> 16);
    p[11] = (uint8_t)(cookie >> 24);
    while (n < 31 && name[n] != '\0')
    {
        p[12 + n] = (uint8_t)name[n];
        n++;
    }
    p[12 + n] = 0;
    return (int)comp_send(g_cmdfd, COMP_MSG_CREATE, p, 12 + n + 1);
}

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
            return -1;
        if (r < 0)
        {
            if (errno == EAGAIN)
            {
                if (++tries >= 600)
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
        for (tries = 0; tries < 600; tries++)
        {
            g_cmdfd = (int)open(COMP_CMD_FIFO, O_WRONLY);
            if (g_cmdfd >= 0)
                break;
            sleep(50);
        }
        if (g_cmdfd < 0)
            return -1;
        for (tries = 0; tries < 600; tries++)
        {
            g_evtfd = (int)open(COMP_EVT_FIFO, O_RDONLY | O_NONBLOCK);
            if (g_evtfd >= 0)
                break;
            sleep(50);
        }
        if (g_evtfd < 0)
        {
            close(g_cmdfd);
            g_cmdfd = -1;
            return -1;
        }
    }
    /* 先抽干共享 evt 管道里上一轮残留的 ASSIGN：握手中途失败会留下半帧，
       不清掉的话下次会读到别人的窗口号，打开错的私有管道并卡到超时 */
    {
        char junk[32];

        while (read(g_evtfd, junk, sizeof(junk)) > 0)
            ;
    }
    comp_reader_init(&g_evtr);
    {
        /* ASSIGN 认领：cookie 对得上才是自己的帧；并发/残留握手的
           错配帧直接跳过（最多看 32 帧避免无限等）。 */
        uint32_t cookie = hs_cookie();
        uint32_t win_id = 0;
        int got = 0;
        char cpath[64];
        char epath[64];

        if (send_create(0, 0, cookie, "term") != 0)
            return -1;
        for (tries = 0; tries < 32; tries++)
        {
            comp_assign_t ua;

            if (comp_read_all_budget(g_evtfd, &h, sizeof(h), 1500) != 0)
                return -1;
            if (h.magic != COMP_IPC_MAGIC || h.type != COMP_MSG_WIN_ASSIGN ||
                h.len != sizeof(ua))
                return -1;
            if (comp_read_all_budget(g_evtfd, &ua, sizeof(ua), 1500) != 0)
                return -1;
            if (ua.cookie != cookie)
                continue;
            win_id = ua.win_id;
            got = 1;
            break;
        }
        if (!got)
            return -1;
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
            return -1;
        for (tries = 0; tries < 600; tries++)
        {
            g_evtfd = (int)open(epath, O_RDONLY | O_NONBLOCK);
            if (g_evtfd >= 0)
                break;
            sleep(50);
        }
        if (g_evtfd < 0)
        {
            close(g_cmdfd);
            g_cmdfd = -1;
            return -1;
        }
        comp_reader_init(&g_evtr);
    }
    for (tries = 0; tries < 16; tries++)
    {
        if (comp_read_all_budget(g_evtfd, &h, sizeof(h), 1500) != 0)
            return -1;
        if (h.magic != COMP_IPC_MAGIC)
            return -1;
        if (h.type == COMP_MSG_WIN_GEOM && h.len == sizeof(w))
            break;
        if (h.len > sizeof(g_evt_payload))
            return -1;
        if (h.len > 0 &&
            comp_read_all_budget(g_evtfd, g_evt_payload, h.len, 1500) != 0)
            return -1;
        if (tries >= 15)
            return -1;
    }
    if (comp_read_all_budget(g_evtfd, &w, sizeof(w), 1500) != 0)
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
    g_ox = 0;
    g_oy = 0;
    {
        int fd;

        for (fd = 3; fd < 256; fd++)
        {
            if (fd != g_cmdfd && fd != g_evtfd)
                close(fd);
        }
    }
    return 0;
}
