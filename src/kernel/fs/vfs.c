#include <kernel/fs/vfs.h>
#include <kernel/memory/heap.h>
#include <kernel/spinlock.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/timer.h>
#include <kernel/sched.h>

static const fs_driver_t *g_drivers[VFS_MAX_DRIVERS];
static int g_driver_count;
static vfs_mount_t g_mounts[VFS_MAX_MOUNTS];
static spinlock_t g_vfs_lock = SPINLOCK_INIT;
static int g_vfs_ready;

static int vfs_normalize(const char *src, char *dst, uint32_t dst_size)
{
    uint32_t i = 0;
    uint32_t j = 1;
    uint32_t start, len, need;

    if (!src || !dst || dst_size < 2 || src[0] != '/')
        return VFS_ERR_INVAL;
    dst[0] = '/';
    while (src[i])
    {
        while (src[i] == '/')
            i++;
        if (src[i] == '\0')
            break;
        start = i;
        while (src[i] && src[i] != '/')
            i++;
        len = i - start;
        if (len == 1 && src[start] == '.')
            continue;
        if (len == 2 && src[start] == '.' && src[start + 1] == '.')
        {
            while (j > 1 && dst[j - 1] != '/')
                j--;
            if (j > 1)
                j--;
            continue;
        }
        need = j + (j > 1 ? 1 : 0) + len;
        if (need >= dst_size)
            return VFS_ERR_INVAL;
        if (j > 1)
            dst[j++] = '/';
        kernel_memcpy(dst + j, (void *)(src + start), len);
        j += len;
    }
    dst[j] = '\0';
    return VFS_OK;
}

static int vfs_path_within(const char *path, const char *root)
{
    uint32_t rl;

    if (path == NULL || root == NULL || path[0] != '/' || root[0] != '/')
        return 0;
    rl = kernel_strlen(root);
    if (rl == 1)
        return 1;
    if (kernel_strncmp(path, root, rl) != 0)
        return 0;
    return path[rl] == '\0' || path[rl] == '/';
}

static int vfs_abspath(const char *path, char *out, uint32_t out_size)
{
    char joined[VFS_PATH_MAX];
    char vnorm[VFS_PATH_MAX];
    char vcwd[VFS_PATH_MAX];
    const char *root;
    const char *cwd;
    task_t *cur;
    uint32_t rl, vl, cl, pl, total;
    int rc;

    if (!path || path[0] == '\0')
        return VFS_ERR_INVAL;
    cur = sched_current();
    root = (cur != NULL && cur->root[0] == '/') ? cur->root : "/";
    cwd = (cur != NULL && cur->cwd[0] == '/') ? cur->cwd : root;
    rl = kernel_strlen(root);
    if (rl == 1)
    {
        kernel_strncpy(vcwd, cwd, sizeof(vcwd));
    }
    else if (!vfs_path_within(cwd, root) || kernel_strlen(cwd) == rl)
    {
        kernel_strncpy(vcwd, "/", sizeof(vcwd));
    }
    else
    {
        kernel_strncpy(vcwd, cwd + rl, sizeof(vcwd));
        if (vcwd[0] != '/')
            kernel_strncpy(vcwd, "/", sizeof(vcwd));
    }

    if (path[0] == '/')
    {
        rc = vfs_normalize(path, vnorm, sizeof(vnorm));
    }
    else
    {
        cl = kernel_strlen(vcwd);
        pl = kernel_strlen(path);
        if (cl + 1 + pl >= sizeof(joined))
            return VFS_ERR_INVAL;
        kernel_memcpy(joined, vcwd, cl);
        joined[cl] = '/';
        kernel_memcpy(joined + cl + 1, (void *)path, pl);
        joined[cl + 1 + pl] = '\0';
        rc = vfs_normalize(joined, vnorm, sizeof(vnorm));
    }
    if (rc != VFS_OK)
        return rc;
    vl = kernel_strlen(vnorm);
    if (rl == 1)
    {
        if (vl + 1 > out_size)
            return VFS_ERR_INVAL;
        kernel_memcpy(out, vnorm, vl + 1);
    }
    else if (vl == 1)
    {
        if (rl + 1 > out_size)
            return VFS_ERR_INVAL;
        kernel_memcpy(out, root, rl);
        out[rl] = '\0';
    }
    else
    {
        total = rl + vl;
        if (total + 1 > out_size)
            return VFS_ERR_INVAL;
        kernel_memcpy(out, root, rl);
        kernel_memcpy(out + rl, vnorm, vl + 1);
    }
    return VFS_OK;
}

static vfs_mount_t *vfs_resolve(const char *path, const char **rel_out)
{
    vfs_mount_t *best = NULL;
    uint32_t best_len = 0;
    int i;

    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        uint32_t ml;
        const char *mp;
        if (!g_mounts[i].used)
            continue;
        mp = g_mounts[i].mountpoint;
        ml = kernel_strlen(mp);
        if (ml == 1)
        {
            if (best == NULL)
            {
                best = &g_mounts[i];
                best_len = ml;
            }
            continue;
        }
        if (path[0] != mp[0])
            continue;
        if (kernel_strncmp(mp, path, ml) != 0)
            continue;
        if (path[ml] != '\0' && path[ml] != '/')
            continue;
        if (ml > best_len)
        {
            best = &g_mounts[i];
            best_len = ml;
        }
    }
    if (!best)
        return NULL;
    if (best_len == 1)
        *rel_out = path + 1;
    else
        *rel_out = path[best_len] == '/' ? path + best_len + 1 : path + best_len;
    return best;
}

static int vfs_locate_norm(const char *norm, vfs_mount_t **m_out,
                           const char **rel_out)
{
    uint64_t irq;

    *m_out = NULL;
    *rel_out = NULL;
    irq = spin_lock_irqsave(&g_vfs_lock);
    *m_out = vfs_resolve(norm, rel_out);
    if (*m_out)
        (*m_out)->open_count++;
    spin_unlock_irqrestore(&g_vfs_lock, irq);
    return *m_out ? VFS_OK : VFS_ERR_NOENT;
}

static int vfs_locate(const char *path, char *norm, uint32_t norm_size,
                      vfs_mount_t **m_out, const char **rel_out)
{
    int rc = vfs_abspath(path, norm, norm_size);

    if (rc != VFS_OK)
        return rc;
    return vfs_locate_norm(norm, m_out, rel_out);
}

static void vfs_unpin(vfs_mount_t *m);
static uint64_t vfs_mlock(vfs_mount_t *m);
static void vfs_munlock(vfs_mount_t *m, uint64_t flags);

static int vfs_stat_raw_norm(const char *norm, vfs_stat_info_t *out)
{
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (out == NULL)
        return VFS_ERR_INVAL;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    if (m->drv->stat_info)
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->stat_info(m, rel, out);
        vfs_munlock(m, lk);
    }
    else if (m->drv->stat)
    {
        uint64_t size = 0;
        uint32_t is_dir = 0;
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->stat(m, rel, &size, &is_dir);
        vfs_munlock(m, lk);
        if (rc == VFS_OK)
        {
            out->size = size;
            out->is_dir = is_dir;
            out->mode = is_dir ? (VFS_S_IFDIR | 0755u)
                               : (VFS_S_IFREG | 0666u);
            out->nlink = is_dir ? 2u : 1u;
            out->blocks = is_dir ? 0 : (size + 511u) / 512u;
        }
    }
    else
    {
        rc = VFS_ERR_NOTSUP;
    }
    vfs_unpin(m);
    return rc;
}

static int vfs_task_in_group(task_t *t, uint32_t gid)
{
    uint32_t i;

    if (t == NULL)
        return 0;
    if (t->egid == gid)
        return 1;
    for (i = 0; i < t->ngroups && i < NGROUPS_MAX; i++)
    {
        if (t->groups[i] == gid)
            return 1;
    }
    return 0;
}

/* mask ?? POSIX access ??R=4 W=2 X=1? */
static int vfs_mode_permits(const vfs_stat_info_t *st, int mask)
{
    task_t *t = sched_current();
    uint32_t bits;

    if (st == NULL)
        return 0;
    if (mask == 0)
        return 1;
    if (t == NULL)
        return 1;
    if (t->euid == 0)
    {
        if ((mask & VFS_ACCESS_X_OK) && !st->is_dir &&
            (st->mode & 0111u) == 0)
            return 0;
        return 1;
    }
    if (st->uid == t->euid)
        bits = (st->mode >> 6) & 7u;
    else if (vfs_task_in_group(t, st->gid))
        bits = (st->mode >> 3) & 7u;
    else
        bits = st->mode & 7u;
    return ((int)bits & mask) == mask;
}

/* ??????????????????????x???? */
static int vfs_check_traverse_norm(const char *norm)
{
    task_t *t = sched_current();
    const char *root;
    char prefix[VFS_PATH_MAX];
    vfs_stat_info_t st;
    uint32_t rl, len, i, start;
    int rc;

    if (norm == NULL || norm[0] != '/')
        return VFS_ERR_INVAL;
    if (t == NULL || t->euid == 0)
        return VFS_OK;
    root = (t->root[0] == '/') ? t->root : "/";
    if (!vfs_path_within(norm, root))
        return VFS_ERR_ACCES;
    rl = kernel_strlen(root);
    start = (rl == 1) ? 0 : rl;
    kernel_strncpy(prefix, norm, sizeof(prefix));
    len = kernel_strlen(prefix);

    if (rl == 1)
    {
        rc = vfs_stat_raw_norm("/", &st);
        if (rc == VFS_OK)
        {
            if (!st.is_dir)
                return VFS_ERR_NOTDIR;
            if (!vfs_mode_permits(&st, VFS_ACCESS_X_OK))
                return VFS_ERR_ACCES;
        }
    }
    else
    {
        if (rl >= sizeof(prefix))
            return VFS_ERR_RANGE;
        prefix[rl] = '\0';
        rc = vfs_stat_raw_norm(prefix, &st);
        if (rc == VFS_OK)
        {
            if (!st.is_dir)
                return VFS_ERR_NOTDIR;
            if (!vfs_mode_permits(&st, VFS_ACCESS_X_OK))
                return VFS_ERR_ACCES;
        }
        prefix[rl] = norm[rl];
    }
    for (i = start + 1; i < len; i++)
    {
        if (prefix[i] == '/')
        {
            prefix[i] = '\0';
            rc = vfs_stat_raw_norm(prefix, &st);
            if (rc == VFS_OK)
            {
                if (!st.is_dir)
                    return VFS_ERR_NOTDIR;
                if (!vfs_mode_permits(&st, VFS_ACCESS_X_OK))
                    return VFS_ERR_ACCES;
            }
            else if (rc != VFS_ERR_NOENT)
            {
                return rc;
            }
            prefix[i] = '/';
        }
    }
    return VFS_OK;
}

static void vfs_parent_of(const char *norm, char *out, uint32_t cap)
{
    uint32_t len = kernel_strlen(norm);
    uint32_t i;

    if (len <= 1)
    {
        kernel_strncpy(out, "/", cap);
        return;
    }
    i = len;
    while (i > 1 && norm[i - 1] != '/')
        i--;
    if (i <= 1 || i - 1 >= cap)
    {
        kernel_strncpy(out, "/", cap);
        return;
    }
    kernel_memcpy(out, norm, i - 1);
    out[i - 1] = '\0';
}

static int vfs_check_parent_we_norm(const char *norm)
{
    task_t *t = sched_current();
    char parent[VFS_PATH_MAX];
    vfs_stat_info_t st;
    int rc;

    if (t == NULL || t->euid == 0)
        return VFS_OK;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    vfs_parent_of(norm, parent, sizeof(parent));
    rc = vfs_stat_raw_norm(parent, &st);
    if (rc != VFS_OK)
        return rc;
    if (!st.is_dir)
        return VFS_ERR_NOTDIR;
    if (!vfs_mode_permits(&st, VFS_ACCESS_W_OK | VFS_ACCESS_X_OK))
        return VFS_ERR_ACCES;
    return VFS_OK;
}

static int vfs_check_sticky_norm(const char *norm, const char *parent)
{
    task_t *t = sched_current();
    vfs_stat_info_t pst;
    vfs_stat_info_t tst;
    int rc;

    if (t == NULL || t->euid == 0)
        return VFS_OK;
    rc = vfs_stat_raw_norm(parent, &pst);
    if (rc != VFS_OK)
        return rc;
    if ((pst.mode & VFS_S_ISVTX) == 0)
        return VFS_OK;
    rc = vfs_stat_raw_norm(norm, &tst);
    if (rc != VFS_OK)
        return rc;
    if (t->euid == pst.uid || t->euid == tst.uid)
        return VFS_OK;
    return VFS_ERR_PERM;
}

static int vfs_check_parent_modify_norm(const char *norm)
{
    char parent[VFS_PATH_MAX];
    int rc;

    rc = vfs_check_parent_we_norm(norm);
    if (rc != VFS_OK)
        return rc;
    vfs_parent_of(norm, parent, sizeof(parent));
    return vfs_check_sticky_norm(norm, parent);
}

static void vfs_unpin(vfs_mount_t *m)
{
    uint64_t irq;

    if (m == NULL) /* 无挂载点的匿名对象（如 socketpair 端点） */
        return;
    irq = spin_lock_irqsave(&g_vfs_lock);
    m->open_count--;
    spin_unlock_irqrestore(&g_vfs_lock, irq);
}

static uint64_t vfs_mlock(vfs_mount_t *m)
{
    if (m == NULL)
        return 0;
    return spin_lock_irqsave(&m->lock);
}

static void vfs_munlock(vfs_mount_t *m, uint64_t flags)
{
    if (m != NULL)
        spin_unlock_irqrestore(&m->lock, flags);
}

static uint64_t vfs_now_sec(void)
{
    return uptime_ms() / 1000ull;
}

void init_vfs()
{
    int i;
    uint64_t flags = spin_lock_irqsave(&g_vfs_lock);
    for (i = 0; i < VFS_MAX_DRIVERS; i++)
        g_drivers[i] = NULL;
    g_driver_count = 0;
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        g_mounts[i].used = 0;
        spin_lock_init(&g_mounts[i].lock);
        g_mounts[i].drv = NULL;
        g_mounts[i].priv = NULL;
        g_mounts[i].mountpoint[0] = '\0';
        g_mounts[i].dev[0] = '\0';
    }
    g_vfs_ready = 1;
    spin_unlock_irqrestore(&g_vfs_lock, flags);
    log_success("VFS", "init facade+strategy ready\n");
}

int vfs_register_driver(const fs_driver_t *drv)
{
    uint64_t flags;
    int i;
    if (!g_vfs_ready || !drv || !drv->name || !drv->mount || !drv->open)
        return VFS_ERR_INVAL;
    flags = spin_lock_irqsave(&g_vfs_lock);
    for (i = 0; i < g_driver_count; i++)
    {
        if (kernel_strcmp(g_drivers[i]->name, drv->name) == 0)
        {
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            return VFS_ERR_EXIST;
        }
    }
    if (g_driver_count >= VFS_MAX_DRIVERS)
    {
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return VFS_ERR_NOSPC;
    }
    g_drivers[g_driver_count++] = drv;
    spin_unlock_irqrestore(&g_vfs_lock, flags);
    log_success("VFS", "register driver='%s'\n", drv->name);
    return VFS_OK;
}

static const fs_driver_t *vfs_find_driver(const char *name)
{
    int i;
    for (i = 0; i < g_driver_count; i++)
        if (kernel_strcmp(g_drivers[i]->name, name) == 0)
            return g_drivers[i];
    return NULL;
}

int vfs_mount(const char *fs_name, const char *mountpoint, const char *dev)
{
    char norm[VFS_PATH_MAX];
    const fs_driver_t *drv;
    vfs_mount_t *slot = NULL;
    uint64_t flags;
    int i, rc;

    if (!g_vfs_ready || !fs_name || !mountpoint || mountpoint[0] != '/')
        return VFS_ERR_INVAL;
    if (vfs_normalize(mountpoint, norm, sizeof(norm)) != VFS_OK)
        return VFS_ERR_INVAL;

    flags = spin_lock_irqsave(&g_vfs_lock);
    drv = vfs_find_driver(fs_name);
    if (!drv)
    {
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return VFS_ERR_NODEV;
    }
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        if (g_mounts[i].used && kernel_strcmp(g_mounts[i].mountpoint, norm) == 0)
        {
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            return VFS_ERR_BUSY;
        }
    }
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        if (!g_mounts[i].used)
        {
            slot = &g_mounts[i];
            break;
        }
    }
    if (!slot)
    {
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return VFS_ERR_NOSPC;
    }
    slot->used = 1;
    spin_lock_init(&slot->lock);
    slot->drv = drv;
    slot->priv = NULL;
    kernel_strncpy(slot->mountpoint, norm, sizeof(slot->mountpoint));
    kernel_strncpy(slot->dev, dev ? dev : "", sizeof(slot->dev));
    spin_unlock_irqrestore(&g_vfs_lock, flags);

    rc = drv->mount(slot, dev ? dev : "");
    if (rc != VFS_OK)
    {
        flags = spin_lock_irqsave(&g_vfs_lock);
        slot->used = 0;
        slot->drv = NULL;
        slot->priv = NULL;
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return rc;
    }
    log_success("VFS", "mount %s -> %s driver='%s'\n", slot->dev, slot->mountpoint, fs_name);
    return VFS_OK;
}

int vfs_mount_lookup(const char *dev, char *mp_out, uint32_t mp_size,
                     char *fs_out, uint32_t fs_size)
{
    uint64_t flags;
    int i;

    if (!g_vfs_ready || !dev || !mp_out || mp_size == 0 || !fs_out || fs_size == 0)
        return VFS_ERR_INVAL;
    flags = spin_lock_irqsave(&g_vfs_lock);
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        if (g_mounts[i].used && kernel_strcmp(g_mounts[i].dev, dev) == 0 &&
            g_mounts[i].drv != NULL)
        {
            kernel_strncpy(mp_out, g_mounts[i].mountpoint, mp_size);
            kernel_strncpy(fs_out, g_mounts[i].drv->name, fs_size);
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            return VFS_OK;
        }
    }
    spin_unlock_irqrestore(&g_vfs_lock, flags);
    return VFS_ERR_NOENT;
}

int vfs_unmount(const char *mountpoint)
{
    char norm[VFS_PATH_MAX];
    uint64_t flags;
    int i, rc;

    if (!g_vfs_ready || !mountpoint)
        return VFS_ERR_INVAL;
    if (vfs_normalize(mountpoint, norm, sizeof(norm)) != VFS_OK)
        return VFS_ERR_INVAL;

    flags = spin_lock_irqsave(&g_vfs_lock);
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        if (g_mounts[i].used && kernel_strcmp(g_mounts[i].mountpoint, norm) == 0)
            break;
    }
    if (i >= VFS_MAX_MOUNTS)
    {
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return VFS_ERR_NOENT;
    }
    if (g_mounts[i].open_count > 0)
    {
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        return VFS_ERR_BUSY;
    }
    g_mounts[i].used = 0;
    spin_unlock_irqrestore(&g_vfs_lock, flags);

    if (g_mounts[i].drv->unmount)
    {
        rc = g_mounts[i].drv->unmount(&g_mounts[i]);
        if (rc != VFS_OK)
        {
            flags = spin_lock_irqsave(&g_vfs_lock);
            g_mounts[i].used = 1;
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            return rc;
        }
    }
    flags = spin_lock_irqsave(&g_vfs_lock);
    g_mounts[i].drv = NULL;
    g_mounts[i].priv = NULL;
    spin_unlock_irqrestore(&g_vfs_lock, flags);
    return VFS_OK;
}

int vfs_open_mode(const char *path, int flags, uint32_t mode,
               vfs_file_t **out)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    vfs_file_t *f;
    vfs_stat_info_t st;
    task_t *cur;
    int rc;

    if (!g_vfs_ready || !path || !out)
        return VFS_ERR_INVAL;
    *out = NULL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc == VFS_OK)
    {
        int need = 0;

        if ((flags & VFS_O_CREAT) && (flags & VFS_O_EXCL))
            return VFS_ERR_EXIST;
        if ((flags & 0x03) != VFS_O_WRONLY)
            need |= VFS_ACCESS_R_OK;
        if ((flags & 0x03) != VFS_O_RDONLY || (flags & VFS_O_TRUNC))
            need |= VFS_ACCESS_W_OK;
        if (!vfs_mode_permits(&st, need))
            return VFS_ERR_ACCES;
    }
    else if (rc == VFS_ERR_NOENT)
    {
        if (!(flags & VFS_O_CREAT))
            return VFS_ERR_NOENT;
        rc = vfs_check_parent_we_norm(norm);
        if (rc != VFS_OK)
            return rc;
    }
    else
    {
        return rc;
    }

    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->open)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    f = (vfs_file_t *)kmalloc(sizeof(vfs_file_t));
    if (!f)
    {
        vfs_unpin(m);
        return VFS_ERR_NOMEM;
    }
    kernel_memset(f, 0, (uint32_t)sizeof(*f));
    f->mnt = m;
    f->drv = m->drv;
    f->flags = flags;
    f->pos = 0;
    cur = sched_current();
    f->create_mode = mode & 0777u;
    if (cur != NULL)
        f->create_mode &= ~(cur->umask & 0777u);
    f->create_uid = cur != NULL ? cur->euid : 0;
    f->create_gid = cur != NULL ? cur->egid : 0;

    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->open(m, rel, flags, f);
        if (rc == VFS_OK && (flags & VFS_O_APPEND) && f->drv->seek)
            f->drv->seek(f, 0, VFS_SEEK_END);
        vfs_munlock(m, lk);
    }
    if (rc != VFS_OK)
    {
        kfree(f);
        vfs_unpin(m);
        return rc;
    }
    *out = f;
    return VFS_OK;
}

int vfs_open(const char *path, int flags, vfs_file_t **out)
{
    return vfs_open_mode(path, flags, 0644u, out);
}

int vfs_close(vfs_file_t *f)
{
    int rc;
    uint64_t lk;

    if (!f)
        return VFS_ERR_INVAL;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->close ? f->drv->close(f) : VFS_OK;
    vfs_munlock(f->mnt, lk);
    vfs_unpin(f->mnt);
    kfree(f);
    return rc;
}

int64_t vfs_read(vfs_file_t *f, void *buf, uint64_t len)
{
    uint64_t lk;
    int64_t rc;

    if (!f || (!buf && len))
        return VFS_ERR_INVAL;
    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if ((f->flags & 0x03) == VFS_O_WRONLY)
        return VFS_ERR_INVAL;
    if (!f->drv->read)
        return VFS_ERR_NOTSUP;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->read(f, buf, len);
    vfs_munlock(f->mnt, lk);
    return rc;
}

int64_t vfs_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    uint64_t lk;
    int64_t rc;

    if (!f || (!buf && len))
        return VFS_ERR_INVAL;
    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if ((f->flags & 0x03) == VFS_O_RDONLY)
        return VFS_ERR_INVAL;
    if (!f->drv->write)
        return VFS_ERR_NOTSUP;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->write(f, buf, len);
    vfs_munlock(f->mnt, lk);
    return rc;
}

int64_t vfs_seek(vfs_file_t *f, int64_t off, int whence)
{
    uint64_t lk;
    int64_t rc;

    if (!f || (whence != VFS_SEEK_SET && whence != VFS_SEEK_CUR && whence != VFS_SEEK_END))
        return VFS_ERR_INVAL;
    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!f->drv->seek)
        return VFS_ERR_NOTSUP;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->seek(f, off, whence);
    vfs_munlock(f->mnt, lk);
    return rc;
}

static int vfs_convert_times(const vfs_timespec_t times[2],
                             uint64_t *atime_out, uint64_t *mtime_out)
{
    uint64_t now = vfs_now_sec();
    uint64_t sec[2];
    int i;

    if (!times)
    {
        *atime_out = now;
        *mtime_out = now;
        return VFS_OK;
    }
    for (i = 0; i < 2; i++)
    {
        const vfs_timespec_t *t = &times[i];

        if (t->nsec == (int64_t)VFS_UTIME_NOW)
            sec[i] = now;
        else if (t->nsec == (int64_t)VFS_UTIME_OMIT)
            sec[i] = VFS_TIME_OMIT;
        else
        {
            if (t->sec < 0 || t->nsec < 0 || t->nsec >= 1000000000LL)
                return VFS_ERR_INVAL;
            sec[i] = (uint64_t)t->sec;
        }
    }
    *atime_out = sec[0];
    *mtime_out = sec[1];
    return VFS_OK;
}

int vfs_ftruncate(vfs_file_t *f, uint64_t len)
{
    int rc;
    uint64_t lk;

    if (!f)
        return VFS_ERR_INVAL;
    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if ((f->flags & 0x03) == VFS_O_RDONLY)
        return VFS_ERR_INVAL;
    if (!f->drv->truncate)
        return VFS_ERR_NOTSUP;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->truncate(f, len);
    if (rc == VFS_OK)
        f->size = len;
    vfs_munlock(f->mnt, lk);
    return rc;
}

int vfs_truncate(const char *path, uint64_t len)
{
    vfs_file_t *f = NULL;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_open(path, VFS_O_RDWR, &f);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_ftruncate(f, len);
    vfs_close(f);
    return rc;
}

static int vfs_stat_norm(const char *norm, uint64_t *size_out,
                        uint32_t *is_dir_out)
{
    vfs_mount_t *m;
    const char *rel;
    int rc;

    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->stat)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->stat(m, rel, size_out, is_dir_out);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_stat(const char *path, uint64_t *size_out, uint32_t *is_dir_out)
{
    char norm[VFS_PATH_MAX];
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    return vfs_stat_norm(norm, size_out, is_dir_out);
}

int vfs_fsync(vfs_file_t *f)
{
    uint64_t lk;
    int rc;

    if (!f)
        return VFS_ERR_INVAL;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->fsync ? f->drv->fsync(f) : VFS_OK;
    vfs_munlock(f->mnt, lk);
    return rc;
}

int vfs_sync(void)
{
    int i;
    int rc = VFS_OK;

    if (!g_vfs_ready)
        return VFS_ERR_INVAL;
    for (i = 0; i < VFS_MAX_MOUNTS; i++)
    {
        vfs_mount_t *m = &g_mounts[i];
        uint64_t flags = spin_lock_irqsave(&g_vfs_lock);
        uint64_t lk;
        int r;

        if (!m->used || !m->drv || !m->drv->sync)
        {
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            continue;
        }
        m->open_count++;
        spin_unlock_irqrestore(&g_vfs_lock, flags);
        lk = vfs_mlock(m);
        r = m->drv->sync(m);
        vfs_munlock(m, lk);
        vfs_unpin(m);
        if (rc == VFS_OK && r != VFS_OK)
            rc = r;
    }
    return rc;
}

int vfs_stat_info(const char *path, vfs_stat_info_t *out)
{
    char norm[VFS_PATH_MAX];
    int rc;

    if (!g_vfs_ready || !path || !out)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    return vfs_stat_raw_norm(norm, out);
}

int vfs_fstat_info(vfs_file_t *f, vfs_stat_info_t *out)
{
    uint64_t lk;
    int rc;

    if (!f || !out)
        return VFS_ERR_INVAL;
    if (!f->drv->fstat_info)
        return VFS_ERR_NOTSUP;
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    lk = vfs_mlock(f->mnt);
    rc = f->drv->fstat_info(f, out);
    vfs_munlock(f->mnt, lk);
    return rc;
}

int vfs_file_is_tty(vfs_file_t *f)
{
    if (!f || !f->drv || !f->drv->is_tty)
        return 0;
    return f->drv->is_tty(f) ? 1 : 0;
}

int vfs_chmod(const char *path, uint32_t mode)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    vfs_stat_info_t st;
    task_t *t;
    uint32_t newmode = mode & 07777u;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc != VFS_OK)
        return rc;
    t = sched_current();
    if (t != NULL && t->euid != 0)
    {
        if (st.uid != t->euid)
            return VFS_ERR_PERM;
        if ((newmode & VFS_S_ISGID) && !vfs_task_in_group(t, st.gid))
            newmode &= ~VFS_S_ISGID;
    }
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->chmod)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->chmod(m, rel, newmode);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_fchmod(vfs_file_t *f, uint32_t mode)
{
    vfs_stat_info_t st;
    task_t *t;
    uint32_t newmode = mode & 07777u;
    uint64_t lk;
    int rc;

    if (!f)
        return VFS_ERR_INVAL;
    if (!f->drv->fchmod)
        return VFS_ERR_NOTSUP;
    rc = vfs_fstat_info(f, &st);
    if (rc != VFS_OK)
        return rc;
    t = sched_current();
    if (t != NULL && t->euid != 0)
    {
        if (st.uid != t->euid)
            return VFS_ERR_PERM;
        if ((newmode & VFS_S_ISGID) && !vfs_task_in_group(t, st.gid))
            newmode &= ~VFS_S_ISGID;
    }
    lk = vfs_mlock(f->mnt);
    rc = f->drv->fchmod(f, newmode);
    vfs_munlock(f->mnt, lk);
    return rc;
}

static int vfs_chown_validate(const vfs_stat_info_t *st, uint32_t uid,
                              uint32_t gid)
{
    task_t *t = sched_current();

    if (t == NULL || t->euid == 0)
        return VFS_OK;
    if (st->uid != t->euid)
        return VFS_ERR_PERM;
    if (uid != (uint32_t)-1 && uid != st->uid)
        return VFS_ERR_PERM;
    if (gid != (uint32_t)-1 && gid != st->gid &&
        !vfs_task_in_group(t, gid))
        return VFS_ERR_PERM;
    return VFS_OK;
}

int vfs_chown(const char *path, uint32_t uid, uint32_t gid)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    vfs_stat_info_t st;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_chown_validate(&st, uid, gid);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->chown)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->chown(m, rel, uid, gid);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_fchown(vfs_file_t *f, uint32_t uid, uint32_t gid)
{
    vfs_stat_info_t st;
    uint64_t lk;
    int rc;

    if (!f)
        return VFS_ERR_INVAL;
    if (!f->drv->fchown)
        return VFS_ERR_NOTSUP;
    rc = vfs_fstat_info(f, &st);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_chown_validate(&st, uid, gid);
    if (rc != VFS_OK)
        return rc;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->fchown(f, uid, gid);
    vfs_munlock(f->mnt, lk);
    return rc;
}

int vfs_access(const char *path, int mask)
{
    char norm[VFS_PATH_MAX];
    vfs_stat_info_t st;
    int rc;

    if ((mask & ~7) != 0)
        return VFS_ERR_INVAL;
    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc != VFS_OK)
        return rc;
    if (!vfs_mode_permits(&st, mask))
        return VFS_ERR_ACCES;
    return VFS_OK;
}

int vfs_utimens(const char *path, const vfs_timespec_t times[2], int flags)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    uint64_t atime, mtime;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    if ((flags & ~(int)VFS_AT_SYMLINK_NOFOLLOW) != 0)
        return VFS_ERR_INVAL;
    rc = vfs_convert_times(times, &atime, &mtime);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate(path, norm, sizeof(norm), &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->utimens)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->utimens(m, rel, atime, mtime);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_futimens(vfs_file_t *f, const vfs_timespec_t times[2])
{
    uint64_t atime, mtime;
    uint64_t lk;
    int rc;

    if (!f)
        return VFS_ERR_INVAL;
    rc = vfs_convert_times(times, &atime, &mtime);
    if (rc != VFS_OK)
        return rc;
    if (!f->drv->futimens)
        return VFS_ERR_NOTSUP;
    lk = vfs_mlock(f->mnt);
    rc = f->drv->futimens(f, atime, mtime);
    vfs_munlock(f->mnt, lk);
    return rc;
}

int vfs_symlink(const char *target, const char *linkpath)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (!g_vfs_ready || !target || !linkpath || target[0] == '\0')
        return VFS_ERR_INVAL;
    rc = vfs_abspath(linkpath, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_we_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (rel[0] == '\0')
    {
        vfs_unpin(m);
        return VFS_ERR_EXIST;
    }
    if (!m->drv->symlink)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->symlink(m, target, rel);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_readlink(const char *path, char *buf, uint32_t cap)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (!g_vfs_ready || !path || !buf || cap == 0)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->readlink)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->readlink(m, rel, buf, cap);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_mkdir_mode(const char *path, uint32_t mode)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    vfs_stat_info_t st;
    task_t *cur;
    uint32_t cmode;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc == VFS_OK)
        return VFS_ERR_EXIST;
    if (rc != VFS_ERR_NOENT)
        return rc;
    rc = vfs_check_parent_we_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (rel[0] == '\0')
    {
        vfs_unpin(m);
        return VFS_ERR_EXIST;
    }
    if (!m->drv->mkdir)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    cur = sched_current();
    cmode = mode & 0777u;
    if (cur != NULL)
        cmode &= ~(cur->umask & 0777u);
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->mkdir(m, rel, cmode, cur != NULL ? cur->euid : 0,
                           cur != NULL ? cur->egid : 0);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_mkdir(const char *path)
{
    return vfs_mkdir_mode(path, 0755u);
}

int vfs_rmdir(const char *path)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_modify_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (rel[0] == '\0')
    {
        vfs_unpin(m);
        return VFS_ERR_BUSY;
    }
    if (!m->drv->rmdir)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->rmdir(m, rel);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_unlink(const char *path)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_modify_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (rel[0] == '\0')
    {
        vfs_unpin(m);
        return VFS_ERR_BUSY;
    }
    if (!m->drv->unlink)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->unlink(m, rel);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_rename(const char *from, const char *to)
{
    char nfrom[VFS_PATH_MAX];
    char nto[VFS_PATH_MAX];
    vfs_mount_t *mf;
    vfs_mount_t *mt;
    const char *rf;
    const char *rt;
    int rc;

    if (!g_vfs_ready || !from || !to)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(from, nfrom, sizeof(nfrom));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_abspath(to, nto, sizeof(nto));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_modify_norm(nfrom);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_we_norm(nto);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(nfrom, &mf, &rf);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(nto, &mt, &rt);
    if (rc != VFS_OK)
    {
        vfs_unpin(mf);
        return rc;
    }

    /* ?????????????????????? NOTSUP ??????? */
    if (mf != mt || rf[0] == '\0' || rt[0] == '\0')
        rc = VFS_ERR_NOTSUP;
    else if (!mf->drv->rename)
        rc = VFS_ERR_NOTSUP;
    else
    {
        uint64_t lk = vfs_mlock(mf);

        rc = mf->drv->rename(mf, rf, rt);
        vfs_munlock(mf, lk);
    }

    vfs_unpin(mf);
    vfs_unpin(mt);
    return rc;
}

int vfs_mkfifo(const char *path)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_parent_we_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (rel[0] == '\0')
    {
        vfs_unpin(m);
        return VFS_ERR_EXIST;
    }
    if (!m->drv->mkfifo)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }
    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->mkfifo(m, rel);
        vfs_munlock(m, lk);
    }
    vfs_unpin(m);
    return rc;
}

int vfs_opendir(const char *path, vfs_dir_t **out)
{
    char norm[VFS_PATH_MAX];
    vfs_mount_t *m;
    const char *rel;
    vfs_dir_t *d;
    vfs_stat_info_t st;
    int rc;

    if (!g_vfs_ready || !path || !out)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc != VFS_OK)
        return rc;
    if (!st.is_dir)
        return VFS_ERR_NOTDIR;
    if (!vfs_mode_permits(&st, VFS_ACCESS_R_OK))
        return VFS_ERR_ACCES;
    rc = vfs_locate_norm(norm, &m, &rel);
    if (rc != VFS_OK)
        return rc;
    if (!m->drv->opendir || !m->drv->readdir || !m->drv->closedir)
    {
        vfs_unpin(m);
        return VFS_ERR_NOTSUP;
    }

    d = (vfs_dir_t *)kmalloc(sizeof(vfs_dir_t));
    if (!d)
    {
        vfs_unpin(m);
        return VFS_ERR_NOMEM;
    }
    kernel_memset(d, 0, (uint32_t)sizeof(*d));
    d->mnt = m;
    d->drv = m->drv;
    kernel_strncpy(d->base_path, norm, sizeof(d->base_path));
    d->mount_scan = -1;

    {
        uint64_t lk = vfs_mlock(m);

        rc = m->drv->opendir(m, rel, d);
        vfs_munlock(m, lk);
    }
    if (rc != VFS_OK)
    {
        kfree(d);
        vfs_unpin(m);
        return rc;
    }
    *out = d;
    return VFS_OK;
}

int vfs_readdir(vfs_dir_t *d, vfs_dirent_t *out)
{
    int rc;
    uint64_t flags;
    int i;

    if (!d || !out)
        return VFS_ERR_INVAL;
    if (d->mount_scan < 0)
    {
        uint64_t lk = vfs_mlock(d->mnt);

        rc = d->drv->readdir(d, out);
        vfs_munlock(d->mnt, lk);
        if (rc == VFS_OK)
            return VFS_OK;
        d->mount_scan = 0;
    }
    flags = spin_lock_irqsave(&g_vfs_lock);
    while (d->mount_scan < VFS_MAX_MOUNTS)
    {
        const char *mp;
        const char *base = d->base_path;
        uint32_t bl;
        uint32_t ml;
        const char *tail;

        i = d->mount_scan++;
        if (!g_mounts[i].used)
            continue;
        mp = g_mounts[i].mountpoint;
        bl = kernel_strlen(base);
        ml = kernel_strlen(mp);
        if (ml <= bl)
            continue;
        if (bl == 1)
        {
            if (mp[0] != '/')
                continue;
            tail = mp + 1;
        }
        else
        {
            uint32_t k;

            for (k = 0; k < bl; k++)
            {
                if (mp[k] != base[k])
                    break;
            }
            if (k != bl || mp[bl] != '/')
                continue;
            tail = mp + bl + 1;
        }
        {
            uint32_t k = 0;

            while (tail[k] != '\0' && tail[k] != '/')
                k++;
            if (tail[k] != '\0' || k == 0)
                continue;
            if (k >= (uint32_t)VFS_NAME_MAX)
                k = (uint32_t)VFS_NAME_MAX - 1;
            kernel_memcpy(out->name, tail, k);
            out->name[k] = '\0';
            out->is_dir = 1;
            out->size = 0;
            spin_unlock_irqrestore(&g_vfs_lock, flags);
            return VFS_OK;
        }
    }
    spin_unlock_irqrestore(&g_vfs_lock, flags);
    return VFS_ERR_NOENT;
}

int vfs_closedir(vfs_dir_t *d)
{
    int rc;
    uint64_t lk;

    if (!d)
        return VFS_ERR_INVAL;
    lk = vfs_mlock(d->mnt);
    rc = d->drv->closedir(d);
    vfs_munlock(d->mnt, lk);
    vfs_unpin(d->mnt);
    kfree(d);
    return rc;
}

int vfs_chdir(const char *path)
{
    char norm[VFS_PATH_MAX];
    vfs_stat_info_t st;
    task_t *cur;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    cur = sched_current();
    if (cur == NULL)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_check_traverse_norm(norm);
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_raw_norm(norm, &st);
    if (rc != VFS_OK)
        return rc;
    if (!st.is_dir)
        return VFS_ERR_NOTDIR;
    if (!vfs_mode_permits(&st, VFS_ACCESS_X_OK))
        return VFS_ERR_ACCES;
    kernel_strncpy(cur->cwd, norm, sizeof(cur->cwd));
    return VFS_OK;
}

int vfs_getcwd(char *buf, uint32_t size)
{
    task_t *cur;
    const char *cwd;
    const char *root;
    const char *virt;
    uint32_t rl, vl;

    if (!g_vfs_ready || !buf || size == 0)
        return VFS_ERR_INVAL;
    cur = sched_current();
    root = (cur != NULL && cur->root[0] == '/') ? cur->root : "/";
    cwd = (cur != NULL && cur->cwd[0] == '/') ? cur->cwd : root;
    rl = kernel_strlen(root);
    if (rl == 1)
    {
        virt = cwd;
    }
    else if (!vfs_path_within(cwd, root) || kernel_strlen(cwd) == rl)
    {
        virt = "/";
    }
    else
    {
        virt = cwd + rl;
        if (virt[0] != '/')
            virt = "/";
    }
    vl = kernel_strlen(virt);
    if (vl + 1 > size)
        return VFS_ERR_RANGE;
    kernel_memcpy(buf, virt, vl + 1);
    return VFS_OK;
}

/* ?? syscall ???? euid==0 ????root ???????????? */
int vfs_chroot(const char *path)
{
    char norm[VFS_PATH_MAX];
    uint64_t size = 0;
    uint32_t is_dir = 0;
    task_t *cur;
    int rc;

    if (!g_vfs_ready || !path)
        return VFS_ERR_INVAL;
    cur = sched_current();
    if (cur == NULL)
        return VFS_ERR_INVAL;
    rc = vfs_abspath(path, norm, sizeof(norm));
    if (rc != VFS_OK)
        return rc;
    rc = vfs_stat_norm(norm, &size, &is_dir);
    if (rc != VFS_OK)
        return rc;
    if (!is_dir)
        return VFS_ERR_NOTDIR;
    kernel_strncpy(cur->root, norm, sizeof(cur->root));
    if (!vfs_path_within(cur->cwd, cur->root))
        kernel_strncpy(cur->cwd, cur->root, sizeof(cur->cwd));
    return VFS_OK;
}
