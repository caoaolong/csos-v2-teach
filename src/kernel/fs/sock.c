#include <stdbool.h>
#include <abi.h>
#include <kernel/fs/sock.h>
#include <kernel/memory/heap.h>
#include <kernel/net/udp.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

/* 每条 IPC 绘制消息占一个槽；32 槽可容纳一个 1024B 输出批次的整帧，
 * 减少客户端在高频绘制时的 EAGAIN 背压次数 */
#define SOCK_QSLOTS 32u
#define SOCK_NAME_MAX 64u
#define SOCK_MAX_BACKLOG 8
#define SOCK_MAX_LISTENERS 8

typedef struct sock_msg
{
    uint16_t len;
    uint8_t data[SOCK_MSG_MAX];
} sock_msg_t;

typedef struct sock_shared
{
    spinlock_t lock;
    int refs; /* 两个端点各持一份 */
    int closed[2];
    uint32_t head[2];
    uint32_t tail[2];
    uint32_t count[2];
    sock_msg_t q[2][SOCK_QSLOTS]; /* q[d]：端点 d 发往对端的方向 */
} sock_shared_t;

typedef struct sock_end
{
    sock_shared_t *sh; /* NULL = 尚未连接 */
    int dir;           /* 0 / 1 */
    bool listening;
    int backlog;
    char name[SOCK_NAME_MAX];
    struct sock_end *pending[SOCK_MAX_BACKLOG]; /* listen 队列里的对端 */
    int npending;
    udp_pcb_t *udp; /* AF_INET/SOCK_DGRAM 端点；非 NULL 时走 UDP 路径 */
} sock_end_t;

typedef struct sock_listener
{
    char name[SOCK_NAME_MAX];
    sock_end_t *end;
} sock_listener_t;

static sock_listener_t g_listeners[SOCK_MAX_LISTENERS];
static spinlock_t g_sock_lock = SPINLOCK_INIT;

static void sock_shared_unref(sock_shared_t *sh)
{
    if (sh != NULL && __sync_sub_and_fetch(&sh->refs, 1) == 0)
        kfree(sh);
}

static void sock_end_close_connected(sock_end_t *e)
{
    sock_shared_t *sh;
    uint64_t flags;

    if (e == NULL)
        return;
    sh = e->sh;
    if (sh != NULL)
    {
        flags = spin_lock_irqsave(&sh->lock);
        sh->closed[e->dir] = 1;
        spin_unlock_irqrestore(&sh->lock, flags);
    }
    kfree(e);
    if (sh != NULL)
        sock_shared_unref(sh);
}

static int64_t sock_read(vfs_file_t *f, void *buf, uint64_t len)
{
    sock_end_t *e = (sock_end_t *)f->priv;
    sock_shared_t *sh;
    uint64_t flags;
    uint32_t peer;
    uint32_t n;
    sock_msg_t *m;

    if (e == NULL || buf == NULL || e->sh == NULL)
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    sh = e->sh;
    peer = (uint32_t)(1 - e->dir);
    flags = spin_lock_irqsave(&sh->lock);
    if (sh->count[peer] == 0)
    {
        int closed = sh->closed[peer];

        spin_unlock_irqrestore(&sh->lock, flags);
        return closed ? 0 : VFS_ERR_AGAIN;
    }
    m = &sh->q[peer][sh->head[peer]];
    n = (uint64_t)m->len < len ? (uint32_t)m->len : (uint32_t)len;
    kernel_memcpy(buf, m->data, n);
    sh->head[peer] = (sh->head[peer] + 1u) % SOCK_QSLOTS;
    sh->count[peer]--;
    spin_unlock_irqrestore(&sh->lock, flags);
    return (int64_t)n;
}

static int64_t sock_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    sock_end_t *e = (sock_end_t *)f->priv;
    sock_shared_t *sh;
    uint64_t flags;
    sock_msg_t *m;
    uint32_t d;
    uint32_t peer;

    if (e == NULL || buf == NULL || e->sh == NULL)
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    if (len > SOCK_MSG_MAX)
        return VFS_ERR_INVAL;
    sh = e->sh;
    d = (uint32_t)e->dir;
    peer = (uint32_t)(1 - e->dir);
    flags = spin_lock_irqsave(&sh->lock);
    if (sh->closed[peer])
    {
        spin_unlock_irqrestore(&sh->lock, flags);
        return VFS_ERR_INVAL; /* 对端已关闭，类似 EPIPE */
    }
    if (sh->count[d] == SOCK_QSLOTS)
    {
        spin_unlock_irqrestore(&sh->lock, flags);
        return VFS_ERR_AGAIN;
    }
    m = &sh->q[d][sh->tail[d]];
    m->len = (uint16_t)len;
    kernel_memcpy(m->data, buf, (uint32_t)len);
    sh->tail[d] = (sh->tail[d] + 1u) % SOCK_QSLOTS;
    sh->count[d]++;
    spin_unlock_irqrestore(&sh->lock, flags);
    return (int64_t)len;
}

static int sock_close(vfs_file_t *f)
{
    sock_end_t *e = (sock_end_t *)f->priv;
    uint64_t flags;
    int i;
    int j;

    if (e == NULL)
        return VFS_OK;
    f->priv = NULL;

    if (e->udp != NULL)
    {
        e->udp->close(e->udp);
        e->udp = NULL;
        kfree(e);
        return VFS_OK;
    }

    if (e->sh != NULL)
    {
        sock_end_close_connected(e);
        return VFS_OK;
    }

    /* 未连接的普通 socket 或监听 socket */
    if (e->listening || e->name[0] != '\0')
    {
        flags = spin_lock_irqsave(&g_sock_lock);
        for (i = 0; i < SOCK_MAX_LISTENERS; i++)
        {
            if (g_listeners[i].end == e)
            {
                g_listeners[i].end = NULL;
                g_listeners[i].name[0] = '\0';
            }
        }
        for (j = 0; j < e->npending; j++)
            sock_end_close_connected(e->pending[j]);
        e->npending = 0;
        spin_unlock_irqrestore(&g_sock_lock, flags);
    }
    kfree(e);
    return VFS_OK;
}

const fs_driver_t sock_driver = {
    .name = "sock",
    .close = sock_close,
    .read = sock_read,
    .write = sock_write,
};

static vfs_file_t *sock_file_new(sock_end_t *e, int flags)
{
    vfs_file_t *f = (vfs_file_t *)kmalloc(sizeof(*f));

    if (f == NULL)
        return NULL;
    kernel_memset(f, 0, (uint32_t)sizeof(*f));
    f->drv = &sock_driver;
    f->flags = VFS_O_RDWR | (flags & VFS_O_NONBLOCK);
    f->priv = e;
    return f;
}

static sock_end_t *sock_end_new()
{
    sock_end_t *e = (sock_end_t *)kmalloc(sizeof(*e));

    if (e == NULL)
        return NULL;
    kernel_memset(e, 0, (uint32_t)sizeof(*e));
    return e;
}

static int sock_pair_ends(sock_end_t **a, sock_end_t **b)
{
    sock_shared_t *sh;
    sock_end_t *e0;
    sock_end_t *e1;
    int i;

    sh = (sock_shared_t *)kmalloc(sizeof(*sh));
    if (sh == NULL)
        return -1;
    kernel_memset(sh, 0, (uint32_t)sizeof(*sh));
    spin_lock_init(&sh->lock);
    sh->refs = 2;
    for (i = 0; i < 2; i++)
    {
        sh->head[i] = 0;
        sh->tail[i] = 0;
        sh->count[i] = 0;
        sh->closed[i] = 0;
    }
    e0 = sock_end_new();
    e1 = sock_end_new();
    if (e0 == NULL || e1 == NULL)
    {
        if (e0 != NULL)
            kfree(e0);
        if (e1 != NULL)
            kfree(e1);
        kfree(sh);
        return -1;
    }
    e0->sh = sh;
    e0->dir = 0;
    e1->sh = sh;
    e1->dir = 1;
    *a = e0;
    *b = e1;
    return 0;
}

int sockpair_create(vfs_file_t **a, vfs_file_t **b, int flags)
{
    sock_end_t *e0;
    sock_end_t *e1;
    vfs_file_t *f0;
    vfs_file_t *f1;

    if (a == NULL || b == NULL)
        return -1;
    *a = NULL;
    *b = NULL;
    if (sock_pair_ends(&e0, &e1) != 0)
        return -1;

    f0 = sock_file_new(e0, flags);
    if (f0 == NULL)
    {
        sock_end_close_connected(e0);
        sock_end_close_connected(e1);
        return -1;
    }
    f1 = sock_file_new(e1, flags);
    if (f1 == NULL)
    {
        f0->priv = NULL;
        sock_end_close_connected(e0);
        sock_end_close_connected(e1);
        kfree(f0);
        return -1;
    }
    *a = f0;
    *b = f1;
    return 0;
}

/* 创建 sock_end_t 对象并绑定 vfs_file_t */
int sock_socket(int flags, vfs_file_t **out)
{
    sock_end_t *e;
    vfs_file_t *f;

    if (out == NULL)
        return VFS_ERR_INVAL;
    *out = NULL;
    e = sock_end_new();
    if (e == NULL)
        return VFS_ERR_NOMEM;
    f = sock_file_new(e, flags);
    if (f == NULL)
    {
        kfree(e);
        return VFS_ERR_NOMEM;
    }
    *out = f;
    return VFS_OK;
}

/* 将 vfs_file_t 的 sock_end_t 插入到 g_listeners 中并设置名称 */
int sock_bind(vfs_file_t *f, const char *name)
{
    sock_end_t *e;
    uint64_t flags;
    uint32_t len = 0;
    int i;
    int slot = -1;

    if (f == NULL || f->drv != &sock_driver || name == NULL)
        return VFS_ERR_INVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->sh != NULL || e->listening || e->name[0] != '\0')
        return VFS_ERR_INVAL;
    while (name[len] != '\0' && len < SOCK_NAME_MAX)
        len++;
    if (len == 0 || len >= SOCK_NAME_MAX)
        return VFS_ERR_INVAL;

    /* 查找空闲槽位并且检查同名槽位是否已经存在 */
    flags = spin_lock_irqsave(&g_sock_lock);
    for (i = 0; i < SOCK_MAX_LISTENERS; i++)
    {
        if (g_listeners[i].end == NULL)
        {
            if (slot < 0)
                slot = i;
        }
        else if (kernel_strcmp(g_listeners[i].name, name) == 0)
        {
            spin_unlock_irqrestore(&g_sock_lock, flags);
            return VFS_ERR_EXIST;
        }
    }
    if (slot < 0)
    {
        spin_unlock_irqrestore(&g_sock_lock, flags);
        return VFS_ERR_NOMEM;
    }

    /* 插入槽位并绑定 sock_end_t */
    kernel_strncpy(g_listeners[slot].name, name, SOCK_NAME_MAX);
    g_listeners[slot].end = e;
    kernel_strncpy(e->name, name, SOCK_NAME_MAX);
    spin_unlock_irqrestore(&g_sock_lock, flags);
    return VFS_OK;
}

/* 将 sock_end_t 设置为监听状态 */
int sock_listen(vfs_file_t *f, int backlog)
{
    sock_end_t *e;

    if (f == NULL || f->drv != &sock_driver)
        return VFS_ERR_INVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->sh != NULL || e->name[0] == '\0')
        return VFS_ERR_INVAL;
    if (backlog < 1)
        backlog = 1;
    if (backlog > SOCK_MAX_BACKLOG)
        backlog = SOCK_MAX_BACKLOG;
    e->backlog = backlog;
    e->listening = true;
    return VFS_OK;
}

int sock_accept(vfs_file_t *f, vfs_file_t **out)
{
    sock_end_t *e;
    sock_end_t *peer;
    vfs_file_t *nf;
    uint64_t flags;
    int i;

    if (f == NULL || f->drv != &sock_driver || out == NULL)
        return VFS_ERR_INVAL;
    *out = NULL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || !e->listening)
        return VFS_ERR_INVAL;

    flags = spin_lock_irqsave(&g_sock_lock);
    if (e->npending == 0)
    {
        spin_unlock_irqrestore(&g_sock_lock, flags);
        return VFS_ERR_AGAIN;
    }
    peer = e->pending[0];
    for (i = 1; i < e->npending; i++)
        e->pending[i - 1] = e->pending[i];
    e->pending[e->npending - 1] = NULL;
    e->npending--;
    spin_unlock_irqrestore(&g_sock_lock, flags);

    nf = sock_file_new(peer, f->flags & VFS_O_NONBLOCK);
    if (nf == NULL)
    {
        sock_end_close_connected(peer);
        return VFS_ERR_NOMEM;
    }
    *out = nf;
    return VFS_OK;
}

int sock_connect(vfs_file_t *f, const char *name)
{
    sock_end_t *e;
    sock_end_t *listener = NULL;
    sock_end_t *ce;
    sock_end_t *se;
    uint64_t flags;
    int i;

    if (f == NULL || f->drv != &sock_driver || name == NULL)
        return VFS_ERR_INVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->udp != NULL || e->sh != NULL || e->listening)
        return VFS_ERR_INVAL;

    flags = spin_lock_irqsave(&g_sock_lock);
    for (i = 0; i < SOCK_MAX_LISTENERS; i++)
    {
        if (g_listeners[i].end != NULL && g_listeners[i].end->listening &&
            kernel_strcmp(g_listeners[i].name, name) == 0)
        {
            listener = g_listeners[i].end;
            break;
        }
    }
    if (listener == NULL)
    {
        spin_unlock_irqrestore(&g_sock_lock, flags);
        return VFS_ERR_NOENT;
    }
    if (listener->npending >= listener->backlog)
    {
        spin_unlock_irqrestore(&g_sock_lock, flags);
        return VFS_ERR_AGAIN;
    }
    if (sock_pair_ends(&ce, &se) != 0)
    {
        spin_unlock_irqrestore(&g_sock_lock, flags);
        return VFS_ERR_NOMEM;
    }
    listener->pending[listener->npending++] = se;
    spin_unlock_irqrestore(&g_sock_lock, flags);

    kfree(e);
    f->priv = ce;
    return VFS_OK;
}

static int64_t sock_unix_xfer_rc(int64_t rc)
{
    if (rc >= 0)
        return rc;

    switch ((int)rc)
    {
    case VFS_ERR_AGAIN:
        return -EAGAIN;
    case VFS_ERR_NOMEM:
        return -ENOMEM;
    default:
        return -EINVAL;
    }
}

/* 已连接 socket 的 send()：UDP 使用 connect 记录的对端，UNIX 使用消息队列。 */
int64_t sock_send(vfs_file_t *f, const void *data, uint64_t len, int flags)
{
    sock_end_t *e;

    (void)flags; /* 当前不支持 MSG_DONTWAIT/MSG_NOSIGNAL 等标志。 */

    if (f == NULL || f->drv != &sock_driver || data == NULL || len == 0)
        return -EINVAL;
    if (len > SOCK_MSG_MAX)
        return -EMSGSIZE;

    e = (sock_end_t *)f->priv;
    if (e == NULL)
        return -EINVAL;

    if (e->udp != NULL)
    {
        if (e->udp->send == NULL)
            return -EINVAL;
        return e->udp->send(e->udp, data, (uint32_t)len);
    }

    if (e->sh == NULL)
        return -ENOTCONN;
    return sock_unix_xfer_rc(sock_write(f, data, len));
}

/* 已连接 socket 的 recv()：不向调用者回填来源地址。 */
int64_t sock_recv(vfs_file_t *f, void *buf, uint64_t cap, int flags)
{
    sock_end_t *e;

    (void)flags;

    if (f == NULL || f->drv != &sock_driver || buf == NULL || cap == 0)
        return -EINVAL;

    e = (sock_end_t *)f->priv;
    if (e == NULL)
        return -EINVAL;

    if (e->udp != NULL)
    {
        if (e->udp->recv == NULL)
            return -EINVAL;
        return e->udp->recv(e->udp, buf,
                            cap > SOCK_MSG_MAX ? SOCK_MSG_MAX : (uint32_t)cap);
    }

    if (e->sh == NULL)
        return -ENOTCONN;
    return sock_unix_xfer_rc(sock_read(f, buf, cap));
}

int sock_udp_create(int flags, vfs_file_t **out)
{
    sock_end_t *e;
    vfs_file_t *f;

    if (out == NULL)
        return VFS_ERR_INVAL;
    *out = NULL;

    e = sock_end_new();
    if (e == NULL)
        return VFS_ERR_NOMEM;
    e->udp = udp_pcb_alloc();
    if (e->udp == NULL)
    {
        kfree(e);
        return VFS_ERR_NOMEM;
    }

    f = sock_file_new(e, flags);
    if (f == NULL)
    {
        e->udp->close(e->udp);
        kfree(e);
        return VFS_ERR_NOMEM;
    }
    *out = f;
    return VFS_OK;
}

int sock_udp_bind(vfs_file_t *f, uint16_t port_host)
{
    sock_end_t *e;

    if (f == NULL || f->drv != &sock_driver)
        return -EINVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->udp == NULL)
        return -EINVAL;
    return e->udp->bind(e->udp, port_host);
}

int sock_udp_connect(vfs_file_t *f, uint32_t ip_be, uint16_t port_host)
{
    sock_end_t *e;

    if (f == NULL || f->drv != &sock_driver)
        return -EINVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->udp == NULL || e->udp->connect == NULL)
        return -EINVAL;
    return e->udp->connect(e->udp, ip_be, port_host);
}

int64_t sock_udp_sendto(vfs_file_t *f, const void *data, uint32_t len,
                        uint32_t dst_ip_be, uint16_t dst_port_host)
{
    sock_end_t *e;

    if (f == NULL || f->drv != &sock_driver || data == NULL)
        return -EINVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->udp == NULL)
        return -EINVAL;
    return e->udp->sendto(e->udp, dst_ip_be, dst_port_host, data, len);
}

int64_t sock_udp_recvfrom(vfs_file_t *f, void *buf, uint32_t cap,
                          uint32_t *src_ip_be, uint16_t *src_port_host)
{
    sock_end_t *e;

    if (f == NULL || f->drv != &sock_driver || buf == NULL)
        return -EINVAL;
    e = (sock_end_t *)f->priv;
    if (e == NULL || e->udp == NULL)
        return -EINVAL;
    return e->udp->recvfrom(e->udp, buf, cap, src_ip_be, src_port_host);
}
