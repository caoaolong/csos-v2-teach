#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <abi.h>
#include <pwd.h>
#include <comp_ipc.h>
#include "service.h"

static int g_spawn_listen = -1;
static int g_spawnfd = -1;

/* 创建 socketpair 监听端 */
static void make_spawn_listener()
{
    struct sockaddr_un addr;

    /* 只允许存在一个监听器 */
    if (g_spawn_listen >= 0)
        return;

    /* 创建 socketpair */
    g_spawn_listen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (g_spawn_listen < 0)
    {
        log_failure("INIT", "spawn socket failed errno=%d\n", errno);
        return;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, COMP_SPAWN_SOCK, sizeof(addr.sun_path) - 1);
    if (bind(g_spawn_listen, (const struct sockaddr *)&addr,
             sizeof(addr)) != 0)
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

/* 循环接收 socketpair 连接 */
static void spawn_accept_poll()
{
    if (g_spawn_listen < 0)
        return;
    /* 非阻塞监听，没有连接时立即返回，且 fd = -1 */
    for (;;)
    {
        int fd = accept(g_spawn_listen, NULL, NULL);

        if (fd < 0)
            break;
        if (g_spawnfd >= 0)
            close(g_spawnfd);
        g_spawnfd = fd;
        log_success("INIT", "spawn client connected\n");
    }
}

/* 拉起 compositor */
static long start_compositor()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"compositor", NULL};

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

/* spawn_req_t 处理函数 */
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
        char env_user[48];
        char env_logname[48];
        char env_home[160];
        const char *envp[6];
        int envc = 0;

        for (fd = 3; fd < 256; fd++)
            close(fd);
        envp[envc++] = "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
        if (req->user[0] != '\0')
        {
            struct passwd *pw = getpwnam(req->user);

            snprintf(env_user, sizeof(env_user), "USER=%s", req->user);
            snprintf(env_logname, sizeof(env_logname), "LOGNAME=%s",
                     req->user);
            envp[envc++] = env_user;
            envp[envc++] = env_logname;
            if (pw != NULL && pw->pw_dir != NULL && pw->pw_dir[0] != '\0')
                snprintf(env_home, sizeof(env_home), "HOME=%s", pw->pw_dir);
            else
                snprintf(env_home, sizeof(env_home), "HOME=/");
            envp[envc++] = env_home;
        }
        envp[envc] = NULL;
        if (req->user[0] != '\0')
        {
            (void)initgroups(req->user, (gid_t)req->gid);
            if (setgid((gid_t)req->gid) != 0 ||
                setuid((uid_t)req->uid) != 0)
            {
                log_failure("INIT", "spawn %s switch user %s failed errno=%d\n",
                            req->path, req->user, errno);
                exit(1);
            }
        }
        execve(req->path, argv, (char *const *)envp);
        log_failure("INIT", "execve %s failed\n", req->path);
        exit(1);
    }
    log_success("INIT", "spawn %s pid=%ld\n", req->path, pid);
    send_spawn_resp(req->req_id, 0, (int32_t)pid);
}

static int spawn_service_poll()
{
    spawn_req_t req;
    int handled = 0;

    spawn_accept_poll();
    /* 连接成功时 g_spawnfd >= 0 */
    if (g_spawnfd < 0)
        return 0;
    for (;;)
    {
        long n;

        errno = 0;
        /* 读取请求内容 */
        n = read(g_spawnfd, &req, sizeof(req));
        /* 内容读取完毕，退出循环 */
        if (n < 0)
        {
            if (errno == EAGAIN)
                break;
            log_failure("INIT", "spawn read failed errno=%d\n", errno);
            close(g_spawnfd);
            g_spawnfd = -1;
            break;
        }
        /* 读取到文件结束符，关闭连接 */
        if (n == 0)
        {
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

    service_init();
    (void)service_load_all();
    make_spawn_listener();
    (void)service_ipc_init();
    compositor_pid = start_compositor();
    (void)service_start_all();

    for (;;)
    {
        int status;
        long pid;
        int busy = 0;

        if (service_tick() > 0)
            busy = 1;
        pid = wait_nohang(&status);

        /* pid > 0：成功回收了一个僵尸子进程，status 是退出码 */
        if (pid > 0)
        {
            busy = 1;

            if (service_on_child_exit((pid_t)pid, status))
                goto reap_done;

            if (status == 0)
                log_success("INIT", "reaped pid=%ld exit=%d\n", pid, status);
            else
                log_failure("INIT", "reaped pid=%ld exit=%d\n", pid, status);

            if (pid == compositor_pid)
            {
                if (status == 0)
                    log_success("INIT", "compositor exited cleanly\n");
                else
                    log_failure("INIT",
                                "compositor crashed (status=%d), no respawn\n",
                                status);
                compositor_pid = -1;
            }
        }
        /* pid < 0：回收失败 */
        else if (pid < 0)
        {
            if (errno == EINTR)
                continue;

            if (errno == ECHILD && compositor_pid < 0)
                break;

            if (errno != ECHILD)
                continue;
        }

reap_done:
        if (service_poll() > 0)
            busy = 1;
        if (spawn_service_poll() > 0)
            busy = 1;
        if (!busy)
            sleep(10);
    }
    return 0;
}
