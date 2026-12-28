/*
 * service - control CLI for the CSOS init service manager
 */
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <service_ipc.h>

static int cmd_to_op(const char *cmd)
{
    if (strcmp(cmd, "list") == 0)
        return SVC_OP_LIST;
    if (strcmp(cmd, "status") == 0)
        return SVC_OP_STATUS;
    if (strcmp(cmd, "start") == 0)
        return SVC_OP_START;
    if (strcmp(cmd, "stop") == 0)
        return SVC_OP_STOP;
    if (strcmp(cmd, "restart") == 0)
        return SVC_OP_RESTART;
    if (strcmp(cmd, "reload") == 0 || strcmp(cmd, "daemon-reload") == 0)
        return SVC_OP_RELOAD;
    if (strcmp(cmd, "enable") == 0)
        return SVC_OP_ENABLE;
    if (strcmp(cmd, "disable") == 0)
        return SVC_OP_DISABLE;
    return -1;
}

static void cmd_usage(void)
{
    fprintf(stderr,
            "usage: service <list|status|start|stop|restart|reload|enable|disable> [name]\n");
}

int main(int argc, char *argv[])
{
    const char *cmd;
    const char *name = NULL;
    int op;
    struct sockaddr_un addr;
    service_req_t req;
    service_resp_t resp;
    int fd;
    long n;
    int tries;

    if (argc < 2)
    {
        cmd = "list";
    }
    else
    {
        cmd = argv[1];
        if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0)
        {
            cmd_usage();
            exit(0);
        }
    }
    op = cmd_to_op(cmd);
    if (op < 0)
    {
        fprintf(stderr, "service: unknown command '%s'\n", cmd);
        cmd_usage();
        exit(2);
    }
    if (op != SVC_OP_LIST && op != SVC_OP_RELOAD)
    {
        if (argc < 3)
        {
            fprintf(stderr, "service: '%s' requires a service name\n", cmd);
            cmd_usage();
            exit(2);
        }
        name = argv[2];
    }
    fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0)
    {
        fprintf(stderr, "service: socket failed (%s)\n", strerror(errno));
        exit(1);
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, SVC_SOCK, sizeof(addr.sun_path) - 1);
    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0)
    {
        fprintf(stderr, "service: cannot connect to %s (%s)\n", SVC_SOCK,
                strerror(errno));
        close(fd);
        exit(1);
    }
    memset(&req, 0, sizeof(req));
    req.magic = SVC_IPC_MAGIC;
    req.version = SVC_IPC_VERSION;
    req.op = (uint32_t)op;
    if (name != NULL)
    {
        strncpy(req.name, name, sizeof(req.name) - 1);
    }
    for (tries = 0; tries < 20; tries++)
    {
        errno = 0;
        n = write(fd, &req, sizeof(req));
        if ((long)n == (long)sizeof(req))
            break;
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && errno == EAGAIN)
        {
            sleep(2);
            continue;
        }
        fprintf(stderr, "service: request write failed (%s)\n",
                strerror(errno));
        close(fd);
        exit(1);
    }
    if ((long)n != (long)sizeof(req))
    {
        fprintf(stderr, "service: short request write\n");
        close(fd);
        exit(1);
    }
    memset(&resp, 0, sizeof(resp));
    for (;;)
    {
        n = read(fd, &resp, sizeof(resp));
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            sleep(2);
            continue;
        }
        break;
    }
    close(fd);
    if (n != (long)sizeof(resp) || resp.magic != SVC_IPC_MAGIC ||
        resp.version != SVC_IPC_VERSION)
    {
        fprintf(stderr, "service: bad response from init\n");
        exit(1);
    }
    resp.msg[sizeof(resp.msg) - 1] = '\0';
    if (resp.msg[0] != '\0')
    {
        if (resp.status < 0)
            fputs(resp.msg, stderr);
        else
            fputs(resp.msg, stdout);
    }
    exit(resp.status < 0 ? 1 : 0);
}
