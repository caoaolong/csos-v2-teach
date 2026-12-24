#include <stdbool.h>
#include <abi.h>
#include <kernel/fs/pty.h>
#include <kernel/fs/vfs.h>
#include <kernel/memory/heap.h>
#include <kernel/poll.h>
#include <kernel/sched.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>
#include <kernel/uaccess.h>
#include <signal_abi.h>
#include <sys/ioctl.h>

#define PTY_BUF_SIZE 4096u
#define PTY_LINE_MAX 1024u

typedef struct pty_shared
{
    spinlock_t lock;
    uint8_t in_buf[PTY_BUF_SIZE];
    uint32_t in_head;
    uint32_t in_tail;
    uint32_t in_count;
    uint8_t out_buf[PTY_BUF_SIZE];
    uint32_t out_head;
    uint32_t out_tail;
    uint32_t out_count;
    uint8_t line[PTY_LINE_MAX];
    uint32_t line_len;
    int eof_pending;
    int fg_pgrp;
    int master_open;
    int slave_open;
    int refs;
} pty_shared_t;

typedef struct pty_end
{
    pty_shared_t *sh;
    bool is_master;
} pty_end_t;

static void pty_out_push_locked(pty_shared_t *sh, const uint8_t *p, uint32_t n)
{
    while (n > 0 && sh->out_count < PTY_BUF_SIZE)
    {
        sh->out_buf[sh->out_tail] = *p++;
        sh->out_tail = (sh->out_tail + 1u) % PTY_BUF_SIZE;
        sh->out_count++;
        n--;
    }
}

static void pty_out_str_locked(pty_shared_t *sh, const char *s)
{
    pty_out_push_locked(sh, (const uint8_t *)s,
                        (uint32_t)kernel_strlen(s));
}

static void pty_in_push_locked(pty_shared_t *sh, const uint8_t *p,
                               uint32_t n)
{
    while (n > 0 && sh->in_count < PTY_BUF_SIZE)
    {
        sh->in_buf[sh->in_tail] = *p++;
        sh->in_tail = (sh->in_tail + 1u) % PTY_BUF_SIZE;
        sh->in_count++;
        n--;
    }
}

static void pty_commit_line_locked(pty_shared_t *sh, int add_newline)
{
    uint32_t need = sh->line_len + (add_newline ? 1u : 0u);

    if (need <= PTY_BUF_SIZE - sh->in_count)
    {
        pty_in_push_locked(sh, sh->line, sh->line_len);
        if (add_newline)
        {
            static const uint8_t nl = '\n';

            pty_in_push_locked(sh, &nl, 1);
        }
    }
    sh->line_len = 0;
}

static uint32_t pty_last_char_start(const pty_shared_t *sh)
{
    uint32_t i = sh->line_len;

    if (i == 0)
        return 0;
    i--;
    while (i > 0 && (sh->line[i] & 0xC0u) == 0x80u)
        i--;
    return i;
}

static uint32_t pty_char_cells(uint8_t lead)
{
    return lead >= 0xE0u ? 2u : 1u;
}

static void pty_echo_erase_cells(pty_shared_t *sh, uint32_t cells)
{
    uint32_t i;

    for (i = 0; i < cells; i++)
        pty_out_str_locked(sh, "\b \b");
}

static pty_shared_t *pty_shared_new(void)
{
    pty_shared_t *sh = (pty_shared_t *)kmalloc(sizeof(*sh));

    if (sh == NULL)
        return NULL;
    kernel_memset(sh, 0, (uint32_t)sizeof(*sh));
    spin_lock_init(&sh->lock);
    sh->refs = 1; /* creator reference */
    return sh;
}

static void pty_shared_release(pty_shared_t *sh)
{
    if (sh == NULL)
        return;
    if (__sync_sub_and_fetch(&sh->refs, 1) == 0)
        kfree(sh);
}

static pty_end_t *pty_end_new(pty_shared_t *sh, bool is_master)
{
    pty_end_t *e;
    uint64_t flags;

    if (sh == NULL)
        return NULL;
    e = (pty_end_t *)kmalloc(sizeof(*e));
    if (e == NULL)
        return NULL;
    e->sh = sh;
    e->is_master = is_master;
    flags = spin_lock_irqsave(&sh->lock);
    if (is_master)
        sh->master_open++;
    else
        sh->slave_open++;
    spin_unlock_irqrestore(&sh->lock, flags);
    __sync_fetch_and_add(&sh->refs, 1);
    poll_notify();
    return e;
}

static void pty_end_free(pty_end_t *e)
{
    pty_shared_t *sh;
    uint64_t flags;

    if (e == NULL)
        return;
    sh = e->sh;
    flags = spin_lock_irqsave(&sh->lock);
    if (e->is_master)
        sh->master_open--;
    else
        sh->slave_open--;
    spin_unlock_irqrestore(&sh->lock, flags);
    poll_notify();
    kfree(e);
    pty_shared_release(sh);
}

static vfs_file_t *pty_make_file(pty_shared_t *sh, bool is_master, int flags)
{
    pty_end_t *e;
    vfs_file_t *f;

    if (sh == NULL)
        return NULL;
    e = pty_end_new(sh, is_master);
    if (e == NULL)
        return NULL;
    f = (vfs_file_t *)kmalloc(sizeof(*f));
    if (f == NULL)
    {
        pty_end_free(e);
        return NULL;
    }
    kernel_memset(f, 0, (uint32_t)sizeof(*f));
    f->mnt = NULL;
    f->drv = &pty_driver;
    f->flags = VFS_O_RDWR | (flags & VFS_O_NONBLOCK);
    f->priv = e;
    return f;
}

static int64_t pty_master_read(vfs_file_t *f, void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    uint64_t flags;
    uint64_t n = 0;
    uint8_t *p = (uint8_t *)buf;

    if (e == NULL || !e->is_master)
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    sh = e->sh;
    flags = spin_lock_irqsave(&sh->lock);
    if (sh->out_count == 0)
    {
        int closed = sh->slave_open == 0;

        spin_unlock_irqrestore(&sh->lock, flags);
        return closed ? 0 : VFS_ERR_AGAIN;
    }
    while (n < len && sh->out_count > 0)
    {
        p[n++] = sh->out_buf[sh->out_head];
        sh->out_head = (sh->out_head + 1u) % PTY_BUF_SIZE;
        sh->out_count--;
    }
    spin_unlock_irqrestore(&sh->lock, flags);
    if (n != 0)
        poll_notify();
    return (int64_t)n;
}

static int64_t pty_master_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    uint64_t flags;
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t i;
    int sig_int_pgrp = 0;
    int sig_tstp_pgrp = 0;

    if (e == NULL || !e->is_master || (buf == NULL && len != 0))
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    sh = e->sh;
    flags = spin_lock_irqsave(&sh->lock);
    if (sh->slave_open == 0)
    {
        spin_unlock_irqrestore(&sh->lock, flags);
        return (int64_t)len;
    }
    for (i = 0; i < len; i++)
    {
        uint8_t ch = p[i];

        if (ch == '\r')
            ch = '\n';
        if (ch == '\n')
        {
            pty_out_str_locked(sh, "\n");
            pty_commit_line_locked(sh, 1);
        }
        else if (ch == '\b' || ch == 0x7Fu)
        {
            uint32_t start = pty_last_char_start(sh);

            if (start >= sh->line_len)
                continue;
            pty_echo_erase_cells(sh,
                                 pty_char_cells(sh->line[start]));
            sh->line_len = start;
        }
        else if (ch == 0x03u)
        {
            sh->line_len = 0;
            sh->in_head = sh->in_tail;
            sh->in_count = 0;
            sh->eof_pending = 0;
            if (sh->fg_pgrp > 0)
                sig_int_pgrp = sh->fg_pgrp;
            pty_out_str_locked(sh, "^C\n");
        }
        else if (ch == 0x1Au)
        {
            sh->line_len = 0;
            sh->in_head = sh->in_tail;
            sh->in_count = 0;
            sh->eof_pending = 0;
            if (sh->fg_pgrp > 0)
                sig_tstp_pgrp = sh->fg_pgrp;
            pty_out_str_locked(sh, "^Z\n");
        }
        else if (ch == 0x04u)
        {
            if (sh->line_len == 0)
                sh->eof_pending = 1;
            else
                pty_commit_line_locked(sh, 0);
        }
        else if (ch == 0x15u)
        {
            while (sh->line_len > 0)
            {
                uint32_t start = pty_last_char_start(sh);

                pty_echo_erase_cells(sh,
                                     pty_char_cells(sh->line[start]));
                sh->line_len = start;
            }
        }
        else if (ch == '\t')
        {
            if (sh->line_len + 1u < PTY_LINE_MAX)
            {
                sh->line[sh->line_len++] = ch;
                pty_out_str_locked(sh, "    ");
            }
        }
        else if (ch >= 0x20u)
        {
            if (sh->line_len + 1u < PTY_LINE_MAX)
            {
                sh->line[sh->line_len++] = ch;
                pty_out_push_locked(sh, &ch, 1);
            }
        }
    }
    spin_unlock_irqrestore(&sh->lock, flags);
    if (sig_int_pgrp > 0)
        (void)sched_signal_send_pgrp(sig_int_pgrp, SIGINT, 0, SI_KERNEL);
    if (sig_tstp_pgrp > 0)
        (void)sched_signal_send_pgrp(sig_tstp_pgrp, SIGTSTP, 0, SI_KERNEL);
    poll_notify();
    return (int64_t)len;
}

static int64_t pty_slave_read(vfs_file_t *f, void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    task_t *cur;
    uint64_t flags;
    uint64_t n = 0;
    uint8_t *p = (uint8_t *)buf;

    if (e == NULL || e->is_master)
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    sh = e->sh;
    cur = sched_current();
    flags = spin_lock_irqsave(&sh->lock);
    if (cur != NULL && !cur->is_idle && sh->fg_pgrp == 0 && cur->pgid > 0)
        sh->fg_pgrp = cur->pgid;
    if (sh->in_count == 0)
    {
        if (sh->eof_pending)
        {
            sh->eof_pending = 0;
            spin_unlock_irqrestore(&sh->lock, flags);
            return 0;
        }
        if (sh->master_open == 0)
        {
            spin_unlock_irqrestore(&sh->lock, flags);
            return 0;
        }
        spin_unlock_irqrestore(&sh->lock, flags);
        return VFS_ERR_AGAIN;
    }
    while (n < len && sh->in_count > 0)
    {
        p[n++] = sh->in_buf[sh->in_head];
        sh->in_head = (sh->in_head + 1u) % PTY_BUF_SIZE;
        sh->in_count--;
    }
    spin_unlock_irqrestore(&sh->lock, flags);
    if (n != 0)
        poll_notify();
    return (int64_t)n;
}

static int64_t pty_slave_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    task_t *cur;
    uint64_t flags;
    uint64_t n = 0;
    const uint8_t *p = (const uint8_t *)buf;

    if (e == NULL || e->is_master || (buf == NULL && len != 0))
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    sh = e->sh;
    cur = sched_current();
    flags = spin_lock_irqsave(&sh->lock);
    if (cur != NULL && !cur->is_idle && sh->fg_pgrp == 0 && cur->pgid > 0)
        sh->fg_pgrp = cur->pgid;
    if (sh->master_open == 0)
    {
        spin_unlock_irqrestore(&sh->lock, flags);
        return VFS_ERR_INVAL;
    }
    while (n < len && sh->out_count < PTY_BUF_SIZE)
    {
        sh->out_buf[sh->out_tail] = p[n++];
        sh->out_tail = (sh->out_tail + 1u) % PTY_BUF_SIZE;
        sh->out_count++;
    }
    spin_unlock_irqrestore(&sh->lock, flags);
    if (n != 0)
    {
        poll_notify();
        return (int64_t)n;
    }
    return VFS_ERR_AGAIN;
}

static int64_t pty_file_read(vfs_file_t *f, void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;

    if (e == NULL)
        return VFS_ERR_INVAL;
    return e->is_master ? pty_master_read(f, buf, len)
                        : pty_slave_read(f, buf, len);
}

static int64_t pty_file_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    pty_end_t *e = (pty_end_t *)f->priv;

    if (e == NULL)
        return VFS_ERR_INVAL;
    return e->is_master ? pty_master_write(f, buf, len)
                        : pty_slave_write(f, buf, len);
}

static int pty_poll(vfs_file_t *f, int events)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    uint64_t flags;
    int rev = 0;

    if (e == NULL || e->sh == NULL)
        return POLLERR;
    sh = e->sh;
    flags = spin_lock_irqsave(&sh->lock);
    if (e->is_master)
    {
        if ((events & POLLIN) != 0 &&
            (sh->out_count > 0 || sh->slave_open == 0))
            rev |= POLLIN;
        if ((events & POLLIN) != 0 && sh->slave_open == 0)
            rev |= POLLHUP;
        if ((events & POLLOUT) != 0 && sh->slave_open > 0)
            rev |= POLLOUT;
    }
    else
    {
        if ((events & POLLIN) != 0 &&
            (sh->in_count > 0 || sh->eof_pending || sh->master_open == 0))
            rev |= POLLIN;
        if ((events & POLLOUT) != 0 && sh->out_count < PTY_BUF_SIZE)
            rev |= POLLOUT;
        if (sh->master_open == 0)
            rev |= POLLHUP;
    }
    spin_unlock_irqrestore(&sh->lock, flags);
    return rev & (events | POLLERR | POLLHUP);
}

static int pty_close(vfs_file_t *f)
{
    pty_end_t *e = (pty_end_t *)f->priv;

    if (e == NULL)
        return VFS_OK;
    f->priv = NULL;
    pty_end_free(e);
    return VFS_OK;
}

static int pty_fstat_info(vfs_file_t *f, vfs_stat_info_t *out)
{
    (void)f;
    if (out == NULL)
        return VFS_ERR_INVAL;
    out->mode = 0x2000u | 0620u;
    out->nlink = 1;
    return VFS_OK;
}

static int pty_is_tty(vfs_file_t *f)
{
    pty_end_t *e = (pty_end_t *)f->priv;

    return e != NULL && e->sh != NULL;
}

const fs_driver_t pty_driver = {
    .name = "pty",
    .close = pty_close,
    .read = pty_file_read,
    .write = pty_file_write,
    .fstat_info = pty_fstat_info,
    .poll = pty_poll,
    .is_tty = pty_is_tty,
};

int pty_ioctl(vfs_file_t *f, unsigned long request, uint64_t uarg)
{
    pty_end_t *e = (pty_end_t *)f->priv;
    pty_shared_t *sh;
    uint64_t flags;
    int pgrp;

    if (e == NULL || e->sh == NULL)
        return -EINVAL;
    sh = e->sh;
    if (request == TIOCSPGRP)
    {
        if (copy_from_user(&pgrp, uarg, sizeof(pgrp)) != 0)
            return -EFAULT;
        if (pgrp <= 0)
            return -EINVAL;
        if (!sched_pgrp_exists(pgrp))
            return -ESRCH;
        flags = spin_lock_irqsave(&sh->lock);
        sh->fg_pgrp = pgrp;
        spin_unlock_irqrestore(&sh->lock, flags);
        return 0;
    }
    if (request == TIOCGPGRP)
    {
        flags = spin_lock_irqsave(&sh->lock);
        pgrp = sh->fg_pgrp;
        spin_unlock_irqrestore(&sh->lock, flags);
        if (copy_to_user(uarg, &pgrp, sizeof(pgrp)) != 0)
            return -EFAULT;
        return 0;
    }
    return -ENOTTY;
}

int pty_create(vfs_file_t **master_out, vfs_file_t **slave_out)
{
    pty_shared_t *sh;
    vfs_file_t *master;
    vfs_file_t *slave;

    if (master_out == NULL || slave_out == NULL)
        return VFS_ERR_INVAL;
    *master_out = NULL;
    *slave_out = NULL;
    sh = pty_shared_new();
    if (sh == NULL)
        return VFS_ERR_NOMEM;
    master = pty_make_file(sh, true, VFS_O_NONBLOCK);
    if (master == NULL)
    {
        pty_shared_release(sh);
        return VFS_ERR_NOMEM;
    }
    slave = pty_make_file(sh, false, 0);
    if (slave == NULL)
    {
        pty_close(master);
        pty_shared_release(sh);
        kfree(master);
        return VFS_ERR_NOMEM;
    }
    *master_out = master;
    *slave_out = slave;
    pty_shared_release(sh);
    return VFS_OK;
}
