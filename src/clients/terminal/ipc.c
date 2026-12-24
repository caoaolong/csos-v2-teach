#include "terminal.h"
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

int terminal_handshake(void)
{
    comp_win_t w;
    int tries;
    uint32_t scale;

    if (g_evtfd >= 0 && g_evtfd == g_cmdfd)
        g_evtfd = -1;
    if (g_cmdfd >= 0)
        close(g_cmdfd);
    if (g_evtfd >= 0)
        close(g_evtfd);
    g_cmdfd = -1;
    g_evtfd = -1;
    {
        struct sockaddr_un addr;
        int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);

        if (fd < 0)
            return -1;

        memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, COMP_SOCK, sizeof(addr.sun_path) - 1);
        for (tries = 0; tries < 600; tries++)
        {
            if (connect(fd, (const struct sockaddr *)&addr,
                        sizeof(addr)) == 0)
                break;
            sleep(50);
        }
        if (tries >= 600)
        {
            close(fd);
            return -1;
        }
        g_cmdfd = fd;
        g_evtfd = fd;
    }
    comp_reader_init(&g_evtr);
    {
        /* ASSIGN 认领：cookie 对得上才是自己的帧 */
        uint32_t cookie = hs_cookie();
        comp_assign_t ua;
        int got = 0;

        if (send_create(0, 0, cookie, "terminal") != 0)
            return -1;
        for (tries = 0; tries < 32; tries++)
        {
            if (comp_wait_frame(g_evtfd, &g_evtr, COMP_MSG_WIN_ASSIGN,
                                g_evt_payload, sizeof(g_evt_payload),
                                sizeof(ua), 1500) != 0)
                return -1;
            memcpy(&ua, g_evt_payload, sizeof(ua));
            if (ua.cookie != cookie)
                continue;
            got = 1;
            break;
        }
        if (!got)
            return -1;
    }
    if (comp_wait_frame(g_evtfd, &g_evtr, COMP_MSG_WIN_GEOM,
                        g_evt_payload, sizeof(g_evt_payload),
                        sizeof(w), 1500) != 0)
        return -1;
    memcpy(&w, g_evt_payload, sizeof(w));
    g_wx = w.x;
    g_wy = w.y;
    g_ww = w.w;
    g_wh = w.h;
    scale = w.scale < 1 ? 1 : w.scale;
    if (scale > 4)
        scale = 4;
    g_cw = COMP_FONT_W * scale;
    g_ch = COMP_FONT_H * scale;
    {
        uint32_t sbw = terminal_sbw();
        uint32_t text_w = w.w > sbw ? w.w - sbw : 0;

        g_cols = text_w / g_cw;
    }
    g_rows = w.h / g_ch;
    if (g_cols == 0 || g_rows < 2)
        return -1;
    if (g_cols > TERMINAL_MAX_COLS)
        g_cols = TERMINAL_MAX_COLS;
    if (g_rows > TERMINAL_MAX_ROWS)
        g_rows = TERMINAL_MAX_ROWS;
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
