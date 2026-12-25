#include <kernel/gdt.h>
#include <kernel/kernel.h>
#include <kernel/kernel_layout.h>
#include <kernel/serial.h>
#include <kernel/syscall.h>
#include <kernel/acpi.h>
#include <kernel/timer.h>
#include <abi.h>
#include <dirent.h>
#include <parts.h>
#include <stat.h>
#include <kernel/fd.h>
#include <kernel/part/part.h>
#include <kernel/sched.h>
#include <kernel/cred.h>
#include <kernel/signal.h>
#include <kernel/fs/vfs.h>
#include <kernel/gfx/console.h>
#include <kernel/gpu/display.h>
#include <kernel/gpu/bochs.h>
#include <kernel/gpu/virtio_gpu.h>
#include <kernel/user.h>
#include <kernel/cpu.h>
#include <kernel/string.h>
#include <kernel/fs/pipe.h>
#include <kernel/fs/pty.h>
#include <kernel/memory/heap.h>
#include <kernel/memory/vmm.h>
#include <kernel/net/arp.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/icmp.h>
#include <kernel/net/netcfg.h>
#include <kernel/net/tcp.h>
#include <kernel/net/netdev.h>
#include <kernel/net/udp.h>
#include <kernel/net/ipv4.h>
#include <kernel/config.h>
#include <netinfo.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <kernel/fs/sock.h>
#include <kernel/poll.h>
#include <kernel/uaccess.h>
#include <arp.h>
#include <icmp.h>
#include <netcfg.h>

#define MSR_EFER 0xC0000080

#define EFER_SCE (1ULL << 0)

void init_syscall()
{
    set_interrupt_gate(SYSCALL_TRAP_VECTOR,
                       (uint64_t)(uintptr_t)interrupt_handler_syscall,
                       KERNEL_CODE_SEG,
                       GATE_ATTR_P | GATE_ATTR_DPL3 | GATE_TYPE_SYSCALL);
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) & ~EFER_SCE);
    log_success("SYSCALL", "int 0x80 gate ready (vector=%u)\n",
                (unsigned)SYSCALL_TRAP_VECTOR);
}

/* 较大 IO 分块减少大文件写入时 ext4 的 per-chunk 元数据同步开销；
 * 实际缓冲区按当次请求长度裁剪，小 IO 不会分配 256KB。 */
#define SYS_IO_CHUNK 262144u

static void do_sys_write(exception_frame_t *frame)
{
    vfs_file_t *f;
    uint64_t fd = frame->rdi;
    uint64_t ubuf = frame->rsi;
    uint64_t len = frame->rdx;
    uint8_t *kb;
    uint64_t bufsz;
    uint64_t done = 0;
    int err = 0;

    if (len == 0)
    {
        frame->rax = 0;
        return;
    }
    f = fd_get((int)fd);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    bufsz = len < SYS_IO_CHUNK ? len : SYS_IO_CHUNK;
    kb = (uint8_t *)kmalloc((size_t)bufsz);
    if (kb == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    while (done < len)
    {
        uint64_t chunk = len - done;
        int64_t n;

        if (chunk > bufsz)
            chunk = bufsz;
        /* 不持任何内核锁时读用户页：逐页确认映射，坏地址在这里变成 -EFAULT
         * 而不是内核态缺页 */
        if (copy_from_user(kb, ubuf + done, chunk) != 0)
        {
            err = EFAULT;
            break;
        }
        for (;;)
        {
            if (signal_pending_interrupt())
            {
                err = EINTR;
                break;
            }
            n = vfs_write(f, kb, chunk);
            if (n != VFS_ERR_AGAIN)
                break;
            if (f->flags & VFS_O_NONBLOCK)
            {
                err = EAGAIN;
                break;
            }
            yield();
        }
        if (err != 0)
            break;
        if (n < 0)
        {
            if (n == VFS_ERR_PIPE || n == -EPIPE)
            {
                (void)signal_send_current(SIGPIPE, SI_KERNEL);
                err = EPIPE;
                break;
            }
            if (sock_is_tcp(f))
            {
                err = (int)(-n);
                break;
            }
            err = EIO;
            break;
        }
        if (n == 0)
            break;
        done += (uint64_t)n;
        if ((uint64_t)n < chunk)
            break;
    }
    kfree(kb);
    if (done > 0)
        frame->rax = done;
    else if (err != 0)
        frame->rax = (uint64_t)-(int64_t)err;
    else
        frame->rax = 0;
}

static void do_sys_pipe(exception_frame_t *frame)
{
    uint64_t uaddr = frame->rdi;
    vfs_file_t *rf = NULL;
    vfs_file_t *wf = NULL;
    int rfd;
    int wfd;

    if (!user_range_ok(uaddr, sizeof(int) * 2))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (pipe_create(&rf, &wf) != VFS_OK)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    rfd = fd_install(rf);
    if (rfd < 0)
    {
        vfs_close(rf);
        vfs_close(wf);
        frame->rax = (uint64_t)-1;
        return;
    }
    wfd = fd_install(wf);
    if (wfd < 0)
    {
        fd_close(rfd);
        vfs_close(wf);
        frame->rax = (uint64_t)-1;
        return;
    }
    {
        int fds[2];

        fds[0] = rfd;
        fds[1] = wfd;
        if (copy_to_user(uaddr, fds, sizeof(fds)) != 0)
        {
            /* 回写失败：两个描述符都不该留在这个已经拿不到句柄的调用里 */
            fd_close(rfd);
            fd_close(wfd);
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }
    frame->rax = 0;
}

static void do_sys_openpty(exception_frame_t *frame)
{
    uint64_t uaddr = frame->rdi;
    vfs_file_t *mf = NULL;
    vfs_file_t *sf = NULL;
    int fds[2];
    int rfd;
    int sfd;

    if (!user_range_ok(uaddr, sizeof(int) * 2))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (pty_create(&mf, &sf) != VFS_OK)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    rfd = fd_install(mf);
    if (rfd < 0)
    {
        vfs_close(mf);
        vfs_close(sf);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    sfd = fd_install(sf);
    if (sfd < 0)
    {
        fd_close(rfd);
        vfs_close(sf);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    fds[0] = rfd;
    fds[1] = sfd;
    if (copy_to_user(uaddr, fds, sizeof(fds)) != 0)
    {
        fd_close(rfd);
        fd_close(sfd);
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_isatty(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    frame->rax = vfs_file_is_tty(f) ? 1u : 0u;
}

static void do_sys_kill(exception_frame_t *frame)
{
    int rc = signal_do_kill((int)frame->rdi, (int)frame->rsi);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_sigaction(exception_frame_t *frame)
{
    int rc = signal_do_sigaction((int)frame->rdi, frame->rsi,
                                 frame->rdx);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_sigprocmask(exception_frame_t *frame)
{
    int rc = signal_do_sigprocmask((int)frame->rdi, frame->rsi,
                                   frame->rdx);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_sigreturn(exception_frame_t *frame)
{
    if (signal_do_sigreturn(frame) != 0)
        task_exit_current_signal(SIGSEGV);
}

static void do_sys_hwinfo(exception_frame_t *frame)
{
    uint64_t caps = 0;

    if (acpi_has_battery())
        caps |= HWINFO_CAP_BATTERY;
    frame->rax = caps;
}

static void do_sys_alarm(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t now = uptime_ms();
    uint64_t secs = frame->rdi;
    uint64_t prev = 0;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    if (cur->alarm_at_ms > now)
        prev = (cur->alarm_at_ms - now + 999u) / 1000u;
    cur->alarm_at_ms = secs == 0 ? 0 : (now + secs * 1000ULL);
    frame->rax = prev;
}

static void do_sys_pause(exception_frame_t *frame)
{
    while (!signal_pending_interrupt())
        yield();
    frame->rax = (uint64_t)-EINTR;
}

static void do_sys_sigpending(exception_frame_t *frame)
{
    int rc = signal_do_sigpending(frame->rdi);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setpgid(exception_frame_t *frame)
{
    int rc = sched_setpgid((int)frame->rdi, (int)frame->rsi);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_getpgid(exception_frame_t *frame)
{
    int rc = sched_getpgid((int)frame->rdi);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_getpgrp(exception_frame_t *frame)
{
    int rc = sched_getpgrp();

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setsid(exception_frame_t *frame)
{
    int rc = sched_setsid();

    (void)frame;
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_getsid(exception_frame_t *frame)
{
    int rc = sched_getsid((int)frame->rdi);

    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_ioctl(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    int rc;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (f->drv == &pty_driver)
        rc = pty_ioctl(f, (unsigned long)frame->rsi, frame->rdx);
    else
        rc = -ENOTTY;
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_mkfifo(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    int rc;

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    rc = vfs_mkfifo(kpath);
    if (rc == VFS_OK)
    {
        frame->rax = 0;
        return;
    }
    if (rc == VFS_ERR_EXIST)
        frame->rax = (uint64_t)-EEXIST;
    else if (rc == VFS_ERR_NOENT)
        frame->rax = (uint64_t)-ENOENT;
    else if (rc == VFS_ERR_NOMEM)
        frame->rax = (uint64_t)-ENOMEM;
    else
        frame->rax = (uint64_t)-EINVAL;
}

static void do_sys_chdir(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    int rc;

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    rc = vfs_chdir(kpath);
    if (rc == VFS_OK)
    {
        frame->rax = 0;
        return;
    }
    if (rc == VFS_ERR_NOENT)
        frame->rax = (uint64_t)-ENOENT;
    else if (rc == VFS_ERR_NOTDIR)
        frame->rax = (uint64_t)-ENOTDIR;
    else if (rc == VFS_ERR_NOMEM)
        frame->rax = (uint64_t)-ENOMEM;
    else
        frame->rax = (uint64_t)-EINVAL;
}

static void do_sys_getcwd(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t size = frame->rsi;
    char kbuf[VFS_PATH_MAX];
    int rc;

    if (size == 0 || size > VFS_PATH_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!user_range_ok(ubuf, size))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    rc = vfs_getcwd(kbuf, (uint32_t)sizeof(kbuf));
    if (rc == VFS_OK)
    {
        uint32_t len = 0;

        /* 先量长度再写：旧实现边写边判，cwd 超长时会越过用户缓冲区末尾 */
        while (kbuf[len] != '\0')
            len++;
        if ((uint64_t)len + 1 > size)
        {
            frame->rax = (uint64_t)-ERANGE;
            return;
        }
        if (copy_to_user(ubuf, kbuf, (uint64_t)len + 1) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
        frame->rax = 0;
        return;
    }
    if (rc == VFS_ERR_RANGE)
        frame->rax = (uint64_t)-ERANGE;
    else
        frame->rax = (uint64_t)-EINVAL;
}

/* VFS 错误码 -> 用户态 errno（负数）；0 原样返回 */
static uint64_t vfs_rc_to_errno(int rc)
{
    switch (rc)
    {
    case VFS_OK:
        return 0;
    case VFS_ERR_NOENT:
        return (uint64_t)-ENOENT;
    case VFS_ERR_EXIST:
        return (uint64_t)-EEXIST;
    case VFS_ERR_NOTDIR:
        return (uint64_t)-ENOTDIR;
    case VFS_ERR_ISDIR:
        return (uint64_t)-EISDIR;
    case VFS_ERR_NOTEMPTY:
        return (uint64_t)-ENOTEMPTY;
    case VFS_ERR_NOSPC:
        return (uint64_t)-ENOSPC;
    case VFS_ERR_NOMEM:
        return (uint64_t)-ENOMEM;
    case VFS_ERR_BUSY:
        return (uint64_t)-EBUSY;
    case VFS_ERR_NOTSUP:
        return (uint64_t)-ENOTSUP;
    case VFS_ERR_ACCES:
        return (uint64_t)-EACCES;
    case VFS_ERR_PERM:
        return (uint64_t)-EPERM;
    default:
        return (uint64_t)-EINVAL;
    }
}

static void do_sys_unlink(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_unlink(kpath));
}

static void do_sys_mkdir(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_mkdir_mode(kpath, (uint32_t)frame->rsi));
}

static void do_sys_rmdir(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_rmdir(kpath));
}

static void do_sys_rename(exception_frame_t *frame)
{
    char kfrom[VFS_PATH_MAX];
    char kto[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kfrom, (uint32_t)sizeof(kfrom)) != 0 ||
        copy_str_from_user(frame->rsi, kto, (uint32_t)sizeof(kto)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_rename(kfrom, kto));
}

static void do_sys_truncate(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    int64_t len = (int64_t)frame->rsi;

    if (len < 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_truncate(kpath, (uint64_t)len));
}

static void do_sys_ftruncate(exception_frame_t *frame)
{
    vfs_file_t *f;
    int64_t len = (int64_t)frame->rsi;

    if (len < 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_ftruncate(f, (uint64_t)len));
}

static void fill_csos_stat(const vfs_stat_info_t *in, csos_stat_t *out)
{
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    out->size = in->size;
    out->blocks = in->blocks;
    out->is_dir = in->is_dir;
    out->mode = in->mode;
    out->ino = in->ino;
    out->nlink = in->nlink;
    out->uid = in->uid;
    out->gid = in->gid;
    out->atime_sec = (int64_t)in->atime_sec;
    out->mtime_sec = (int64_t)in->mtime_sec;
    out->ctime_sec = (int64_t)in->ctime_sec;
    out->atime_ns = 0;
    out->mtime_ns = 0;
    out->ctime_ns = 0;
    out->_pad = 0;
}

static void do_sys_stat(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    uint64_t ustat = frame->rsi;
    csos_stat_t out;
    vfs_stat_info_t info;
    int rc;

    if (!user_range_ok(ustat, sizeof(csos_stat_t)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    rc = vfs_stat_info(kpath, &info);
    if (rc == VFS_OK)
    {
        fill_csos_stat(&info, &out);
        if (copy_to_user(ustat, &out, sizeof(out)) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }
    frame->rax = vfs_rc_to_errno(rc);
}

static void do_sys_fstat(exception_frame_t *frame)
{
    vfs_file_t *f;
    uint64_t ustat = frame->rsi;
    csos_stat_t out;
    vfs_stat_info_t info;
    int rc;

    if (!user_range_ok(ustat, sizeof(csos_stat_t)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    rc = vfs_fstat_info(f, &info);
    if (rc == VFS_OK)
    {
        fill_csos_stat(&info, &out);
        if (copy_to_user(ustat, &out, sizeof(out)) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }
    frame->rax = vfs_rc_to_errno(rc);
}

static void do_sys_fsync(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_fsync(f));
}

static void do_sys_sync(exception_frame_t *frame)
{
    (void)frame;
    frame->rax = vfs_rc_to_errno(vfs_sync());
}

static void do_sys_chmod(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_chmod(kpath, (uint32_t)frame->rsi));
}

static void do_sys_fchmod(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_fchmod(f, (uint32_t)frame->rsi));
}

static int load_times_from_user(uint64_t utimes, vfs_timespec_t out[2],
                                int *has_times)
{
    csos_timespec_t raw[2];
    int i;

    if (utimes == 0)
    {
        *has_times = 0;
        return 0;
    }
    if (!user_range_ok(utimes, sizeof(raw)))
        return -1;
    if (copy_from_user(raw, utimes, sizeof(raw)) != 0)
        return -1;
    for (i = 0; i < 2; i++)
    {
        out[i].sec = raw[i].tv_sec;
        out[i].nsec = raw[i].tv_nsec;
    }
    *has_times = 1;
    return 0;
}

static void do_sys_utimensat(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    int dirfd = (int)frame->rdi;
    uint64_t upath = frame->rsi;
    uint64_t utimes = frame->rdx;
    int flags = (int)frame->rcx;
    vfs_timespec_t times[2];
    int has_times = 0;

    if (upath == 0)
    {
        vfs_file_t *f = fd_get(dirfd);

        if (f == NULL)
        {
            frame->rax = (uint64_t)-EBADF;
            return;
        }
        if (load_times_from_user(utimes, times, &has_times) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
        frame->rax = vfs_rc_to_errno(
            vfs_futimens(f, has_times ? times : NULL));
        return;
    }
    if (copy_str_from_user(upath, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (kpath[0] != '/' && dirfd != CSOS_AT_FDCWD)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (load_times_from_user(utimes, times, &has_times) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(
        vfs_utimens(kpath, has_times ? times : NULL, flags));
}

static void do_sys_futimens(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    vfs_timespec_t times[2];
    int has_times = 0;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (load_times_from_user(frame->rsi, times, &has_times) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_futimens(f, has_times ? times : NULL));
}

static void do_sys_readlink(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    uint64_t ubuf = frame->rsi;
    uint64_t cap = frame->rdx;
    uint32_t kcap;
    char *kbuf;
    int rc;

    if (cap == 0 || cap > 0x100000u)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    kcap = cap > 4096u ? 4096u : (uint32_t)cap;
    if (!user_range_ok(ubuf, kcap))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kbuf = (char *)kmalloc(kcap);
    if (kbuf == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    rc = vfs_readlink(kpath, kbuf, kcap);
    if (rc < 0)
    {
        kfree(kbuf);
        frame->rax = vfs_rc_to_errno(rc);
        return;
    }
    if (copy_to_user(ubuf, kbuf, (uint64_t)rc) != 0)
    {
        kfree(kbuf);
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kfree(kbuf);
    frame->rax = (uint64_t)rc;
}

static void do_sys_symlink(exception_frame_t *frame)
{
    char ktarget[VFS_PATH_MAX];
    char klink[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, ktarget, (uint32_t)sizeof(ktarget)) != 0 ||
        copy_str_from_user(frame->rsi, klink, (uint32_t)sizeof(klink)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_symlink(ktarget, klink));
}

static void do_sys_getdents(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    uint64_t ubuf = frame->rsi;
    uint64_t cap = frame->rdx;
    vfs_dir_t *d = NULL;
    uint64_t n = 0;
    int rc;

    if (cap == 0 || cap > 1024)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!user_range_ok(ubuf, cap * sizeof(csos_dirent_t)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    rc = vfs_opendir(kpath, &d);
    if (rc != VFS_OK)
    {
        if (rc == VFS_ERR_NOENT)
            frame->rax = (uint64_t)-ENOENT;
        else if (rc == VFS_ERR_NOTDIR)
            frame->rax = (uint64_t)-ENOTDIR;
        else if (rc == VFS_ERR_NOMEM)
            frame->rax = (uint64_t)-ENOMEM;
        else
            frame->rax = (uint64_t)-EINVAL;
        return;
    }
    for (; n < cap; n++)
    {
        vfs_dirent_t e;
        csos_dirent_t ue;
        uint32_t i;

        rc = vfs_readdir(d, &e);
        if (rc != VFS_OK)
            break;
        kernel_memset(&ue, 0, (uint32_t)sizeof(ue));
        for (i = 0; i < CSOS_NAME_MAX; i++)
        {
            ue.name[i] = e.name[i];
            if (e.name[i] == '\0')
                break;
        }
        ue.name[CSOS_NAME_MAX - 1] = '\0';
        ue.is_dir = e.is_dir;
        ue.size = e.size;
        /* 一次拷一条：写不动就停，返回已经写出去的条数 */
        if (copy_to_user(ubuf + n * sizeof(csos_dirent_t), &ue, sizeof(ue)) != 0)
            break;
    }
    vfs_closedir(d);
    frame->rax = n;
}

static void do_sys_parts(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t cap = frame->rsi;
    int total;
    int i;

    if (cap == 0 || cap > 64)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!user_range_ok(ubuf, cap * sizeof(csos_part_t)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    total = part_count();
    for (i = 0; i < total && (uint64_t)i < cap; i++)
    {
        char name[CSOS_PART_NAME_MAX];
        uint64_t sectors = 0;
        char mp[CSOS_PART_MP_MAX];
        char fs[CSOS_PART_FS_MAX];
        csos_part_t up;
        uint32_t k;

        if (part_name(i, name, sizeof(name)) != VFS_OK)
            break;
        part_sectors(i, &sectors);
        mp[0] = '\0';
        fs[0] = '\0';
        vfs_mount_lookup(name, mp, sizeof(mp), fs, sizeof(fs));
        kernel_memset(&up, 0, (uint32_t)sizeof(up));
        for (k = 0; k < CSOS_PART_NAME_MAX; k++)
        {
            up.name[k] = name[k];
            if (name[k] == '\0')
                break;
        }
        up.name[CSOS_PART_NAME_MAX - 1] = '\0';
        up.sectors = sectors;
        for (k = 0; k < CSOS_PART_FS_MAX; k++)
        {
            up.fstype[k] = fs[k];
            if (fs[k] == '\0')
                break;
        }
        up.fstype[CSOS_PART_FS_MAX - 1] = '\0';
        for (k = 0; k < CSOS_PART_MP_MAX; k++)
        {
            up.mountpoint[k] = mp[k];
            if (mp[k] == '\0')
                break;
        }
        up.mountpoint[CSOS_PART_MP_MAX - 1] = '\0';
        if (copy_to_user(ubuf + (uint64_t)i * sizeof(csos_part_t), &up,
                         sizeof(up)) != 0)
            break;
    }
    frame->rax = (uint64_t)i;
}

static void do_sys_modeset(exception_frame_t *frame)
{
    uint64_t w = frame->rdi;
    uint64_t h = frame->rsi;
    int rc;

    if (w == 0 || h == 0 || w > 4096 || h > 4096)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (kernel_strcmp(g_boot_config.render, "bochs") == 0)
        rc = bochs_set_mode((uint32_t)w, (uint32_t)h);
    else if (kernel_strcmp(g_boot_config.render, "virtio-gpu") == 0)
        rc = virtio_gpu_set_mode((uint32_t)w, (uint32_t)h);
    else
        rc = -ENODEV; /* gop：运行时由固件/显示服务处理，不支持直接改模式 */
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_fbmap(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t base;
    uint64_t size;
    uint64_t pa_start;
    uint64_t off;
    uint64_t map_len;
    uint64_t va;
    uint64_t irqf;

    if (cur == NULL || cur->pgdir == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    vmm_framebuffer_info(&base, &size, NULL, NULL, NULL, NULL, NULL);
    if (base == 0 || size == 0)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    pa_start = base & ~(PAGE_SIZE - 1);
    off = base - pa_start;
    map_len = (off + size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (off + size < off || off + size > USER_FB_MAX_SIZE)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    irqf = irq_save();
    for (va = USER_FB_BASE; va < USER_FB_BASE + map_len; va += PAGE_SIZE)
    {
        if (map_page(va, pa_start + (va - USER_FB_BASE),
                     PTE_PRESENT | PTE_WRITABLE | PTE_USER |
                         PTE_WRITE_THROUGH | PTE_GLOBAL) != 0)
            break;
    }
    if (va != USER_FB_BASE + map_len)
    {
        unmap_user_range(USER_FB_BASE, va);
        irq_restore(irqf);
        frame->rax = (uint64_t)-1;
        return;
    }
    irq_restore(irqf);
    frame->rax = USER_FB_BASE + off;
}

static void do_sys_fbctl(exception_frame_t *frame)
{
    uint64_t op = frame->rdi;

    if (op == FB_ACQUIRE)
        fb_console_detach();
    else if (op == FB_RELEASE)
        fb_console_attach();
    else if (op == FB_WAIT_VBLANK)
        display_wait_vblank();
    else if (op == FB_FLUSH)
        display_flush();
    else if (op == FB_FLUSH_RECT)
    {
        uint64_t x = frame->rsi;
        uint64_t y = frame->rdx;
        uint64_t w = frame->rcx;
        uint64_t h = frame->r8;

        if (x > 0xFFFFFFFFull || y > 0xFFFFFFFFull ||
            w > 0xFFFFFFFFull || h > 0xFFFFFFFFull)
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        display_flush_rect((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h);
    }
    else
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    frame->rax = 0;
}

static void do_sys_exit(exception_frame_t *frame)
{
    const char *nm = sched_current() != NULL && sched_current()->name != NULL
                         ? sched_current()->name
                         : "?";
    unsigned long long code = (unsigned long long)frame->rdi;

    if (code == 0)
        log_success("USER", "task '%s' exit(%llu)\n", nm, code);
    else
        log_failure("USER", "task '%s' exit(%llu)\n", nm, code);
    task_exit_current((int)frame->rdi);
}

static void do_sys_fork(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    task_t *child;
    uint64_t *pgdir;

    if (cur == NULL || cur->pgdir == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    child = task_alloc_fork(frame);
    if (child == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    pgdir = vmm_new_user_pml4(USER_IMAGE_BASE, USER_IMAGE_END);
    if (pgdir == NULL)
    {
        task_abort_fork(child);
        frame->rax = (uint64_t)-1;
        return;
    }
    if (vmm_clone_user_range(pgdir, cur->pgdir, USER_IMAGE_BASE, USER_IMAGE_END) != 0 ||
        vmm_clone_user_mapping(pgdir, cur->pgdir, USER_STACK_LIMIT,
                               USER_STACK_MAX_SIZE) != 0)
    {
        vmm_free_user_pml4(pgdir, USER_IMAGE_BASE, USER_IMAGE_END);
        task_abort_fork(child);
        frame->rax = (uint64_t)-1;
        return;
    }
    if (user_img_inherit(child, cur) != 0)
    {
        /* 段表拷贝失败：页面都已共享，撤子需连同新页目录一起回滚 */
        vmm_free_user_pml4(pgdir, USER_IMAGE_BASE, USER_IMAGE_END);
        task_abort_fork(child);
        frame->rax = (uint64_t)-1;
        return;
    }
    child->pgdir = pgdir;
    if (user_mmap_clone(child, cur) != 0)
    {
        vmm_free_user_pml4(pgdir, USER_IMAGE_BASE, USER_IMAGE_END);
        child->pgdir = NULL;
        task_abort_fork(child);
        frame->rax = (uint64_t)-1;
        return;
    }

    vmm_flush_tlb_all();
    child->heap_base = cur->heap_base;
    child->heap_brk = cur->heap_brk;
    fd_clone_table(child, cur);
    task_enqueue(child);
    frame->rax = (uint64_t)child->pid;
}

static void do_sys_wait(exception_frame_t *frame)
{
    int target_pid = (int)frame->rdi;
    uint64_t ustatus = frame->rsi;
    int options = (int)frame->rdx;
    int nohang = (options & WNOHANG) != 0;
    int pid;
    int code;

    if ((options & ~(WNOHANG | WUNTRACED | WCONTINUED)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (ustatus != 0 && !user_range_ok(ustatus, sizeof(int)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (signal_pending_interrupt())
    {
        frame->rax = (uint64_t)-EINTR;
        return;
    }
    for (;;)
    {
        int r = sched_wait_reap(target_pid, options, &pid, &code);

        if (r < 0)
        {
            frame->rax = (uint64_t)-ECHILD;
            return;
        }
        if (r > 0)
        {
            if (ustatus != 0 &&
                copy_to_user(ustatus, &code, sizeof(code)) != 0)
            {
                frame->rax = (uint64_t)-EFAULT;
                return;
            }
            frame->rax = (uint64_t)pid;
            return;
        }
        if (nohang)
        {
            frame->rax = 0;
            return;
        }
        yield();
        if (signal_pending_interrupt())
        {
            frame->rax = (uint64_t)-EINTR;
            return;
        }
    }
}

static void do_sys_getpid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = cur != NULL ? (uint64_t)cur->pid : (uint64_t)-1;
}

static void do_sys_getppid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = (cur != NULL && cur->parent != NULL)
                     ? (uint64_t)cur->parent->pid
                     : (uint64_t)-1;
}

static void do_sys_sleep(exception_frame_t *frame)
{
    uint64_t total = frame->rdi;
    uint64_t start = uptime_ms();

    if (signal_pending_interrupt())
    {
        frame->rax = (uint64_t)-EINTR;
        return;
    }
    while (total > 0)
    {
        uint64_t elapsed = uptime_ms() - start;

        if (elapsed >= total)
            break;
        msleep(total - elapsed);
        if (signal_pending_interrupt())
        {
            frame->rax = (uint64_t)-EINTR;
            return;
        }
    }
    frame->rax = 0;
}

static void do_sys_time_ms(exception_frame_t *frame)
{
    (void)frame;
    frame->rax = uptime_ms();
}

static void do_sys_read(exception_frame_t *frame)
{
    vfs_file_t *f;
    uint64_t fd = frame->rdi;
    uint64_t ubuf = frame->rsi;
    uint64_t len = frame->rdx;
    uint8_t *kb;
    uint64_t bufsz;
    uint64_t done = 0;
    int err = 0;

    if (len == 0)
    {
        frame->rax = 0;
        return;
    }
    f = fd_get((int)fd);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    bufsz = len < SYS_IO_CHUNK ? len : SYS_IO_CHUNK;
    kb = (uint8_t *)kmalloc((size_t)bufsz);
    if (kb == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    while (done < len)
    {
        uint64_t chunk = len - done;
        int64_t n;

        if (chunk > bufsz)
            chunk = bufsz;
        for (;;)
        {
            if (signal_pending_interrupt())
            {
                err = EINTR;
                break;
            }
            n = vfs_read(f, kb, chunk);
            if (n != VFS_ERR_AGAIN)
                break;
            if (f->flags & VFS_O_NONBLOCK)
            {
                err = EAGAIN;
                break;
            }
            yield();
        }
        if (err != 0)
            break;
        if (n < 0)
        {
            if (sock_is_tcp(f))
            {
                err = (int)(-n);
                break;
            }
            err = EIO;
            break;
        }
        if (n == 0)
            break;
        /* 不持锁时写用户页：映射已逐页确认，不会撞上文件系统锁或缺页 */
        if (copy_to_user(ubuf + done, kb, (uint64_t)n) != 0)
        {
            err = EFAULT;
            break;
        }
        done += (uint64_t)n;
        if ((uint64_t)n < chunk)
            break;
    }
    kfree(kb);
    if (done > 0)
        frame->rax = done;
    else if (err != 0)
        frame->rax = (uint64_t)-(int64_t)err;
    else
        frame->rax = 0;
}

static void do_sys_open(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    vfs_file_t *vf = NULL;
    int fd;
    int rc;
    uint64_t flags = frame->rsi;

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }

    rc = vfs_open_mode(kpath, (int)flags, (uint32_t)frame->rdx, &vf);
    if (rc != VFS_OK)
    {
        frame->rax = vfs_rc_to_errno(rc);
        return;
    }
    fd = fd_install(vf);
    if (fd < 0)
    {
        vfs_close(vf);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    frame->rax = (uint64_t)fd;
}

static void do_sys_close(exception_frame_t *frame)
{
    if (fd_close((int)frame->rdi) != VFS_OK)
        frame->rax = (uint64_t)-EBADF;
    else
        frame->rax = 0;
}

static void do_sys_dup2(exception_frame_t *frame)
{
    int r = fd_dup2((int)frame->rdi, (int)frame->rsi);

    frame->rax = r < 0 ? (uint64_t)-EBADF : (uint64_t)r;
}

static void do_sys_dup(exception_frame_t *frame)
{
    int r = fd_dup((int)frame->rdi);

    frame->rax = r < 0 ? (uint64_t)-EBADF : (uint64_t)r;
}

static void do_sys_lseek(exception_frame_t *frame)
{
    vfs_file_t *f;
    int64_t n;

    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    n = vfs_seek(f, (int64_t)frame->rsi, (int)frame->rdx);
    frame->rax = n < 0 ? (uint64_t)-EINVAL : (uint64_t)n;
}

static void do_sys_brk(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t new_brk = frame->rdi;
    uint64_t old_brk;
    uint64_t old_top;
    uint64_t new_top;
    uint64_t va;
    uint64_t irqf;

    if (cur == NULL || cur->pgdir == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    if (new_brk == 0)
    {
        frame->rax = cur->heap_brk;
        return;
    }
    if (new_brk < cur->heap_base || new_brk > USER_IMAGE_END)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    old_brk = cur->heap_brk;
    if (new_brk == old_brk)
    {
        frame->rax = old_brk;
        return;
    }
    old_top = (old_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    new_top = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (new_top == old_top)
    {
        cur->heap_brk = new_brk;
        frame->rax = new_brk;
        return;
    }
    irqf = irq_save();
    if (new_top > old_top)
    {
        for (va = old_top; va < new_top; va += PAGE_SIZE)
        {
            uint64_t pa = alloc_page();

            if (pa == PMM_INVALID_ADDR || pa == 0)
                break;
            kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)PAGE_SIZE);
            if (map_page(va, pa, PTE_PRESENT | PTE_WRITABLE | PTE_USER) != 0)
            {
                free_page(pa);
                break;
            }
        }
        if (va != new_top)
        {
            unmap_user_range(old_top, va);
            irq_restore(irqf);
            frame->rax = (uint64_t)-1;
            return;
        }
    }
    else
    {
        unmap_user_range(new_top, old_top);
    }
    irq_restore(irqf);
    cur->heap_brk = new_brk;
    frame->rax = new_brk;
}

static int mmap_range_free(const mmap_region_t *list, uint64_t start,
                           uint64_t end)
{
    const mmap_region_t *r;

    if (end <= start)
        return 0;
    for (r = list; r != NULL; r = r->next)
    {
        uint64_t re = r->start + r->length;

        if (re <= start)
            continue;
        if (r->start >= end)
            break;
        return 0;
    }
    return 1;
}

static int mmap_find_free(const mmap_region_t *list, uint64_t len,
                          uint64_t *out)
{
    uint64_t cur = USER_MMAP_BASE;
    const mmap_region_t *r;

    if (len == 0 || len > USER_MMAP_SIZE)
        return -1;
    for (r = list; r != NULL; r = r->next)
    {
        if (cur <= r->start && len <= r->start - cur)
            break;
        if (r->start + r->length > cur)
            cur = r->start + r->length;
    }
    if (cur > USER_MMAP_END || len > USER_MMAP_END - cur)
        return -1;
    *out = cur;
    return 0;
}

static void do_sys_mmap(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t hint = frame->rdi;
    uint64_t req_len = frame->rsi;
    int prot = (int)frame->rdx;
    int flags = (int)frame->rcx;
    int64_t offset = (int64_t)frame->r9;
    uint64_t map_len;
    uint64_t chosen = 0;
    mmap_region_t *node;
    mmap_region_t **pp;

    if (cur == NULL || cur->pgdir == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (req_len == 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (req_len > USER_MMAP_SIZE - (PAGE_SIZE - 1))
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    map_len = (req_len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (map_len == 0 || map_len > USER_MMAP_SIZE)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    if ((prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if ((flags & ~(MAP_PRIVATE | MAP_SHARED | MAP_FIXED | MAP_ANONYMOUS)) != 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if ((flags & (MAP_PRIVATE | MAP_SHARED)) == 0 ||
        (flags & (MAP_PRIVATE | MAP_SHARED)) == (MAP_PRIVATE | MAP_SHARED))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!(flags & MAP_ANONYMOUS) || (flags & MAP_SHARED) || offset != 0)
    {
        frame->rax = (uint64_t)-ENOTSUP;
        return;
    }

    if (hint != 0)
    {
        if ((hint & (PAGE_SIZE - 1)) == 0 && hint >= USER_MMAP_BASE &&
            hint < USER_MMAP_END && map_len <= USER_MMAP_END - hint &&
            mmap_range_free(cur->mmap_regions, hint, hint + map_len))
        {
            chosen = hint;
        }
        else if (flags & MAP_FIXED)
        {
            frame->rax = (uint64_t)-EEXIST;
            return;
        }
    }
    if (chosen == 0)
    {
        if ((flags & MAP_FIXED) ||
            mmap_find_free(cur->mmap_regions, map_len, &chosen) != 0)
        {
            frame->rax = (uint64_t)-ENOMEM;
            return;
        }
    }
    node = (mmap_region_t *)kmalloc(sizeof(*node));
    if (node == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    if (vmm_map_user_anon(cur->pgdir, chosen, map_len,
                          (prot & PROT_WRITE) != 0) != 0)
    {
        kfree(node);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    node->start = chosen;
    node->length = map_len;
    node->prot = prot;
    node->next = NULL;
    pp = &cur->mmap_regions;
    while (*pp != NULL && (*pp)->start < chosen)
        pp = &(*pp)->next;
    node->next = *pp;
    *pp = node;
    frame->rax = chosen;
}

static void do_sys_munmap(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t addr = frame->rdi;
    uint64_t req_len = frame->rsi;
    uint64_t map_len;
    uint64_t end;
    mmap_region_t **pp;

    if (cur == NULL || cur->pgdir == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (addr == 0 || (addr & (PAGE_SIZE - 1)) != 0 || req_len == 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (req_len > USER_MMAP_SIZE - (PAGE_SIZE - 1))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    map_len = (req_len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (addr < USER_MMAP_BASE || addr >= USER_MMAP_END ||
        map_len > USER_MMAP_END - addr)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    end = addr + map_len;
    pp = &cur->mmap_regions;
    while (*pp != NULL)
    {
        mmap_region_t *r = *pp;
        uint64_t r_end = r->start + r->length;
        uint64_t cut_start;
        uint64_t cut_end;
        mmap_region_t *right = NULL;

        if (r_end <= addr)
        {
            pp = &r->next;
            continue;
        }
        if (r->start >= end)
            break;
        cut_start = r->start > addr ? r->start : addr;
        cut_end = r_end < end ? r_end : end;
        if (cut_start > r->start && cut_end < r_end)
        {
            right = (mmap_region_t *)kmalloc(sizeof(*right));
            if (right == NULL)
            {
                frame->rax = (uint64_t)-ENOMEM;
                return;
            }
        }
        vmm_unmap_user_mapping(cur->pgdir, cut_start, cut_end - cut_start);
        if (cut_start == r->start && cut_end == r_end)
        {
            *pp = r->next;
            kfree(r);
        }
        else if (cut_start == r->start)
        {
            r->start = cut_end;
            r->length = r_end - cut_end;
            pp = &r->next;
        }
        else if (cut_end == r_end)
        {
            r->length = cut_start - r->start;
            pp = &r->next;
        }
        else
        {
            right->start = cut_end;
            right->length = r_end - cut_end;
            right->prot = r->prot;
            right->next = r->next;
            r->next = right;
            r->length = cut_start - r->start;
            pp = &right->next;
        }
    }
    frame->rax = 0;
}

typedef void (*sys_fn_t)(exception_frame_t *frame);

static void do_sys_execve(exception_frame_t *frame);

static void do_sys_arp_lookup(exception_frame_t *frame)
{
    uint32_t ip = (uint32_t)frame->rdi;
    uint64_t umac = frame->rsi;
    uint8_t mac[6];
    uint32_t i;
    uint32_t n;

    if (!user_range_ok(umac, 6))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (arp_lookup(ip, mac) != 0)
    {
        netdev_t *dev = NULL;

        n = netdev_count();
        for (i = 0; i < n; i++)
        {
            netdev_t *d = netdev_get(i);

            if (d != NULL && d->state == NETDEV_UP)
            {
                dev = d;
                break;
            }
        }
        if (dev == NULL || arp_resolve(dev, ip, mac) != 0)
        {
            frame->rax = (uint64_t)-ENOENT;
            return;
        }
    }
    if (copy_to_user(umac, mac, 6) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_netdev_info(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t cap = frame->rsi;
    csos_netdev_info_t tmp[CSOS_NETDEV_MAX];
    uint64_t total;
    int n;
    int i;

    if (cap == 0 || cap > CSOS_NETDEV_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    total = cap * sizeof(csos_netdev_info_t);
    if (!user_range_ok(ubuf, total))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kernel_memset(tmp, 0, (uint32_t)sizeof(tmp));
    n = netdev_info_snapshot(tmp, (unsigned long)cap);
    for (i = 0; i < n; i++)
    {
        if (copy_to_user(ubuf + (uint64_t)i * sizeof(csos_netdev_info_t),
                         &tmp[i], sizeof(tmp[i])) != 0)
            break;
    }
    frame->rax = (uint64_t)i;
}

static void do_sys_dhcp_info(exception_frame_t *frame)
{
    uint64_t uout = frame->rdi;
    csos_dhcp_info_t info;

    if (!user_range_ok(uout, sizeof(info)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    dhcp_get_info(&info);
    if (copy_to_user(uout, &info, sizeof(info)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_netstat_tcp(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t cap = frame->rsi;
    csos_netstat_entry_t tmp[CSOS_NETSTAT_MAX];
    uint64_t total;
    int n;
    int i;

    if (cap == 0 || cap > CSOS_NETSTAT_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    total = cap * sizeof(csos_netstat_entry_t);
    if (!user_range_ok(ubuf, total))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kernel_memset(tmp, 0, (uint32_t)sizeof(tmp));
    n = tcp_snapshot(tmp, (unsigned long)cap);
    for (i = 0; i < n; i++)
    {
        if (copy_to_user(ubuf + (uint64_t)i * sizeof(csos_netstat_entry_t),
                         &tmp[i], sizeof(tmp[i])) != 0)
            break;
    }
    frame->rax = (uint64_t)i;
}

static void do_sys_netstat_udp(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t cap = frame->rsi;
    csos_netstat_entry_t tmp[CSOS_NETSTAT_MAX];
    uint64_t total;
    int n;
    int i;

    if (cap == 0 || cap > CSOS_NETSTAT_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    total = cap * sizeof(csos_netstat_entry_t);
    if (!user_range_ok(ubuf, total))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kernel_memset(tmp, 0, (uint32_t)sizeof(tmp));
    n = udp_snapshot(tmp, (unsigned long)cap);
    for (i = 0; i < n; i++)
    {
        if (copy_to_user(ubuf + (uint64_t)i * sizeof(csos_netstat_entry_t),
                         &tmp[i], sizeof(tmp[i])) != 0)
            break;
    }
    frame->rax = (uint64_t)i;
}

static void do_sys_arp_table(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t cap = frame->rsi;
    csos_arpent_t tmp[64];
    uint64_t total;
    int n;
    int i;

    if (cap == 0 || cap > 64)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!user_range_ok(ubuf, cap * sizeof(csos_arpent_t)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    total = cap;
    n = arp_table_snapshot(tmp, total);
    for (i = 0; i < n; i++)
    {
        if (copy_to_user(ubuf + (uint64_t)i * sizeof(csos_arpent_t),
                         &tmp[i], sizeof(tmp[i])) != 0)
            break;
    }
    frame->rax = (uint64_t)i;
}

static void do_sys_icmp_ping(exception_frame_t *frame)
{
    uint32_t ip = (uint32_t)frame->rdi;
    uint64_t uout = frame->rsi;
    uint64_t timeout = frame->rdx;
    csos_pingres_t res;
    netdev_t *dev = NULL;
    uint32_t i;
    uint32_t n;
    int r;

    if (!user_range_ok(uout, sizeof(res)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (timeout == 0 || timeout > 10000u)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    n = netdev_count();
    for (i = 0; i < n; i++)
    {
        netdev_t *d = netdev_get(i);

        if (d != NULL && d->state == NETDEV_UP)
        {
            dev = d;
            break;
        }
    }
    if (dev == NULL)
    {
        frame->rax = (uint64_t)-ENODEV;
        return;
    }
    r = icmp_ping(dev, ip, (uint32_t)timeout, &res);
    if (r != 0)
    {
        frame->rax = (uint64_t)(int64_t)r;
        return;
    }
    if (copy_to_user(uout, &res, sizeof(res)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_netcfg_get(exception_frame_t *frame)
{
    uint64_t uout = frame->rdi;
    csos_netcfg_t cfg;

    if (!user_range_ok(uout, sizeof(cfg)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    netcfg_get(&cfg);
    if (copy_to_user(uout, &cfg, sizeof(cfg)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_netcfg_set(exception_frame_t *frame)
{
    uint64_t uin = frame->rdi;
    csos_netcfg_t cfg;
    int r;

    if (!user_range_ok(uin, sizeof(cfg)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (copy_from_user(&cfg, uin, sizeof(cfg)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (cfg.dhcp > 1)
    {
        frame->rax = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (cfg.dhcp)
        r = dhcp_acquire();
    else
        r = netcfg_apply(&cfg);
    frame->rax = r == 0 ? 0 : (uint64_t)(int64_t)r;
}

/* socketpair(domain, type, sv)：rdi=domain, rsi=type, rdx=用户 sv[2]。
 * 当前只支持 AF_UNIX + SOCK_SEQPACKET；protocol 固定 0（由 libc 丢弃）。 */
static void do_sys_socketpair(exception_frame_t *frame)
{
    uint64_t domain = frame->rdi;
    uint64_t type = frame->rsi;
    uint64_t usv = frame->rdx;
    vfs_file_t *a = NULL;
    vfs_file_t *b = NULL;
    int fa;
    int fb;
    int sv[2];

    if (domain != AF_UNIX ||
        ((type & 0xFu) != SOCK_STREAM && (type & 0xFu) != SOCK_SEQPACKET))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (!user_range_ok(usv, sizeof(sv)))
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    if (sockpair_create(&a, &b,
                        (type & SOCK_NONBLOCK) ? VFS_O_NONBLOCK : 0,
                        (int)(type & 0xFu)) != 0)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    fa = fd_install(a);
    if (fa < 0)
    {
        vfs_close(a);
        vfs_close(b);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    fb = fd_install(b);
    if (fb < 0)
    {
        vfs_close(b);
        fd_close(fa);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    sv[0] = fa;
    sv[1] = fb;
    if (copy_to_user(usv, sv, sizeof(sv)) != 0)
    {
        fd_close(fa);
        fd_close(fb);
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static uint64_t sock_rc_to_errno(int rc)
{
    switch (rc)
    {
    case VFS_OK:
        return 0;
    case VFS_ERR_NOENT:
        return (uint64_t)-ENOENT;
    case VFS_ERR_AGAIN:
        return (uint64_t)-EAGAIN;
    case VFS_ERR_NOMEM:
        return (uint64_t)-ENOMEM;
    case VFS_ERR_EXIST:
        return (uint64_t)-EEXIST;
    default:
        return (uint64_t)-EINVAL;
    }
}

/* 创建 sock_end_t 并返回绑定的文件描述符 */
static void do_sys_socket(exception_frame_t *frame)
{
    uint64_t domain = frame->rdi;
    uint64_t type = frame->rsi;
    vfs_file_t *f = NULL;
    int rc;
    int fd;

    if (domain == AF_INET && (type & 0xFu) == SOCK_DGRAM)
    {
        rc = sock_udp_create((type & SOCK_NONBLOCK) ? VFS_O_NONBLOCK : 0, &f);
    }
    else if (domain == AF_INET && (type & 0xFu) == SOCK_STREAM)
    {
        rc = sock_tcp_create((type & SOCK_NONBLOCK) ? VFS_O_NONBLOCK : 0, &f);
    }
    else if (domain == AF_UNIX &&
             ((type & 0xFu) == SOCK_STREAM ||
              (type & 0xFu) == SOCK_SEQPACKET))
    {
        rc = sock_socket((type & SOCK_NONBLOCK) ? VFS_O_NONBLOCK : 0,
                         (int)(type & 0xFu), &f);
    }
    else
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (rc != VFS_OK)
    {
        frame->rax = sock_rc_to_errno(rc);
        return;
    }
    fd = fd_install(f);
    if (fd < 0)
    {
        vfs_close(f);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    frame->rax = (uint64_t)fd;
}

static void do_sys_bind(exception_frame_t *frame)
{
    union sockaddr_buf
    {
        struct sockaddr sa;
        struct sockaddr_in in;
        struct sockaddr_un un;
        uint8_t bytes[128];
    } kaddr;
    sa_family_t family;
    uint64_t uaddr = frame->rsi;
    uint64_t addrlen = frame->rdx;
    vfs_file_t *f;
    int rc;

    if (addrlen < sizeof(sa_family_t) || addrlen > sizeof(kaddr) ||
        uaddr == 0 || !user_range_ok(uaddr, addrlen))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (copy_from_user(&family, uaddr, sizeof(family)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }

    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }

    kernel_memset(&kaddr, 0, sizeof(kaddr));
    if (copy_from_user(&kaddr, uaddr, addrlen) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kaddr.sa.sa_family = family;

    if (family == AF_INET)
    {
        uint16_t port_host;

        if (addrlen < sizeof(struct sockaddr_in))
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        port_host = net_rd16((const uint8_t *)&kaddr.in.sin_port);
        if (sock_is_tcp(f))
            rc = sock_tcp_bind(f, port_host);
        else
            rc = sock_udp_bind(f, port_host);
        frame->rax = (uint64_t)(int64_t)rc;
        return;
    }

    if (family == AF_UNIX)
    {
        if (addrlen < (uint64_t)__builtin_offsetof(struct sockaddr_un,
                                                   sun_path) +
                          1u)
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        kaddr.un.sun_path[sizeof(kaddr.un.sun_path) - 1u] = '\0';
        frame->rax = sock_rc_to_errno(sock_bind(f, kaddr.un.sun_path));
        return;
    }

    frame->rax = (uint64_t)-EINVAL;
}

/* 校验参数后调用 sock_listen */
static void do_sys_listen(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (sock_is_tcp(f))
    {
        int rc = sock_tcp_listen(f, (int)frame->rsi);

        frame->rax = rc == 0 ? 0 : (uint64_t)(int64_t)rc;
        return;
    }
    frame->rax = sock_rc_to_errno(sock_listen(f, (int)frame->rsi));
}

static int sys_sockaddr_copy_out(uint64_t uaddr, uint64_t uaddrlen,
                                     vfs_file_t *f, int peer)
{
    struct sockaddr_in sin;
    struct sockaddr_un sun;
    const void *kaddr;
    socklen_t actual;
    socklen_t userlen;
    socklen_t copy_len;

    if (uaddr == 0 || uaddrlen == 0)
        return -EINVAL;
    if (!user_range_ok(uaddrlen, sizeof(socklen_t)) ||
        copy_from_user(&userlen, uaddrlen, sizeof(userlen)) != 0)
        return -EFAULT;

    if (sock_is_tcp(f))
    {
        uint32_t ip_be = 0;
        uint16_t port_host = 0;
        int rc = peer ? sock_tcp_peer(f, &ip_be, &port_host)
                      : sock_tcp_local(f, &ip_be, &port_host);
        if (rc != 0)
            return rc;
        kernel_memset(&sin, 0, sizeof(sin));
        sin.sin_family = AF_INET;
        sin.sin_port = htons(port_host);
        sin.sin_addr.s_addr = htonl(ip_be);
        kaddr = &sin;
        actual = (socklen_t)sizeof(sin);
    }
    else
    {
        kernel_memset(&sun, 0, sizeof(sun));
        sun.sun_family = AF_UNIX;
        kaddr = &sun;
        actual = (socklen_t)sizeof(sa_family_t);
    }

    copy_len = userlen < actual ? userlen : actual;
    if (copy_len > 0)
    {
        if (!user_range_ok(uaddr, copy_len) ||
            copy_to_user(uaddr, kaddr, copy_len) != 0)
            return -EFAULT;
    }
    if (copy_to_user(uaddrlen, &actual, sizeof(actual)) != 0)
        return -EFAULT;
    return 0;
}

static void do_sys_getsockname(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    int rc;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    rc = sys_sockaddr_copy_out(frame->rsi, frame->rdx, f, 0);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_getpeername(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    int rc;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    rc = sys_sockaddr_copy_out(frame->rsi, frame->rdx, f, 1);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_fcntl(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    int cmd = (int)frame->rsi;
    uint64_t arg = frame->rdx;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (cmd == 3) /* F_GETFL */
    {
        uint64_t fl = (uint64_t)(f->flags & (VFS_O_WRONLY | VFS_O_RDWR));

        if (f->flags & VFS_O_NONBLOCK)
            fl |= O_NONBLOCK;
        if (f->flags & VFS_O_APPEND)
            fl |= O_APPEND;
        frame->rax = fl;
        return;
    }
    if (cmd == 4) /* F_SETFL */
    {
        if (arg & O_NONBLOCK)
            f->flags |= VFS_O_NONBLOCK;
        else
            f->flags &= ~VFS_O_NONBLOCK;
        if (arg & O_APPEND)
            f->flags |= VFS_O_APPEND;
        else
            f->flags &= ~VFS_O_APPEND;
        frame->rax = 0;
        return;
    }
    frame->rax = (uint64_t)-EINVAL;
}

static void do_sys_accept(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    vfs_file_t *nf = NULL;
    int rc;
    int fd;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (sock_is_tcp(f))
    {
        rc = sock_tcp_accept(f, &nf);
        if (rc != 0)
        {
            frame->rax = (uint64_t)(int64_t)rc;
            return;
        }
    }
    else
    {
        rc = sock_accept(f, &nf);
        if (rc != VFS_OK)
        {
            frame->rax = sock_rc_to_errno(rc);
            return;
        }
    }
    if (frame->rsi != 0 && frame->rdx != 0)
    {
        rc = sys_sockaddr_copy_out(frame->rsi, frame->rdx, nf, 0);
        if (rc != 0)
        {
            vfs_close(nf);
            frame->rax = (uint64_t)(int64_t)rc;
            return;
        }
    }
    fd = fd_install(nf);
    if (fd < 0)
    {
        vfs_close(nf);
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    frame->rax = (uint64_t)fd;
}

/* connect(fd, addr, addrlen)：AF_UNIX 建立命名连接，AF_INET/UDP 记录对端。 */
static void do_sys_connect(exception_frame_t *frame)
{
    union sockaddr_buf
    {
        struct sockaddr sa;
        struct sockaddr_in in;
        struct sockaddr_un un;
        uint8_t bytes[128];
    } kaddr;
    sa_family_t family;
    uint64_t uaddr = frame->rsi;
    uint64_t addrlen = frame->rdx;
    vfs_file_t *f;

    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (addrlen < sizeof(sa_family_t) || addrlen > sizeof(kaddr) ||
        uaddr == 0 || !user_range_ok(uaddr, addrlen))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (copy_from_user(&family, uaddr, sizeof(family)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }

    kernel_memset(&kaddr, 0, sizeof(kaddr));
    if (copy_from_user(&kaddr, uaddr, addrlen) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    kaddr.sa.sa_family = family;

    if (family == AF_UNIX)
    {
        if (addrlen < (uint64_t)__builtin_offsetof(struct sockaddr_un,
                                                   sun_path) + 1u)
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        kaddr.un.sun_path[sizeof(kaddr.un.sun_path) - 1u] = '\0';
        frame->rax = sock_rc_to_errno(sock_connect(f, kaddr.un.sun_path));
        return;
    }

    if (family == AF_INET)
    {
        uint16_t port_host;
        uint32_t dst_ip_be;
        int rc;

        if (addrlen < sizeof(struct sockaddr_in))
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        port_host = net_rd16((const uint8_t *)&kaddr.in.sin_port);
        dst_ip_be = net_rd32((const uint8_t *)&kaddr.in.sin_addr);
        if (sock_is_tcp(f))
            rc = sock_tcp_connect(f, dst_ip_be, port_host);
        else
            rc = sock_udp_connect(f, dst_ip_be, port_host);
        frame->rax = (uint64_t)(int64_t)rc;
        return;
    }

    frame->rax = (uint64_t)-EINVAL;
}

/* sendto(fd, buf, len, flags, dest_addr, addrlen)；dest_addr=NULL 时是 send()。 */
static void do_sys_sendto(exception_frame_t *frame)
{
    struct sockaddr_in dst;
    uint64_t ubuf = frame->rsi;
    uint64_t len = frame->rdx;
    uint64_t uaddr = frame->r8;
    uint64_t addrlen = frame->r9;
    int has_dest = uaddr != 0;
    vfs_file_t *f;
    uint8_t *kbuf;
    uint16_t port_host = 0;
    int64_t rc;
    int is_tcp;

    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (len == 0)
    {
        frame->rax = 0;
        return;
    }
    is_tcp = sock_is_tcp(f);
    if (len > (is_tcp ? 65536u : (uint64_t)SOCK_MSG_MAX) ||
        len > 0x7FFFFFFFu || !user_range_ok(ubuf, len))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }

    if (has_dest)
    {
        if (addrlen < sizeof(struct sockaddr_in) ||
            !user_range_ok(uaddr, sizeof(struct sockaddr_in)) ||
            copy_from_user(&dst, uaddr, sizeof(dst)) != 0 ||
            dst.sin_family != AF_INET)
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
    }

    kbuf = (uint8_t *)kmalloc((uint32_t)len);
    if (kbuf == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }
    if (copy_from_user(kbuf, ubuf, len) != 0)
    {
        kfree(kbuf);
        frame->rax = (uint64_t)-EFAULT;
        return;
    }

    if (has_dest)
    {
        uint32_t dst_ip_be = net_rd32((const uint8_t *)&dst.sin_addr);

        port_host = net_rd16((const uint8_t *)&dst.sin_port);
        rc = sock_udp_sendto(f, kbuf, (uint32_t)len, dst_ip_be, port_host);
    }
    else
    {
        rc = sock_send(f, kbuf, len, (int)frame->rcx);
    }
    kfree(kbuf);
    if (rc == -EPIPE)
        (void)signal_send_current(SIGPIPE, SI_KERNEL);
    frame->rax = (uint64_t)rc;
}

/* recvfrom(fd, buf, len, flags, src_addr, addrlen)；src_addr=NULL 时是 recv()。 */
static void do_sys_recvfrom(exception_frame_t *frame)
{
    struct sockaddr_in src;
    uint32_t src_ip_be = 0;
    uint16_t src_port_host = 0;
    socklen_t user_addrlen = 0;
    socklen_t out_addrlen;
    uint64_t ubuf = frame->rsi;
    uint64_t cap = frame->rdx;
    uint64_t uaddr = frame->r8;
    uint64_t uaddrlen = frame->r9;
    int want_src = uaddr != 0;
    vfs_file_t *f;
    uint8_t *kbuf;
    uint32_t kcap;
    int64_t rc;

    if (cap == 0)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    kcap = cap > SOCK_MSG_MAX ? SOCK_MSG_MAX : (uint32_t)cap;
    if (!user_range_ok(ubuf, kcap))
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (want_src)
    {
        if (uaddrlen == 0 ||
            !user_range_ok(uaddr, sizeof(struct sockaddr_in)) ||
            !user_range_ok(uaddrlen, sizeof(socklen_t)) ||
            copy_from_user(&user_addrlen, uaddrlen,
                           sizeof(user_addrlen)) != 0 ||
            user_addrlen < sizeof(struct sockaddr_in))
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
    }

    f = fd_get((int)frame->rdi);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }

    kbuf = (uint8_t *)kmalloc(kcap);
    if (kbuf == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }

    if (want_src)
    {
        if (sock_is_tcp(f))
        {
            rc = sock_recv(f, kbuf, kcap, (int)frame->rcx);
            if (rc >= 0)
                (void)sock_tcp_peer(f, &src_ip_be, &src_port_host);
        }
        else
        {
            rc = sock_udp_recvfrom(f, kbuf, kcap, &src_ip_be,
                                   &src_port_host);
        }
    }
    else
    {
        rc = sock_recv(f, kbuf, kcap, (int)frame->rcx);
    }

    if (rc >= 0)
    {
        if (copy_to_user(ubuf, kbuf, (uint64_t)rc) != 0)
        {
            rc = -EFAULT;
        }
        else if (want_src)
        {
            kernel_memset(&src, 0, sizeof(src));
            src.sin_family = AF_INET;
            net_wr32((uint8_t *)&src.sin_addr, src_ip_be);
            net_wr16((uint8_t *)&src.sin_port, src_port_host);

            out_addrlen = sizeof(src);
            if (copy_to_user(uaddr, &src, sizeof(src)) != 0 ||
                copy_to_user(uaddrlen, &out_addrlen,
                             sizeof(out_addrlen)) != 0)
            {
                rc = -EFAULT;
            }
        }
    }
    kfree(kbuf);
    frame->rax = (uint64_t)rc;
}

#define SYS_IOV_MAX 16
#define SYS_SENDMSG_MAX 65536u
#define SYS_CMSG_MAX 256u

static int sys_copy_iovs_in(struct iovec *iovs, uint64_t uiov, uint64_t iovlen)
{
    if (iovlen == 0)
        return 0;
    if (iovlen > SYS_IOV_MAX || uiov == 0)
        return -EINVAL;
    if (!user_range_ok(uiov, iovlen * sizeof(struct iovec)) ||
        copy_from_user(iovs, uiov, iovlen * sizeof(struct iovec)) != 0)
        return -EFAULT;
    return (int)iovlen;
}

/* sendmsg(fd, msg, flags)??? iovec ???AF_UNIX ??? SCM_RIGHTS ?
 * ???? fd ???????????? */
static void do_sys_sendmsg(exception_frame_t *frame)
{
    int fd = (int)frame->rdi;
    uint64_t umsg = frame->rsi;
    int flags = (int)frame->rdx;
    struct msghdr msg;
    struct iovec iovs[SYS_IOV_MAX];
    vfs_file_t *f;
    uint8_t *kbuf = NULL;
    uint8_t *cbuf = NULL;
    fd_entry_t *kfds[SOCK_MAX_FDS];
    int nfds = 0;
    uint64_t total = 0;
    uint64_t off;
    uint64_t i;
    int64_t rc = 0;
    int niov;

    if (umsg == 0 || !user_range_ok(umsg, sizeof(msg)) ||
        copy_from_user(&msg, umsg, sizeof(msg)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    f = fd_get(fd);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    niov = sys_copy_iovs_in(iovs, (uint64_t)msg.msg_iov, msg.msg_iovlen);
    if (niov < 0)
    {
        frame->rax = (uint64_t)(int64_t)niov;
        return;
    }
    for (i = 0; i < (uint64_t)niov; i++)
    {
        if (iovs[i].iov_len > SYS_SENDMSG_MAX - total)
        {
            frame->rax = (uint64_t)-EMSGSIZE;
            return;
        }
        total += iovs[i].iov_len;
    }

    if (msg.msg_control != NULL && msg.msg_controllen > 0)
    {
        struct msghdr cv = msg;
        struct cmsghdr *cmsg;

        if (msg.msg_controllen > SYS_CMSG_MAX)
        {
            frame->rax = (uint64_t)-EINVAL;
            return;
        }
        if (!user_range_ok((uint64_t)msg.msg_control, msg.msg_controllen))
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
        cbuf = (uint8_t *)kmalloc((uint32_t)msg.msg_controllen);
        if (cbuf == NULL)
        {
            frame->rax = (uint64_t)-ENOMEM;
            return;
        }
        if (copy_from_user(cbuf, (uint64_t)msg.msg_control,
                           msg.msg_controllen) != 0)
        {
            kfree(cbuf);
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
        cv.msg_control = cbuf;
        cmsg = CMSG_FIRSTHDR(&cv);
        while (cmsg != NULL)
        {
            if (cmsg->cmsg_len < CMSG_LEN(0) ||
                cmsg->cmsg_len >
                    (size_t)((cbuf + msg.msg_controllen) -
                             (uint8_t *)cmsg))
            {
                rc = -EINVAL;
                goto sendmsg_out;
            }
            if (cmsg->cmsg_level == SOL_SOCKET &&
                cmsg->cmsg_type == SCM_RIGHTS)
            {
                size_t payload = cmsg->cmsg_len - CMSG_LEN(0);
                size_t cnt = payload / sizeof(int);
                size_t j;

                for (j = 0; j < cnt; j++)
                {
                    int ufd;
                    fd_entry_t *ent;

                    if (nfds >= SOCK_MAX_FDS)
                    {
                        rc = -EINVAL;
                        goto sendmsg_out;
                    }
                    kernel_memcpy(&ufd, CMSG_DATA(cmsg) + j * sizeof(int),
                                  sizeof(ufd));
                    ent = fd_entry_ref(ufd);
                    if (ent == NULL)
                    {
                        rc = -EBADF;
                        goto sendmsg_out;
                    }
                    kfds[nfds++] = ent;
                }
            }
            cmsg = CMSG_NXTHDR(&cv, cmsg);
        }
    }

    if (total == 0)
    {
        rc = nfds > 0 ? -EINVAL : 0;
        goto sendmsg_out;
    }
    kbuf = (uint8_t *)kmalloc((uint32_t)total);
    if (kbuf == NULL)
    {
        rc = -ENOMEM;
        goto sendmsg_out;
    }
    off = 0;
    for (i = 0; i < (uint64_t)niov; i++)
    {
        if (iovs[i].iov_len == 0)
            continue;
        if (iovs[i].iov_base == NULL ||
            !user_range_ok((uint64_t)iovs[i].iov_base, iovs[i].iov_len) ||
            copy_from_user(kbuf + off, (uint64_t)iovs[i].iov_base,
                           iovs[i].iov_len) != 0)
        {
            rc = -EFAULT;
            goto sendmsg_out;
        }
        off += iovs[i].iov_len;
    }

    for (;;)
    {
        if (signal_pending_interrupt())
        {
            rc = -EINTR;
            break;
        }
        rc = sock_sendmsg(f, kbuf, total, flags, kfds, nfds);
        if (rc == -EAGAIN && !(f->flags & VFS_O_NONBLOCK) &&
            !(flags & MSG_DONTWAIT))
        {
            yield();
            continue;
        }
        break;
    }
    if (rc > 0 && nfds > 0)
        nfds = 0; /* ????????? socket ?? */

sendmsg_out:
    for (i = 0; i < (uint64_t)nfds; i++)
        fd_entry_unref(kfds[i]);
    if (cbuf != NULL)
        kfree(cbuf);
    if (kbuf != NULL)
        kfree(kbuf);
    if (rc == -EPIPE && !(flags & MSG_NOSIGNAL))
        (void)signal_send_current(SIGPIPE, SI_KERNEL);
    frame->rax = (uint64_t)rc;
}

/* recvmsg(fd, msg, flags)??????? iovec????????? SCM_RIGHTS
 * fd ????????????? cmsghdr ??? */
static void do_sys_recvmsg(exception_frame_t *frame)
{
    int fd = (int)frame->rdi;
    uint64_t umsg = frame->rsi;
    int flags = (int)frame->rdx;
    struct msghdr msg;
    struct iovec iovs[SYS_IOV_MAX];
    vfs_file_t *f;
    uint8_t *kbuf = NULL;
    uint8_t *cbuf = NULL;
    fd_entry_t *rfds[SOCK_MAX_FDS];
    int installed[SOCK_MAX_FDS];
    int nfds = 0;
    int nins = 0;
    int max_fds = 0;
    uint64_t total = 0;
    uint64_t cap;
    uint64_t off;
    uint64_t i;
    int64_t rc = 0;
    int niov;
    int j;

    if (umsg == 0 || !user_range_ok(umsg, sizeof(msg)) ||
        copy_from_user(&msg, umsg, sizeof(msg)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    niov = sys_copy_iovs_in(iovs, (uint64_t)msg.msg_iov, msg.msg_iovlen);
    if (niov < 0)
    {
        frame->rax = (uint64_t)(int64_t)niov;
        return;
    }
    for (i = 0; i < (uint64_t)niov; i++)
    {
        if (iovs[i].iov_len > SYS_SENDMSG_MAX - total)
        {
            frame->rax = (uint64_t)-EMSGSIZE;
            return;
        }
        total += iovs[i].iov_len;
    }
    cap = total;
    if (cap == 0)
    {
        frame->rax = 0;
        return;
    }
    f = fd_get(fd);
    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    if (msg.msg_control != NULL &&
        msg.msg_controllen >= CMSG_SPACE(sizeof(int)))
    {
        for (j = 1; j <= SOCK_MAX_FDS; j++)
        {
            if (CMSG_SPACE(sizeof(int) * (size_t)j) <= msg.msg_controllen)
                max_fds = j;
            else
                break;
        }
    }
    kbuf = (uint8_t *)kmalloc((uint32_t)cap);
    if (kbuf == NULL)
    {
        frame->rax = (uint64_t)-ENOMEM;
        return;
    }

    for (;;)
    {
        if (signal_pending_interrupt())
        {
            rc = -EINTR;
            break;
        }
        nfds = 0;
        rc = sock_recvmsg(f, kbuf, cap, flags, rfds, max_fds, &nfds);
        if (rc == -EAGAIN && !(f->flags & VFS_O_NONBLOCK) &&
            !(flags & MSG_DONTWAIT))
        {
            yield();
            continue;
        }
        break;
    }
    if (rc < 0)
        goto recvmsg_out;

    off = 0;
    for (i = 0; i < (uint64_t)niov && off < (uint64_t)rc; i++)
    {
        uint64_t chunk = iovs[i].iov_len;

        if (chunk > (uint64_t)rc - off)
            chunk = (uint64_t)rc - off;
        if (chunk == 0)
            continue;
        if (iovs[i].iov_base == NULL ||
            !user_range_ok((uint64_t)iovs[i].iov_base, chunk) ||
            copy_to_user((uint64_t)iovs[i].iov_base, kbuf + off,
                         chunk) != 0)
        {
            rc = -EFAULT;
            goto recvmsg_out;
        }
        off += chunk;
    }

    msg.msg_flags = 0;
    if (nfds > 0)
    {
        size_t clen;
        struct cmsghdr *cmsg;

        if (msg.msg_control == NULL || max_fds <= 0 ||
            msg.msg_controllen < CMSG_SPACE(sizeof(int) * (size_t)nfds))
        {
            /* ?????????????? fd??????? */
            msg.msg_flags |= MSG_CTRUNC;
            msg.msg_controllen = 0;
            goto recvmsg_copy_hdr;
        }
        clen = CMSG_SPACE(sizeof(int) * (size_t)nfds);
        if (!user_range_ok((uint64_t)msg.msg_control, clen))
        {
            rc = -EFAULT;
            goto recvmsg_out;
        }
        for (j = 0; j < nfds; j++)
        {
            int nfd = fd_install_entry(rfds[j]);

            if (nfd < 0)
            {
                rc = -EMFILE;
                goto recvmsg_close_fds;
            }
            rfds[j] = NULL;
            installed[nins++] = nfd;
        }
        cbuf = (uint8_t *)kmalloc((uint32_t)clen);
        if (cbuf == NULL)
        {
            rc = -ENOMEM;
            goto recvmsg_close_fds;
        }
        kernel_memset(cbuf, 0, (uint32_t)clen);
        cmsg = (struct cmsghdr *)cbuf;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int) * (size_t)nins);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        for (j = 0; j < nins; j++)
            kernel_memcpy(CMSG_DATA(cmsg) + (size_t)j * sizeof(int),
                          &installed[j], sizeof(int));
        if (copy_to_user((uint64_t)msg.msg_control, cbuf, clen) != 0)
        {
            rc = -EFAULT;
            goto recvmsg_close_fds;
        }
        msg.msg_controllen = clen;
    }
    else
    {
        msg.msg_controllen = 0;
    }

recvmsg_copy_hdr:
    if (copy_to_user(umsg, &msg, sizeof(msg)) != 0)
    {
        rc = -EFAULT;
        goto recvmsg_close_fds;
    }
    nins = 0; /* fd ????????????? */

recvmsg_out:
    if (rc < 0)
    {
        for (j = 0; j < nfds; j++)
        {
            if (rfds[j] != NULL)
                fd_entry_unref(rfds[j]);
        }
    }
    else
    {
        for (j = 0; j < nfds; j++)
        {
            if (rfds[j] != NULL)
                fd_entry_unref(rfds[j]);
        }
    }
    if (cbuf != NULL)
        kfree(cbuf);
    if (kbuf != NULL)
        kfree(kbuf);
    frame->rax = (uint64_t)rc;
    return;

recvmsg_close_fds:
    for (j = 0; j < nfds; j++)
    {
        if (rfds[j] != NULL)
            fd_entry_unref(rfds[j]);
    }
    for (j = 0; j < nins; j++)
        fd_close(installed[j]);
    if (cbuf != NULL)
        kfree(cbuf);
    if (kbuf != NULL)
        kfree(kbuf);
    frame->rax = (uint64_t)rc;
}

static void do_sys_yield(exception_frame_t *frame)
{
    yield();
    frame->rax = 0;
}

static void do_sys_shutdown(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);
    int rc;

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (sock_is_tcp(f))
    {
        rc = sock_tcp_shutdown(f, (int)frame->rsi);
    }
    else
    {
        rc = sock_unix_shutdown(f, (int)frame->rsi);
    }
    frame->rax = rc == 0 ? 0 : (uint64_t)(int64_t)rc;
}

#define SYS_POLL_MAX 128

static int sys_poll_event_mask(vfs_file_t *vf, uint16_t events)
{
    int ev = (int)events;
    int rev = 0;

    if (vf == NULL)
        return POLLNVAL;
    if (vf->drv != NULL && vf->drv->poll != NULL)
        rev = vf->drv->poll(vf, ev);
    else if (!vf->is_dir)
    {
        if (ev & POLLIN)
            rev |= POLLIN;
        if (ev & POLLOUT)
            rev |= POLLOUT;
    }
    return rev & (ev | POLLERR | POLLHUP | POLLNVAL);
}

static void do_sys_poll(exception_frame_t *frame)
{
    uint64_t ubuf = frame->rdi;
    uint64_t nfds = frame->rsi;
    long timeout_ms = (long)frame->rdx;
    csos_pollfd_t kfds[SYS_POLL_MAX];
    uint64_t start_ms;
    uint64_t bytes;
    uint64_t i;

    if (nfds > SYS_POLL_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    bytes = nfds * sizeof(csos_pollfd_t);
    if (nfds > 0)
    {
        if (!user_range_ok(ubuf, bytes) ||
            copy_from_user(kfds, ubuf, bytes) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }

    start_ms = uptime_ms();
    for (;;)
    {
        uint32_t seq = poll_seq_snapshot();
        int ready = 0;
        int wait_ms = -1;

        for (i = 0; i < nfds; i++)
        {
            int rev;

            kfds[i].revents = 0;
            if (kfds[i].fd < 0)
                continue;
            rev = sys_poll_event_mask(fd_get(kfds[i].fd),
                                      kfds[i].events);
            kfds[i].revents = (uint16_t)rev;
            if (rev != 0)
                ready++;
        }
        if (ready > 0 || timeout_ms == 0)
        {
            if (nfds > 0 &&
                copy_to_user(ubuf, kfds, bytes) != 0)
            {
                frame->rax = (uint64_t)-EFAULT;
                return;
            }
            frame->rax = (uint64_t)ready;
            return;
        }
        if (timeout_ms > 0)
        {
            uint64_t elapsed = uptime_ms() - start_ms;

            if (elapsed >= (uint64_t)timeout_ms)
            {
                if (nfds > 0 &&
                    copy_to_user(ubuf, kfds, bytes) != 0)
                {
                    frame->rax = (uint64_t)-EFAULT;
                    return;
                }
                frame->rax = 0;
                return;
            }
            wait_ms = (int)((uint64_t)timeout_ms - elapsed);
        }
        if (signal_pending_interrupt())
        {
            frame->rax = (uint64_t)-EINTR;
            return;
        }
        if (poll_wait_sleep(seq, timeout_ms < 0 ? -1 : wait_ms) == 1)
            continue;
        if (signal_pending_interrupt())
        {
            frame->rax = (uint64_t)-EINTR;
            return;
        }
    }
}

/* ---- RTC 墙上时间与电源控制 ---- */
static uint8_t rtc_cmos_read(uint8_t reg)
{
    outb(0x70, (uint8_t)(0x80u | reg));
    return inb(0x71);
}

static uint8_t rtc_bcd_to_bin(uint8_t v)
{
    return (uint8_t)((v & 0x0Fu) + ((v >> 4) * 10u));
}

static int rtc_is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static uint64_t rtc_epoch(void)
{
    static const uint8_t mdays[12] = {31, 28, 31, 30, 31, 30,
                                      31, 31, 30, 31, 30, 31};
    uint8_t sec;
    uint8_t min;
    uint8_t hour;
    uint8_t day;
    uint8_t mon;
    uint8_t year;
    uint8_t regb;
    int pm = 0;
    int i;
    uint64_t days = 0;
    int y;

    for (i = 0; i < 100000; i++)
    {
        if ((rtc_cmos_read(0x0A) & 0x80u) == 0)
            break;
        cpu_pause();
    }
    sec = rtc_cmos_read(0x00);
    min = rtc_cmos_read(0x02);
    hour = rtc_cmos_read(0x04);
    day = rtc_cmos_read(0x07);
    mon = rtc_cmos_read(0x08);
    year = rtc_cmos_read(0x09);
    regb = rtc_cmos_read(0x0B);
    if ((regb & 0x02u) == 0)
    {
        pm = hour & 0x80u;
        hour &= 0x7Fu;
    }
    if ((regb & 0x04u) == 0)
    {
        sec = rtc_bcd_to_bin(sec);
        min = rtc_bcd_to_bin(min);
        hour = rtc_bcd_to_bin(hour);
        day = rtc_bcd_to_bin(day);
        mon = rtc_bcd_to_bin(mon);
        year = rtc_bcd_to_bin(year);
    }
    if (pm && hour < 12)
        hour = (uint8_t)(hour + 12);
    y = 2000 + (int)year;
    if (mon < 1 || mon > 12 || day < 1 || hour > 23 || min > 59 ||
        sec > 60)
        return 0;
    for (i = 1970; i < y; i++)
        days += (uint64_t)(rtc_is_leap(i) ? 366 : 365);
    for (i = 1; i < (int)mon; i++)
    {
        uint64_t md = mdays[i - 1] + (i == 2 && rtc_is_leap(y) ? 1 : 0);

        days += md;
    }
    days += (uint64_t)(day - 1);
    return days * 86400ULL + (uint64_t)hour * 3600ULL +
           (uint64_t)min * 60ULL + (uint64_t)sec;
}

static void do_sys_walltime(exception_frame_t *frame)
{
    (void)frame;
    frame->rax = rtc_epoch();
}

static void do_sys_power(exception_frame_t *frame)
{
    uint64_t mode = frame->rdi;

    if (mode == 1)
    {
        outb(0xCF9, 0x06);
        outb(0x64, 0xFE);
    }
    else
    {
        outw(0x604, 0x2000);
        outw(0xB004, 0x2000);
        outw(0x4004, 0x2000);
    }
    __asm__ volatile("cli");
    for (;;)
        __asm__ volatile("hlt");
}

static uint32_t sys_uid_arg(uint64_t v)
{
    if (v == (uint64_t)-1 || v == 0xFFFFFFFFULL)
        return 0xFFFFFFFFu;
    return (uint32_t)v;
}

static void do_sys_getuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = cur != NULL ? (uint64_t)cur->uid : 0;
}

static void do_sys_geteuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = cur != NULL ? (uint64_t)cur->euid : 0;
}

static void do_sys_getgid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = cur != NULL ? (uint64_t)cur->gid : 0;
}

static void do_sys_getegid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    frame->rax = cur != NULL ? (uint64_t)cur->egid : 0;
}

static int sys_put_u32(uint64_t uptr, uint32_t v)
{
    if (uptr == 0 || !user_range_ok(uptr, sizeof(uint32_t)) ||
        copy_to_user(uptr, &v, sizeof(v)) != 0)
        return -EFAULT;
    return 0;
}

static void do_sys_getresuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    if (sys_put_u32(frame->rdi, cur->uid) != 0 ||
        sys_put_u32(frame->rsi, cur->euid) != 0 ||
        sys_put_u32(frame->rdx, cur->suid) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_getresgid(exception_frame_t *frame)
{
    task_t *cur = sched_current();

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    if (sys_put_u32(frame->rdi, cur->gid) != 0 ||
        sys_put_u32(frame->rsi, cur->egid) != 0 ||
        sys_put_u32(frame->rdx, cur->sgid) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = 0;
}

static void do_sys_setuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setuid(cur, (uint32_t)frame->rdi);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setgid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setgid(cur, (uint32_t)frame->rdi);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_seteuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_seteuid(cur, (uint32_t)frame->rdi);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setegid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setegid(cur, (uint32_t)frame->rdi);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setreuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setreuid(cur, sys_uid_arg(frame->rdi), sys_uid_arg(frame->rsi));
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setregid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setregid(cur, sys_uid_arg(frame->rdi), sys_uid_arg(frame->rsi));
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setresuid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setresuid(cur, sys_uid_arg(frame->rdi),
                        sys_uid_arg(frame->rsi),
                        sys_uid_arg(frame->rdx));
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setresgid(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    rc = cred_setresgid(cur, sys_uid_arg(frame->rdi),
                        sys_uid_arg(frame->rsi),
                        sys_uid_arg(frame->rdx));
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_setgroups(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t usize = frame->rdi;
    uint64_t ulist = frame->rsi;
    uint32_t gids[NGROUPS_MAX];
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    if (cur->euid != 0)
    {
        frame->rax = (uint64_t)-EPERM;
        return;
    }
    if (usize > NGROUPS_MAX)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (usize > 0)
    {
        if (ulist == 0 || !user_range_ok(ulist, usize * sizeof(uint32_t)) ||
            copy_from_user(gids, ulist, usize * sizeof(uint32_t)) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }
    rc = cred_setgroups(cur, (uint32_t)usize, usize > 0 ? gids : NULL);
    frame->rax = (uint64_t)(int64_t)rc;
}

static void do_sys_getgroups(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint64_t usize = frame->rdi;
    uint64_t ulist = frame->rsi;
    uint32_t n;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    n = cur->ngroups;
    if (usize == 0)
    {
        frame->rax = n;
        return;
    }
    if (usize < n)
    {
        frame->rax = (uint64_t)-EINVAL;
        return;
    }
    if (n > 0)
    {
        if (ulist == 0 ||
            !user_range_ok(ulist, (uint64_t)n * sizeof(uint32_t)) ||
            copy_to_user(ulist, cur->groups,
                         (uint64_t)n * sizeof(uint32_t)) != 0)
        {
            frame->rax = (uint64_t)-EFAULT;
            return;
        }
    }
    frame->rax = n;
}

static void do_sys_chroot(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    task_t *cur = sched_current();
    int rc;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    if (cur->euid != 0)
    {
        frame->rax = (uint64_t)-EPERM;
        return;
    }
    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    rc = vfs_chroot(kpath);
    if (rc == VFS_OK)
        frame->rax = 0;
    else if (rc == VFS_ERR_NOENT)
        frame->rax = (uint64_t)-ENOENT;
    else if (rc == VFS_ERR_NOTDIR)
        frame->rax = (uint64_t)-ENOTDIR;
    else if (rc == VFS_ERR_NOMEM)
        frame->rax = (uint64_t)-ENOMEM;
    else
        frame->rax = (uint64_t)-EINVAL;
}

static void do_sys_umask(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    uint32_t old;

    if (cur == NULL)
    {
        frame->rax = (uint64_t)-ESRCH;
        return;
    }
    old = cur->umask;
    cur->umask = (uint32_t)frame->rdi & 0777u;
    frame->rax = old;
}

static void do_sys_access(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_access(kpath, (int)frame->rsi));
}

static void do_sys_chown(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-EFAULT;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_chown(kpath, (uint32_t)frame->rsi,
                                           (uint32_t)frame->rdx));
}

static void do_sys_fchown(exception_frame_t *frame)
{
    vfs_file_t *f = fd_get((int)frame->rdi);

    if (f == NULL)
    {
        frame->rax = (uint64_t)-EBADF;
        return;
    }
    frame->rax = vfs_rc_to_errno(vfs_fchown(f, (uint32_t)frame->rsi,
                                            (uint32_t)frame->rdx));
}

static const sys_fn_t g_sys_table[SYS_FCHOWN + 1] = {
    [SYS_WRITE] = do_sys_write,
    [SYS_EXIT] = do_sys_exit,
    [SYS_SLEEP] = do_sys_sleep,
    [SYS_READ] = do_sys_read,
    [SYS_OPEN] = do_sys_open,
    [SYS_CLOSE] = do_sys_close,
    [SYS_DUP2] = do_sys_dup2,
    [SYS_LSEEK] = do_sys_lseek,
    [SYS_EXECVE] = do_sys_execve,
    [SYS_FORK] = do_sys_fork,
    [SYS_WAIT] = do_sys_wait,
    [SYS_GETPID] = do_sys_getpid,
    [SYS_GETPPID] = do_sys_getppid,
    [SYS_BRK] = do_sys_brk,
    [SYS_PIPE] = do_sys_pipe,
    [SYS_MKFIFO] = do_sys_mkfifo,
    [SYS_FBMAP] = do_sys_fbmap,
    [SYS_FBCTL] = do_sys_fbctl,
    [SYS_CHDIR] = do_sys_chdir,
    [SYS_GETCWD] = do_sys_getcwd,
    [SYS_GETDENTS] = do_sys_getdents,
    [SYS_PARTS] = do_sys_parts,
    [SYS_MODESET] = do_sys_modeset,
    [SYS_UNLINK] = do_sys_unlink,
    [SYS_RENAME] = do_sys_rename,
    [SYS_MKDIR] = do_sys_mkdir,
    [SYS_RMDIR] = do_sys_rmdir,
    [SYS_STAT] = do_sys_stat,
    [SYS_ARP_LOOKUP] = do_sys_arp_lookup,
    [SYS_ARP_TABLE] = do_sys_arp_table,
    [SYS_ICMP_PING] = do_sys_icmp_ping,
    [SYS_NETCFG_GET] = do_sys_netcfg_get,
    [SYS_NETCFG_SET] = do_sys_netcfg_set,
    [SYS_SOCKETPAIR] = do_sys_socketpair,
    [SYS_SOCKET] = do_sys_socket,
    [SYS_BIND] = do_sys_bind,
    [SYS_LISTEN] = do_sys_listen,
    [SYS_ACCEPT] = do_sys_accept,
    [SYS_CONNECT] = do_sys_connect,
    [SYS_SENDTO] = do_sys_sendto,
    [SYS_RECVFROM] = do_sys_recvfrom,
    [SYS_MMAP] = do_sys_mmap,
    [SYS_MUNMAP] = do_sys_munmap,
    [SYS_TIME_MS] = do_sys_time_ms,
    [SYS_DUP] = do_sys_dup,
    [SYS_YIELD] = do_sys_yield,
    [SYS_SHUTDOWN] = do_sys_shutdown,
    [SYS_NETDEV_INFO] = do_sys_netdev_info,
    [SYS_DHCP_INFO] = do_sys_dhcp_info,
    [SYS_NETSTAT_TCP] = do_sys_netstat_tcp,
    [SYS_NETSTAT_UDP] = do_sys_netstat_udp,
    [SYS_TRUNCATE] = do_sys_truncate,
    [SYS_FTRUNCATE] = do_sys_ftruncate,
    [SYS_FSYNC] = do_sys_fsync,
    [SYS_SYNC] = do_sys_sync,
    [SYS_CHMOD] = do_sys_chmod,
    [SYS_FCHMOD] = do_sys_fchmod,
    [SYS_UTIMENSAT] = do_sys_utimensat,
    [SYS_READLINK] = do_sys_readlink,
    [SYS_SYMLINK] = do_sys_symlink,
    [SYS_FSTAT] = do_sys_fstat,
    [SYS_FUTIMENS] = do_sys_futimens,
    [SYS_POLL] = do_sys_poll,
    [SYS_WALLTIME] = do_sys_walltime,
    [SYS_POWER] = do_sys_power,
    [SYS_OPENPTY] = do_sys_openpty,
    [SYS_ISATTY] = do_sys_isatty,
    [SYS_KILL] = do_sys_kill,
    [SYS_SIGACTION] = do_sys_sigaction,
    [SYS_SIGPROCMASK] = do_sys_sigprocmask,
    [SYS_SIGRETURN] = do_sys_sigreturn,
    [SYS_HWINFO] = do_sys_hwinfo,
    [SYS_ALARM] = do_sys_alarm,
    [SYS_PAUSE] = do_sys_pause,
    [SYS_SIGPENDING] = do_sys_sigpending,
    [SYS_SETPGID] = do_sys_setpgid,
    [SYS_GETPGID] = do_sys_getpgid,
    [SYS_GETPGRP] = do_sys_getpgrp,
    [SYS_SETSID] = do_sys_setsid,
    [SYS_GETSID] = do_sys_getsid,
    [SYS_FCNTL] = do_sys_fcntl,
[SYS_GETSOCKNAME] = do_sys_getsockname,
[SYS_GETPEERNAME] = do_sys_getpeername,
[SYS_IOCTL] = do_sys_ioctl,
[SYS_SENDMSG] = do_sys_sendmsg,
[SYS_RECVMSG] = do_sys_recvmsg,
[SYS_GETUID] = do_sys_getuid,
[SYS_GETEUID] = do_sys_geteuid,
[SYS_GETGID] = do_sys_getgid,
[SYS_GETEGID] = do_sys_getegid,
[SYS_GETRESUID] = do_sys_getresuid,
[SYS_GETRESGID] = do_sys_getresgid,
[SYS_SETUID] = do_sys_setuid,
[SYS_SETGID] = do_sys_setgid,
[SYS_SETEUID] = do_sys_seteuid,
[SYS_SETEGID] = do_sys_setegid,
[SYS_SETREUID] = do_sys_setreuid,
[SYS_SETREGID] = do_sys_setregid,
[SYS_SETRESUID] = do_sys_setresuid,
[SYS_SETRESGID] = do_sys_setresgid,
[SYS_SETGROUPS] = do_sys_setgroups,
[SYS_GETGROUPS] = do_sys_getgroups,
[SYS_CHROOT] = do_sys_chroot,
[SYS_UMASK] = do_sys_umask,
[SYS_ACCESS] = do_sys_access,
[SYS_CHOWN] = do_sys_chown,
[SYS_FCHOWN] = do_sys_fchown,
};

#define SYS_TABLE_N (sizeof(g_sys_table) / sizeof(g_sys_table[0]))

typedef struct exec_argset
{
    int argc;
    int envc;
    uint32_t used;
    char *argv[EXEC_MAX_ARGS + 1];
    char *envp[EXEC_MAX_ENVP + 1];
    char buf[];
} exec_argset_t;

static int copy_args_from_user(uint64_t uaddr, exec_argset_t *set,
                               char *kptrs[], int max_count, uint32_t *used)
{
    int n = 0;

    if (uaddr == 0)
        return 0;
    for (;;)
    {
        uint64_t base = uaddr + (uint64_t)n * 8ULL;
        uint64_t v;
        uint32_t rem;
        uint32_t len;

        if (n >= max_count)
            return -1;
        if (copy_from_user(&v, base, sizeof(v)) != 0)
            return -1;
        if (v == 0)
            break;
        if (*used >= (uint32_t)EXEC_ARG_BUDGET)
            return -1;
        rem = (uint32_t)EXEC_ARG_BUDGET - *used;
        if (copy_str_from_user(v, set->buf + *used, rem) != 0)
            return -1;
        len = (uint32_t)kernel_strlen(set->buf + *used) + 1u;
        kptrs[n++] = set->buf + *used;
        *used += len;
    }
    return n;
}

static void do_sys_execve(exception_frame_t *frame)
{
    char kpath[VFS_PATH_MAX];
    exec_argset_t *args;
    int kargc;
    int kenvc;
    uint64_t entry;
    uint64_t rsp;

    if (copy_str_from_user(frame->rdi, kpath, (uint32_t)sizeof(kpath)) != 0)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    args = (exec_argset_t *)kmalloc(sizeof(*args) + EXEC_ARG_BUDGET);
    if (args == NULL)
    {
        frame->rax = (uint64_t)-1;
        return;
    }
    kernel_memset(args, 0, (uint32_t)sizeof(*args));
    args->used = 0;
    kargc = copy_args_from_user(frame->rsi, args, args->argv, EXEC_MAX_ARGS,
                                &args->used);
    if (kargc >= 0)
        kenvc = copy_args_from_user(frame->rdx, args, args->envp,
                                    EXEC_MAX_ENVP, &args->used);
    else
        kenvc = -1;
    args->argc = kargc;
    args->envc = kenvc;
    if (kargc < 0 || kenvc < 0 ||
        user_exec_replace(kpath, args->argv, kargc, args->envp, kenvc,
                          &entry, &rsp) != 0)
    {
        kfree(args);
        frame->rax = (uint64_t)-1;
        return;
    }
    kfree(args);
    signal_reset_on_exec(sched_current());

    frame->rip = entry;
    frame->rsp = rsp;
    frame->rax = 0;
}

void handler_syscall(exception_frame_t *frame)
{
    uint64_t num = frame->rax;
    sys_fn_t fn;
    int interrupted;

    if (num >= (uint64_t)SYS_TABLE_N || g_sys_table[num] == NULL)
    {
        log_failure("SYSCALL", "unknown num=%llu\n",
                    (unsigned long long)num);
        frame->rax = (uint64_t)-1;
    }
    else
    {
        fn = g_sys_table[num];
        fn(frame);
    }
    interrupted = frame->rax == (uint64_t)(int64_t)-EINTR;
    signal_deliver_current(frame, num, interrupted);
    if (sched_current() != NULL &&
        sched_current()->state == TASK_STOPPED)
        yield();
}
