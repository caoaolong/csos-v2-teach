#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <abi.h>
#include <comp_ipc.h>

/* ---- 用户态系统配置 ---- */
#define SYSTEM_FONT_CFG "/etc/system/font.cfg"
#define FONT_PATH_MAX 128

static char g_font_main[FONT_PATH_MAX];
static char g_font_cjk[FONT_PATH_MAX];

static void set_font_path(char *dst, unsigned long cap, const char *src)
{
    unsigned long i = 0;

    while (i + 1 < cap && src[i] != '\0')
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static long read_text_file(const char *path, char *buf, unsigned long cap)
{
    long fd;
    unsigned long off = 0;

    if (cap == 0)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    while (off + 1 < cap)
    {
        long n = read((int)fd, buf + off, cap - 1 - off);

        if (n == 0)
            break;
        if (n < 0)
        {
            close((int)fd);
            return -1;
        }
        off += (unsigned long)n;
    }
    close((int)fd);
    buf[off] = '\0';
    return (long)off;
}

static void parse_font_cfg(char *text)
{
    char *p = text;

    while (*p != '\0')
    {
        char *line = p;
        char *eq;
        char *end;
        char *val;

        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        end = line;
        while (*end != '\0')
            end++;
        while (end > line &&
               (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
            *--end = '\0';
        while (*line == ' ' || *line == '\t')
            line++;
        if (*line == '\0' || *line == '#')
            continue;
        eq = line;
        while (*eq != '\0' && *eq != '=')
            eq++;
        if (*eq != '=')
            continue;
        *eq = '\0';
        end = line;
        while (*end != '\0')
            end++;
        while (end > line && (end[-1] == ' ' || end[-1] == '\t'))
            *--end = '\0';
        val = eq + 1;
        while (*val == ' ' || *val == '\t')
            val++;
        if (strcmp(line, "font") == 0)
            set_font_path(g_font_main, sizeof(g_font_main), val);
        else if (strcmp(line, "font_cjk") == 0)
            set_font_path(g_font_cjk, sizeof(g_font_cjk), val);
    }
}

/* 用户态系统配置的统一入口:
 * 字体配置 /etc/system/font.cfg。 */
static void load_system_cfg()
{
    static char text[1024];
    long n;

    g_font_main[0] = '\0';
    g_font_cjk[0] = '\0';
    n = read_text_file(SYSTEM_FONT_CFG, text, sizeof(text));
    if (n < 0)
    {
        log_failure("INIT", "read %s failed\n", SYSTEM_FONT_CFG);
        return;
    }
    /* 解析字体配置 */
    parse_font_cfg(text);
    log_success("INIT", "font=%s font_cjk=%s\n", g_font_main, g_font_cjk);
}

static long start_compositor()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"compositor", g_font_main, g_font_cjk, NULL};

        execve("/sbin/compositor", argv, NULL);

        log_failure("INIT", "execve compositor failed\n");
        exit(1);
    }

    log_success("INIT", "compositor started, pid=%ld\n", pid);
    return pid;
}

static long start_term()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"term", NULL};

        execve("/bin/term", argv, NULL);

        log_failure("INIT", "execve term failed\n");
        exit(1);
    }

    log_success("INIT", "term started, pid=%ld\n", pid);
    return pid;
}

/* ---- 应用启动服务：compositor 把启动请求写入 SPAWN_FIFO，init 在此统一
 * fork+exec。init 本身体积小，fork 成本低；应用成为 init 的子进程，
 * 退出后由下面主循环的收割逻辑回收（与此前过继给 init 的行为一致）。 ---- */
static int g_spawnfd = -1;
static uint8_t g_reqbuf[sizeof(spawn_req_t) * 4];
static unsigned long g_reqlen;

static void handle_spawn(const spawn_req_t *req)
{
    long pid = fork();

    if (pid < 0)
    {
        log_failure("INIT", "spawn %s fork failed\n", req->path);
        return;
    }
    if (pid == 0)
    {
        int fd;
        char *const argv[] = {(char *)req->name, NULL};

        for (fd = 3; fd < 256; fd++)
            close(fd);
        execve(req->path, argv, NULL);
        log_failure("INIT", "execve %s failed\n", req->path);
        exit(1);
    }
    log_success("INIT", "spawn %s pid=%ld\n", req->path, pid);
}

/* 读一轮启动请求（非阻塞），返回本轮处理条数 */
static int spawn_service_poll(void)
{
    long n;
    int handled = 0;

    if (g_spawnfd < 0)
        return 0;
    n = read(g_spawnfd, g_reqbuf + g_reqlen, sizeof(g_reqbuf) - g_reqlen);
    if (n <= 0)
        return 0;
    g_reqlen += (unsigned long)n;
    while (g_reqlen >= sizeof(spawn_req_t))
    {
        spawn_req_t req;
        unsigned long rest;

        memcpy(&req, g_reqbuf, sizeof(req));
        rest = g_reqlen - sizeof(spawn_req_t);
        if (rest > 0)
        {
            /* 无 memmove，手写前移（源在后、非重叠方向安全） */
            unsigned long i;

            for (i = 0; i < rest; i++)
                g_reqbuf[i] = g_reqbuf[sizeof(spawn_req_t) + i];
        }
        g_reqlen = rest;
        req.path[sizeof(req.path) - 1] = '\0';
        req.name[sizeof(req.name) - 1] = '\0';
        handle_spawn(&req);
        handled++;
    }
    return handled;
}

int main()
{
    long compositor_pid;
    long term_pid = -1;

    /* 装载用户态系统配置 */
    load_system_cfg();

    if (mkfifo(SPAWN_FIFO, 0) != 0 && errno != EEXIST)
        log_failure("INIT", "mkfifo spawn fifo failed\n");
    g_spawnfd = (int)open(SPAWN_FIFO, O_RDONLY | O_NONBLOCK);
    if (g_spawnfd < 0)
        log_failure("INIT", "open spawn fifo failed\n");

    compositor_pid = start_compositor();

    for (;;)
    {
        int status;
        long pid = wait_nohang(&status);
        int busy = 0;

        if (pid > 0)
        {
            busy = 1;
        }
        else if (pid < 0)
        {
            if (errno == EINTR)
                continue;

            if (errno == ECHILD && compositor_pid < 0)
                break;

            if (errno != ECHILD)
                continue;
        }

        if (pid > 0)
        {

            if (status == 0)
                log_success("INIT", "reaped pid=%ld exit=%d\n", pid, status);
            else
                log_failure("INIT", "reaped pid=%ld exit=%d\n", pid, status);
            if (pid == compositor_pid)
            {
                if (status == 0)
                {
                    log_success("INIT", "compositor exited cleanly, no respawn\n");
                    compositor_pid = -1;
                }
                else
                    compositor_pid = start_compositor();
            }
            if (pid == term_pid)
            {
                if (status == 0)
                {
                    log_success("INIT", "term closed, no respawn\n");
                    term_pid = -1;
                }
                else
                    term_pid = start_term();
            }
        }

        if (spawn_service_poll() > 0)
            busy = 1;
        if (!busy)
            sleep(10);
    }
    return 0;
}
