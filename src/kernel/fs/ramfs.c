#include <kernel/fs/ramfs.h>
#include <kernel/fs/vfs.h>
#include <kernel/memory/heap.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/timer.h>

static uint64_t ramfs_now_sec(void)
{
    return uptime_ms() / 1000ull;
}

static uint32_t ramfs_next_comp(const char **p, const char *end, const char **comp)
{
    const char *s = *p;
    while (s < end && *s == '/')
        s++;
    if (s >= end)
    {
        *p = s;
        return 0;
    }
    *comp = s;
    while (s < end && *s != '/')
        s++;
    *p = s;
    return (uint32_t)(s - *comp);
}

static int ramfs_name_eq(const char *name, const char *comp, uint32_t len)
{
    return kernel_strlen(name) == len && kernel_memcmp((void *)name, (void *)comp, len) == 0;
}

static ramfs_node_t *ramfs_child_find(ramfs_node_t *dir, const char *comp, uint32_t len)
{
    ramfs_node_t *c;
    for (c = dir->child; c; c = c->sibling)
        if (ramfs_name_eq(c->name, comp, len))
            return c;
    return NULL;
}

static void ramfs_child_link(ramfs_node_t *dir, ramfs_node_t *node)
{
    ramfs_node_t **pp = &dir->child;

    while (*pp && kernel_strcmp((*pp)->name, node->name) < 0)
        pp = &(*pp)->sibling;
    node->sibling = *pp;
    *pp = node;
    node->parent = dir;
}

static void ramfs_child_unlink(ramfs_node_t *node)
{
    ramfs_node_t **pp = &node->parent->child;

    while (*pp && *pp != node)
        pp = &(*pp)->sibling;
    if (*pp == node)
        *pp = node->sibling;
    node->sibling = NULL;
    node->parent = NULL;
}

static void ramfs_split(const char *rel, uint32_t len, uint32_t *parent_len,
                        const char **leaf, uint32_t *leaf_len)
{
    uint32_t i = len;

    while (i > 0 && rel[i - 1] != '/')
        i--;
    *leaf = rel + i;
    *leaf_len = len - i;
    *parent_len = i > 0 ? i - 1 : 0;
}

static int ramfs_lookup(ramfs_sb_t *sb, const char *path, uint32_t len, ramfs_node_t **out)
{
    const char *p = path;
    const char *end = path + len;
    const char *comp;
    ramfs_node_t *cur = sb->root;
    ramfs_node_t *c;
    uint32_t clen;

    while ((clen = ramfs_next_comp(&p, end, &comp)) != 0)
    {
        if (!cur->is_dir)
            return VFS_ERR_NOTDIR;
        c = ramfs_child_find(cur, comp, clen);
        if (!c)
            return VFS_ERR_NOENT;
        cur = c;
    }
    *out = cur;
    return VFS_OK;
}

static int ramfs_create_locked(ramfs_sb_t *sb, const char *rel, uint32_t len,
                               uint32_t is_dir, uint32_t mode, uint32_t uid,
                               uint32_t gid, ramfs_node_t **out)
{
    uint32_t plen, llen;
    const char *leaf;
    ramfs_node_t *parent;
    ramfs_node_t *n;
    int rc;

    ramfs_split(rel, len, &plen, &leaf, &llen);
    if (llen == 0 || llen >= VFS_NAME_MAX)
        return VFS_ERR_INVAL;
    rc = ramfs_lookup(sb, rel, plen, &parent);
    if (rc != VFS_OK)
        return rc;
    if (!parent->is_dir)
        return VFS_ERR_NOTDIR;
    if (ramfs_child_find(parent, leaf, llen))
        return VFS_ERR_EXIST;

    n = (ramfs_node_t *)kmalloc(sizeof(ramfs_node_t));
    if (!n)
        return VFS_ERR_NOMEM;
    kernel_memset(n, 0, (uint32_t)sizeof(*n));
    kernel_memcpy(n->name, (void *)leaf, llen);
    n->name[llen] = '\0';
    n->is_dir = is_dir;
    n->mode = (uint32_t)((is_dir ? VFS_S_IFDIR : VFS_S_IFREG) |
                         (mode & 07777u));
    n->uid = uid;
    n->gid = gid;
    n->ino = sb->next_ino++;
    n->nlink = is_dir ? 2u : 1u;
    n->atime = ramfs_now_sec();
    n->mtime = n->atime;
    n->ctime = n->atime;
    if (is_dir && parent->nlink > 0)
        parent->nlink++;
    ramfs_child_link(parent, n);
    *out = n;
    return VFS_OK;
}

static int ramfs_grow(ramfs_node_t *n, uint64_t need)
{
    uint64_t ncap = n->cap ? n->cap : RAMFS_DEF_CAP;
    uint8_t *ndata;
    if (n->data && need <= ncap)
        return VFS_OK;
    while (ncap < need)
        ncap *= 2;
    ndata = (uint8_t *)kmalloc((size_t)ncap);
    if (!ndata)
        return VFS_ERR_NOMEM;
    if (n->data && n->size)
        kernel_memcpy(ndata, n->data, (uint32_t)n->size);
    if (n->data)
        kfree(n->data);
    n->data = ndata;
    n->cap = ncap;
    return VFS_OK;
}

static void ramfs_free_tree(ramfs_node_t *n)
{
    ramfs_node_t *c = n->child;

    while (c)
    {
        ramfs_node_t *next = c->sibling;
        ramfs_free_tree(c);
        c = next;
    }
    if (n->data)
        kfree(n->data);
    kfree(n);
}

static int ramfs_mount(vfs_mount_t *m, const char *dev)
{
    ramfs_sb_t *sb;
    ramfs_node_t *root;

    (void)dev;
    sb = (ramfs_sb_t *)kmalloc(sizeof(ramfs_sb_t));
    if (!sb)
        return VFS_ERR_NOMEM;
    root = (ramfs_node_t *)kmalloc(sizeof(ramfs_node_t));
    if (!root)
    {
        kfree(sb);
        return VFS_ERR_NOMEM;
    }
    kernel_memset(sb, 0, (uint32_t)sizeof(*sb));
    kernel_memset(root, 0, (uint32_t)sizeof(*root));
    root->is_dir = 1;
    root->mode = VFS_S_IFDIR | 0755u;
    root->ino = 1;
    root->nlink = 2;
    root->atime = ramfs_now_sec();
    root->mtime = root->atime;
    root->ctime = root->atime;
    sb->next_ino = 2;
    spin_lock_init(&sb->lock);
    sb->root = root;
    m->priv = sb;
    return VFS_OK;
}

static int ramfs_unmount(vfs_mount_t *m)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;

    if (!sb)
        return VFS_OK;
    ramfs_free_tree(sb->root);
    kfree(sb);
    m->priv = NULL;
    return VFS_OK;
}

static int ramfs_open(vfs_mount_t *m, const char *rel, int flags, vfs_file_t *f)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint32_t len = kernel_strlen(rel);
    uint64_t irq;
    int want_dir = (flags & VFS_O_DIRECTORY) != 0;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, len, &n);
    if (rc == VFS_ERR_NOENT && (flags & VFS_O_CREAT) && !want_dir)
        rc = ramfs_create_locked(sb, rel, len, 0, f->create_mode,
                                 f->create_uid, f->create_gid, &n);
    if (rc == VFS_OK)
    {
        if (n->is_dir && !want_dir)
            rc = VFS_ERR_ISDIR;
        else if (!n->is_dir && want_dir)
            rc = VFS_ERR_NOTDIR;
        else if (n->is_link)
            rc = VFS_ERR_NOTSUP;
        else if (!n->is_dir && (flags & VFS_O_TRUNC) && (flags & 0x03) != VFS_O_RDONLY)
        {
            n->size = 0;
            n->mtime = ramfs_now_sec();
            n->ctime = n->mtime;
        }
    }
    if (rc == VFS_OK)
    {
        n->refs++;
        f->priv = n;
        f->is_dir = n->is_dir;
        f->size = n->size;
        f->pos = (!n->is_dir && (flags & VFS_O_APPEND)) ? n->size : 0;
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_close(vfs_file_t *f)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)f->mnt->priv;
    ramfs_node_t *n = (ramfs_node_t *)f->priv;
    uint64_t irq;

    if (!sb || !n)
        return VFS_OK;
    irq = spin_lock_irqsave(&sb->lock);
    n->refs--;
    spin_unlock_irqrestore(&sb->lock, irq);
    return VFS_OK;
}

static int64_t ramfs_read(vfs_file_t *f, void *buf, uint64_t len)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;
    ramfs_sb_t *sb = (ramfs_sb_t *)f->mnt->priv;
    uint64_t avail, irq;

    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!n || n->is_link)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    avail = n->size > f->pos ? n->size - f->pos : 0;
    if (len > avail)
        len = avail;
    if (len)
        kernel_memcpy(buf, n->data + f->pos, (uint32_t)len);
    f->pos += len;
    spin_unlock_irqrestore(&sb->lock, irq);
    return (int64_t)len;
}

static int64_t ramfs_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;
    ramfs_sb_t *sb = (ramfs_sb_t *)f->mnt->priv;
    uint64_t irq;
    int rc;

    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!n || n->is_link)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_grow(n, f->pos + len);
    if (rc != VFS_OK)
    {
        spin_unlock_irqrestore(&sb->lock, irq);
        return rc;
    }
    if (f->pos > n->size)
        kernel_memset(n->data + n->size, 0, (uint32_t)(f->pos - n->size));
    if (len)
        kernel_memcpy(n->data + f->pos, (void *)buf, (uint32_t)len);
    f->pos += len;
    if (f->pos > n->size)
        n->size = f->pos;
    n->mtime = ramfs_now_sec();
    n->ctime = n->mtime;
    f->size = n->size;
    spin_unlock_irqrestore(&sb->lock, irq);
    return (int64_t)len;
}

static int64_t ramfs_seek(vfs_file_t *f, int64_t off, int whence)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;
    int64_t base;

    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!n)
        return VFS_ERR_INVAL;
    if (whence == VFS_SEEK_SET)
        base = off;
    else if (whence == VFS_SEEK_CUR)
        base = (int64_t)f->pos + off;
    else
        base = (int64_t)n->size + off;
    if (base < 0)
        return VFS_ERR_INVAL;
    f->pos = (uint64_t)base;
    return (int64_t)f->pos;
}

static int ramfs_truncate(vfs_file_t *f, uint64_t len)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;
    ramfs_sb_t *sb = (ramfs_sb_t *)f->mnt->priv;
    uint64_t irq;
    int rc = VFS_OK;

    if (!sb || !n)
        return VFS_ERR_INVAL;
    if (f->is_dir || n->is_dir)
        return VFS_ERR_ISDIR;
    if (n->is_link)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    if (len > n->size)
    {
        rc = ramfs_grow(n, len);
        if (rc == VFS_OK)
        {
            kernel_memset(n->data + n->size, 0, (uint32_t)(len - n->size));
            n->size = len;
        }
    }
    else if (len < n->size)
    {
        n->size = len;
    }
    if (rc == VFS_OK)
    {
        n->mtime = ramfs_now_sec();
        n->ctime = n->mtime;
        f->size = n->size;
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_stat(vfs_mount_t *m, const char *rel, uint64_t *size_out, uint32_t *is_dir_out)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        if (size_out)
            *size_out = n->size;
        if (is_dir_out)
            *is_dir_out = n->is_dir;
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static void ramfs_fill_stat_info(const ramfs_node_t *n, vfs_stat_info_t *out)
{
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    out->size = n->is_dir ? 0 : n->size;
    out->blocks = n->is_dir ? 0 : (n->size + 511u) / 512u;
    out->mode = n->mode;
    out->is_dir = n->is_dir;
    out->ino = n->ino;
    out->nlink = n->nlink;
    out->uid = n->uid;
    out->gid = n->gid;
    out->atime_sec = n->atime;
    out->mtime_sec = n->mtime;
    out->ctime_sec = n->ctime;
}

static int ramfs_stat_info(vfs_mount_t *m, const char *rel,
                           vfs_stat_info_t *out)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb || !rel || !out)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
        ramfs_fill_stat_info(n, out);
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_fstat_info(vfs_file_t *f, vfs_stat_info_t *out)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;

    if (!n || !out)
        return VFS_ERR_INVAL;
    ramfs_fill_stat_info(n, out);
    return VFS_OK;
}

static int ramfs_chmod(vfs_mount_t *m, const char *rel, uint32_t mode)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        n->mode = (n->mode & VFS_S_IFMT) | (mode & 0x0fffu);
        n->ctime = ramfs_now_sec();
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_fchmod(vfs_file_t *f, uint32_t mode)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;

    if (!n)
        return VFS_ERR_INVAL;
    n->mode = (n->mode & VFS_S_IFMT) | (mode & 0x0fffu);
    n->ctime = ramfs_now_sec();
    return VFS_OK;
}

static int ramfs_chown(vfs_mount_t *m, const char *rel, uint32_t uid,
                       uint32_t gid)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        if (uid != (uint32_t)-1)
            n->uid = uid;
        if (gid != (uint32_t)-1)
            n->gid = gid;
        n->ctime = ramfs_now_sec();
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_fchown(vfs_file_t *f, uint32_t uid, uint32_t gid)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;

    if (!n)
        return VFS_ERR_INVAL;
    if (uid != (uint32_t)-1)
        n->uid = uid;
    if (gid != (uint32_t)-1)
        n->gid = gid;
    n->ctime = ramfs_now_sec();
    return VFS_OK;
}

static void ramfs_apply_times(ramfs_node_t *n, uint64_t atime,
                              uint64_t mtime)
{
    if (atime != VFS_TIME_OMIT)
        n->atime = atime;
    if (mtime != VFS_TIME_OMIT)
        n->mtime = mtime;
    n->ctime = ramfs_now_sec();
}

static int ramfs_utimens(vfs_mount_t *m, const char *rel, uint64_t atime_sec,
                         uint64_t mtime_sec)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
        ramfs_apply_times(n, atime_sec, mtime_sec);
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_futimens(vfs_file_t *f, uint64_t atime_sec,
                          uint64_t mtime_sec)
{
    ramfs_node_t *n = (ramfs_node_t *)f->priv;

    if (!n)
        return VFS_ERR_INVAL;
    ramfs_apply_times(n, atime_sec, mtime_sec);
    return VFS_OK;
}

static int ramfs_fsync(vfs_file_t *f)
{
    (void)f;
    return VFS_OK;
}

static int ramfs_sync(vfs_mount_t *m)
{
    (void)m;
    return VFS_OK;
}

static int ramfs_symlink(vfs_mount_t *m, const char *target, const char *rel)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    uint32_t len;
    uint32_t plen, llen;
    const char *leaf;
    ramfs_node_t *parent;
    ramfs_node_t *n;
    uint64_t irq;
    int rc = VFS_OK;

    if (!sb || !target || !rel || target[0] == '\0')
        return VFS_ERR_INVAL;
    len = kernel_strlen(target);
    if (len >= VFS_PATH_MAX)
        return VFS_ERR_RANGE;
    irq = spin_lock_irqsave(&sb->lock);
    ramfs_split(rel, kernel_strlen(rel), &plen, &leaf, &llen);
    if (llen == 0 || llen >= VFS_NAME_MAX)
    {
        rc = VFS_ERR_INVAL;
        goto out;
    }
    rc = ramfs_lookup(sb, rel, plen, &parent);
    if (rc != VFS_OK)
        goto out;
    if (!parent->is_dir)
    {
        rc = VFS_ERR_NOTDIR;
        goto out;
    }
    if (ramfs_child_find(parent, leaf, llen))
    {
        rc = VFS_ERR_EXIST;
        goto out;
    }
    n = (ramfs_node_t *)kmalloc(sizeof(ramfs_node_t));
    if (!n)
    {
        rc = VFS_ERR_NOMEM;
        goto out;
    }
    kernel_memset(n, 0, (uint32_t)sizeof(*n));
    n->data = (uint8_t *)kmalloc(len + 1u);
    if (!n->data)
    {
        kfree(n);
        rc = VFS_ERR_NOMEM;
        goto out;
    }
    kernel_memcpy(n->name, (void *)leaf, llen);
    n->name[llen] = '\0';
    kernel_memcpy(n->data, (void *)target, len);
    n->data[len] = '\0';
    n->size = len;
    n->cap = len + 1u;
    n->is_link = 1;
    n->mode = VFS_S_IFLNK | 0777u;
    n->ino = sb->next_ino++;
    n->nlink = 1;
    n->atime = ramfs_now_sec();
    n->mtime = n->atime;
    n->ctime = n->atime;
    ramfs_child_link(parent, n);

out:
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_readlink(vfs_mount_t *m, const char *rel, char *buf,
                          uint32_t cap)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    uint32_t nbytes;
    int rc;

    if (!sb || !rel || !buf || cap == 0)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc != VFS_OK)
    {
        spin_unlock_irqrestore(&sb->lock, irq);
        return rc;
    }
    if (!n->is_link)
    {
        spin_unlock_irqrestore(&sb->lock, irq);
        return VFS_ERR_INVAL;
    }
    nbytes = (uint32_t)n->size;
    if (nbytes > cap)
        nbytes = cap;
    kernel_memcpy(buf, n->data, nbytes);
    spin_unlock_irqrestore(&sb->lock, irq);
    return (int)nbytes;
}

static int ramfs_mkdir(vfs_mount_t *m, const char *rel, uint32_t mode,
                       uint32_t uid, uint32_t gid)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_create_locked(sb, rel, kernel_strlen(rel), 1, mode, uid, gid,
                             &n);
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_rmdir(vfs_mount_t *m, const char *rel)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        if (!n->is_dir)
            rc = VFS_ERR_NOTDIR;
        else if (n == sb->root)
            rc = VFS_ERR_BUSY;
        else if (n->child)
            rc = VFS_ERR_NOTEMPTY;
        else if (n->refs)
            rc = VFS_ERR_BUSY;
        else
        {
            ramfs_child_unlink(n);
            kfree(n);
        }
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_opendir(vfs_mount_t *m, const char *rel, vfs_dir_t *d)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        if (!n->is_dir)
        {
            rc = VFS_ERR_NOTDIR;
        }
        else
        {
            n->refs++;
            d->priv = n;
            d->pos = NULL;
        }
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_readdir(vfs_dir_t *d, vfs_dirent_t *out)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)d->mnt->priv;
    ramfs_node_t *dir = (ramfs_node_t *)d->priv;
    ramfs_node_t *prev = (ramfs_node_t *)d->pos;
    ramfs_node_t *next;
    uint64_t irq;

    if (!sb)
        return VFS_ERR_INVAL;

    irq = spin_lock_irqsave(&sb->lock);
    next = prev ? prev->sibling : dir->child;
    if (!next)
    {
        spin_unlock_irqrestore(&sb->lock, irq);
        return VFS_ERR_NOENT;
    }
    next->refs++;
    if (prev)
        prev->refs--;
    d->pos = next;
    kernel_strncpy(out->name, next->name, sizeof(out->name));
    out->is_dir = next->is_dir;
    out->size = next->size;
    spin_unlock_irqrestore(&sb->lock, irq);
    return VFS_OK;
}

static int ramfs_closedir(vfs_dir_t *d)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)d->mnt->priv;
    uint64_t irq;

    if (!sb)
        return VFS_OK;
    irq = spin_lock_irqsave(&sb->lock);
    if (d->pos)
        ((ramfs_node_t *)d->pos)->refs--;
    ((ramfs_node_t *)d->priv)->refs--;
    spin_unlock_irqrestore(&sb->lock, irq);
    return VFS_OK;
}

static int ramfs_unlink(vfs_mount_t *m, const char *rel)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, rel, kernel_strlen(rel), &n);
    if (rc == VFS_OK)
    {
        if (n->is_dir)
            rc = VFS_ERR_ISDIR;
        else if (n->refs)
            rc = VFS_ERR_BUSY;
        else
        {
            ramfs_child_unlink(n);
            if (n->data)
                kfree(n->data);
            kfree(n);
        }
    }
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

static int ramfs_rename(vfs_mount_t *m, const char *from, const char *to)
{
    ramfs_sb_t *sb = (ramfs_sb_t *)m->priv;
    ramfs_node_t *n = NULL;
    ramfs_node_t *parent = NULL;
    const char *leaf;
    uint32_t plen;
    uint32_t llen;
    uint64_t irq;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    irq = spin_lock_irqsave(&sb->lock);
    rc = ramfs_lookup(sb, from, kernel_strlen(from), &n);
    if (rc != VFS_OK)
        goto out;
    if (n == sb->root)
    {
        rc = VFS_ERR_BUSY;
        goto out;
    }
    ramfs_split(to, kernel_strlen(to), &plen, &leaf, &llen);
    if (llen == 0 || llen >= VFS_NAME_MAX)
    {
        rc = VFS_ERR_INVAL;
        goto out;
    }
    rc = ramfs_lookup(sb, to, plen, &parent);
    if (rc != VFS_OK)
        goto out;
    if (!parent->is_dir)
    {
        rc = VFS_ERR_NOTDIR;
        goto out;
    }
    if (ramfs_child_find(parent, leaf, llen))
    {
        rc = VFS_ERR_EXIST;
        goto out;
    }
    ramfs_child_unlink(n);
    kernel_memcpy(n->name, (void *)leaf, llen);
    n->name[llen] = '\0';
    ramfs_child_link(parent, n);
out:
    spin_unlock_irqrestore(&sb->lock, irq);
    return rc;
}

const fs_driver_t ramfs_driver = {
    .name = "ramfs",
    .mount = ramfs_mount,
    .unmount = ramfs_unmount,
    .open = ramfs_open,
    .close = ramfs_close,
    .read = ramfs_read,
    .write = ramfs_write,
    .seek = ramfs_seek,
    .truncate = ramfs_truncate,
    .fsync = ramfs_fsync,
    .stat = ramfs_stat,
    .stat_info = ramfs_stat_info,
    .fstat_info = ramfs_fstat_info,
    .chmod = ramfs_chmod,
    .fchmod = ramfs_fchmod,
    .chown = ramfs_chown,
    .fchown = ramfs_fchown,
    .utimens = ramfs_utimens,
    .futimens = ramfs_futimens,
    .symlink = ramfs_symlink,
    .readlink = ramfs_readlink,
    .sync = ramfs_sync,
    .mkdir = ramfs_mkdir,
    .rmdir = ramfs_rmdir,
    .unlink = ramfs_unlink,
    .rename = ramfs_rename,
    .opendir = ramfs_opendir,
    .readdir = ramfs_readdir,
    .closedir = ramfs_closedir,
};
