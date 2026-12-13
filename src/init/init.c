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

/* ---- 应用启动通道：init 监听 /run/spawn，compositor 连接后投递启动请求。
 * 不再依赖继承的固定 fd；compositor 重启后可以重新连接。 ---- */
static int g_spawn_listen = -1;
static int g_spawnfd = -1;

static void make_spawn_listener(void)
{
    if (g_spawn_listen >= 0)
        return;
    g_spawn_listen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (g_spawn_listen < 0)
    {
        log_failure("INIT", "spawn socket failed errno=%d\n", errno);
        return;
    }
    if (bind(g_spawn_listen, COMP_SPAWN_SOCK) != 0)
    {
        log_failure("INIT", "spawn bind %s failed errno=%d\n", COMP_SPAWN_SOCK,
                    errno);
        close(g_spawn_listen);
        g_spawn_listen = -1;
        return;
    }
    if (listen(g_spawn_listen, 4) != 0)
    {
        log_failure("INIT", "spawn listen failed errno=%d\n", errno);
        close(g_spawn_listen);
        g_spawn_listen = -1;
        return;
    }
    log_success("INIT", "spawn service on %s\n", COMP_SPAWN_SOCK);
}

static void spawn_accept_poll(void)
{
    if (g_spawn_listen < 0)
        return;
    for (;;)
    {
        int fd = accept(g_spawn_listen);

        if (fd < 0)
            break;
        if (g_spawnfd >= 0)
            close(g_spawnfd);
        g_spawnfd = fd;
        log_success("INIT", "spawn client connected\n");
    }
}

static long start_compositor()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"compositor", g_font_main, g_font_cjk, NULL};

        if (g_spawn_listen >= 0)
            close(g_spawn_listen);
        if (g_spawnfd >= 0)
            close(g_spawnfd);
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

/* ---- 应用启动服务：compositor 通过 socketpair 投递启动请求，init 在此
 * 统一 fork+exec。init 本身体积小，fork 成本低；应用成为 init 的子进程，
 * 退出后由主循环的收割逻辑回收。 ---- */
static void send_spawn_resp(uint32_t req_id, int32_t status, int32_t pid)
{
    spawn_resp_t resp;
    int tries;

    if (g_spawnfd < 0)
        return;
    resp.magic = COMP_SPAWN_MAGIC;
    resp.version = COMP_SPAWN_VERSION;
    resp.op = COMP_SPAWN_OP;
    resp.req_id = req_id;
    resp.status = status;
    resp.pid = pid;
    for (tries = 0; tries < 20; tries++)
    {
        long w;

        errno = 0;
        w = write(g_spawnfd, &resp, sizeof(resp));
        if (w == (long)sizeof(resp))
            return;
        if (w < 0 && errno == EAGAIN)
        {
            sleep(2);
            continue;
        }
        break;
    }
    log_failure("INIT", "spawn response failed\n");
}

static void handle_spawn(const spawn_req_t *req)
{
    long pid = fork();

    if (pid < 0)
    {
        log_failure("INIT", "spawn %s fork failed\n", req->path);
        send_spawn_resp(req->req_id, -1, 0);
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
    send_spawn_resp(req->req_id, 0, (int32_t)pid);
}

/* 读一轮启动请求（非阻塞），返回本轮处理条数 */
static int spawn_service_poll(void)
{
    spawn_req_t req;
    int handled = 0;

    spawn_accept_poll();
    if (g_spawnfd < 0)
        return 0;
    for (;;)
    {
        long n;

        errno = 0;
        n = read(g_spawnfd, &req, sizeof(req));
        if (n < 0)
        {
            if (errno == EAGAIN)
                break;
            log_failure("INIT", "spawn read failed errno=%d\n", errno);
            close(g_spawnfd);
            g_spawnfd = -1;
            break;
        }
        if (n == 0)
        {
            /* compositor 退出/重启：关闭旧连接，监听器继续等待新连接 */
            log_failure("INIT", "spawn channel EOF\n");
            close(g_spawnfd);
            g_spawnfd = -1;
            break;
        }
        if (n != (long)sizeof(req) || req.magic != COMP_SPAWN_MAGIC ||
            req.version != COMP_SPAWN_VERSION || req.op != COMP_SPAWN_OP)
        {
            log_failure("INIT", "bad spawn request n=%ld\n", n);
            continue;
        }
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

    make_spawn_listener();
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
