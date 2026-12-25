#include <kernel/fs/ext4.h>
#include <kernel/vdev.h>
#include <kernel/memory/heap.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/timer.h>

#define EXT4_MAGIC 0xef53u
#define EXT4_EH_MAGIC 0xf30au
#define EXT4_ROOT_INO 2u

#define EXT4_FT_FILETYPE 0x0002u
#define EXT4_FT_EXTENTS 0x0040u
#define EXT4_FT_64BIT 0x0080u
#define EXT4_INCOMPAT_SUPP (EXT4_FT_FILETYPE | EXT4_FT_EXTENTS | EXT4_FT_64BIT)

#define EXT4_EXTENTS_FL 0x00080000u

#define EXT4_S_IFMT 0xf000u
#define EXT4_S_IFDIR 0x4000u
#define EXT4_S_IFREG 0x8000u
#define EXT4_S_IFLNK 0xa000u

#define EXT4_FT_REG 1u
#define EXT4_FT_DIR 2u
#define EXT4_FT_LNK 7u

#define EXT4_DEV_BLK 512u

#define EXT4_EE_UNINIT 0x8000u
#define EXT4_EE_LEN_MASK 0x7fffu
#define EXT4_EE_MAX_LEN 0x7fffu
#define EXT4_EXT_MAGIC 0xf30au
#define EXT4_EXT_ROOT_MAX 4u

#define EXT4_MAX_DEPTH 5

typedef struct ext4_open_ref
{
    void *owner;
    uint32_t ino;
    struct ext4_open_ref *next;
} ext4_open_ref_t;

typedef struct ext4_sb
{
    vdev_t *dev;               /* 所属块设备 */
    ext4_open_ref_t *open_list; /* 当前已打开的文件/目录 inode */
    uint32_t bs;               /* 块大小，超块+24 派生 */
    uint32_t blk_per_fs;       /* 每文件块设备块数 */
    uint64_t total_blocks;     /* 总块数，超块+4，64 位拼+336 */
    uint32_t blocks_per_group; /* 每组块数，超块+32 */
    uint32_t inodes_per_group; /* 每组节点数，超块+40 */
    uint32_t inodes_count;     /* 总节点数，超块+0 */
    uint32_t first_data_block; /* 首数据块，超块+20 */
    uint32_t ngroups;          /* 组数 */
    uint32_t inode_size;       /* 节点大小，超块+88 */
    uint32_t desc_size;        /* 描述符大小，超块+254 */
    uint32_t is_64bit;         /* 64 位标志，超块+96 */
    uint32_t ro_compat;        /* 只读兼容特性，超块+100 */
    uint32_t gdt_start;        /* GDT 起始文件系统块 */
    uint32_t gdt_blocks;       /* GDT 占用块数 */
    uint64_t free_blocks;      /* 空闲块数，超块+12 拼+344 */
    uint32_t free_inodes;      /* 空闲节点数，超块+16 */
    uint64_t alloc_hint;       /* 块分配扫描起点 */
    uint8_t *gd;               /* 组描述符表 */
    uint8_t *sb_raw;           /* 1024 字节原始超级块 */
} ext4_sb_t;

typedef struct ext4_inode
{
    uint32_t ino;            /* 节点号 */
    uint16_t mode;           /* 类型与权限，inode+0 */
    uint16_t links;          /* 硬链接数，inode+26 */
    uint32_t uid;            /* 所有者，inode+2/+120 */
    uint32_t gid;            /* 组，inode+24/+122 */
    uint32_t atime;          /* 访问时间，inode+8 */
    uint32_t mtime;          /* 修改时间，inode+16 */
    uint32_t ctime;          /* 变更时间，inode+12 */
    uint64_t size;           /* 大小，inode+4 拼+108 */
    uint32_t flags;          /* 标志，inode+32 */
    uint32_t blocks_sectors; /* i_blocks，512 字节扇区数 */
    uint32_t is_dir;         /* 目录判断缓存 */
    uint32_t is_reg;         /* 文件判断缓存 */
    uint32_t is_lnk;         /* 符号链接判断缓存 */
    uint8_t blk[60];         /* 数据块指针，inode+40 */
} ext4_inode_t;

static uint32_t ext4_now_sec(void)
{
    return (uint32_t)(uptime_ms() / 1000ull);
}

static uint16_t ext4_rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t ext4_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ext4_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void ext4_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int ext4_read_fs_blocks(ext4_sb_t *sb, uint64_t fsblk, uint32_t count, void *buf)
{
    uint64_t lba;
    uint64_t n;

    if (count == 0 || buf == NULL)
        return VFS_ERR_INVAL;
    if (sb->dev == NULL || sb->dev->bops == NULL ||
        sb->dev->bops->read_blocks == NULL)
        return VFS_ERR_NOTSUP;
    lba = fsblk * sb->blk_per_fs;
    n = (uint64_t)count * sb->blk_per_fs;
    if (n > 0xffffffffu)
        return VFS_ERR_INVAL;
    return sb->dev->bops->read_blocks(sb->dev, lba, (uint32_t)n, buf);
}

static int ext4_write_fs_blocks(ext4_sb_t *sb, uint64_t fsblk, uint32_t count,
                                const void *buf)
{
    uint64_t lba;
    uint64_t n;

    if (count == 0 || buf == NULL)
        return VFS_ERR_INVAL;
    if (sb->dev == NULL || sb->dev->bops == NULL ||
        sb->dev->bops->write_blocks == NULL)
        return VFS_ERR_NOTSUP;
    lba = fsblk * sb->blk_per_fs;
    n = (uint64_t)count * sb->blk_per_fs;
    if (n > 0xffffffffu)
        return VFS_ERR_INVAL;
    return sb->dev->bops->write_blocks(sb->dev, lba, (uint32_t)n, buf);
}

static uint64_t ext4_itab_block(ext4_sb_t *sb, uint32_t group)
{
    const uint8_t *d = sb->gd + (uint64_t)group * sb->desc_size;
    uint64_t lo = ext4_rd32(d + 8);

    if (sb->is_64bit)
        lo |= (uint64_t)ext4_rd32(d + 40) << 32;
    return lo;
}

static int ext4_read_inode(ext4_sb_t *sb, uint32_t ino, ext4_inode_t *out)
{
    uint8_t *blk;
    uint32_t group, idx;
    uint64_t off, fsblk, inner;
    const uint8_t *p;
    uint16_t mode;
    int rc;

    if (!sb || !out || ino == 0)
        return VFS_ERR_INVAL;
    if ((uint64_t)ino > (uint64_t)sb->ngroups * sb->inodes_per_group)
        return VFS_ERR_NOENT;
    group = (ino - 1) / sb->inodes_per_group;
    idx = (ino - 1) % sb->inodes_per_group;
    off = (uint64_t)idx * sb->inode_size;
    fsblk = ext4_itab_block(sb, group) + off / sb->bs;
    inner = off % sb->bs;
    if (inner + sb->inode_size > sb->bs)
        return VFS_ERR_NOTSUP;

    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    rc = ext4_read_fs_blocks(sb, fsblk, 1, blk);
    if (rc != 0)
    {
        kfree(blk);
        return rc;
    }
    p = blk + inner;
    mode = ext4_rd16(p);
    out->ino = ino;
    out->mode = mode;
    out->links = ext4_rd16(p + 26);
    out->uid = ext4_rd16(p + 2);
    out->gid = ext4_rd16(p + 24);
    if (sb->inode_size >= 124u)
    {
        out->uid |= (uint32_t)ext4_rd16(p + 120) << 16;
        out->gid |= (uint32_t)ext4_rd16(p + 122) << 16;
    }
    out->atime = ext4_rd32(p + 8);
    out->ctime = ext4_rd32(p + 12);
    out->mtime = ext4_rd32(p + 16);
    out->size = (uint64_t)ext4_rd32(p + 4) | ((uint64_t)ext4_rd32(p + 108) << 32);
    out->flags = ext4_rd32(p + 32);
    out->blocks_sectors = ext4_rd32(p + 28);
    out->is_dir = (mode & EXT4_S_IFMT) == EXT4_S_IFDIR;
    out->is_reg = (mode & EXT4_S_IFMT) == EXT4_S_IFREG;
    out->is_lnk = (mode & EXT4_S_IFMT) == EXT4_S_IFLNK;
    kernel_memcpy(out->blk, (void *)(p + 40), 60);
    kfree(blk);
    return VFS_OK;
}

static int ext4_map_walk(const uint8_t *node, uint32_t node_len, uint32_t lb,
                         uint64_t *phys_out, int *uninit_out,
                         ext4_sb_t *sb, uint8_t *scratch, int depth_left)
{
    uint16_t magic, entries, max, depth;
    uint16_t i;

    if (node_len < 12)
        return VFS_ERR_INVAL;
    magic = ext4_rd16(node);
    entries = ext4_rd16(node + 2);
    max = ext4_rd16(node + 4);
    depth = ext4_rd16(node + 6);
    if (magic != EXT4_EH_MAGIC)
        return VFS_ERR_INVAL;
    if (entries > max || (uint32_t)max * 12 + 12 > node_len)
        return VFS_ERR_INVAL;

    if (depth == 0)
    {
        const uint8_t *e = node + 12;

        for (i = 0; i < entries; i++, e += 12)
        {
            uint32_t b = ext4_rd32(e);
            uint16_t len = ext4_rd16(e + 4);
            uint32_t span = len & EXT4_EE_LEN_MASK;
            uint64_t start = (uint64_t)ext4_rd32(e + 8) |
                             ((uint64_t)ext4_rd16(e + 6) << 32);

            if (span == 0)
                continue;
            if (lb >= b && lb < b + span)
            {
                *phys_out = start + (lb - b);
                *uninit_out = (len & EXT4_EE_UNINIT) != 0;
                return VFS_OK;
            }
        }
        return VFS_ERR_NOENT;
    }

    if (depth_left <= 0 || depth > EXT4_MAX_DEPTH)
        return VFS_ERR_INVAL;
    {
        const uint8_t *e = node + 12;
        const uint8_t *best = NULL;
        uint64_t child;
        int rc;

        for (i = 0; i < entries; i++, e += 12)
        {
            if (ext4_rd32(e) <= lb)
                best = e;
            else
                break;
        }
        if (!best)
            return VFS_ERR_NOENT;
        child = (uint64_t)ext4_rd32(best + 4) | ((uint64_t)ext4_rd16(best + 6) << 32);
        rc = ext4_read_fs_blocks(sb, child, 1, scratch);
        if (rc != 0)
            return rc;
        return ext4_map_walk(scratch, (uint32_t)sb->bs, lb, phys_out, uninit_out,
                             sb, scratch, depth_left - 1);
    }
}

static int ext4_map(ext4_sb_t *sb, const ext4_inode_t *ino, uint32_t lb,
                    uint64_t *phys_out, int *uninit_out, uint8_t *scratch)
{
    if ((ino->flags & EXT4_EXTENTS_FL) == 0)
        return VFS_ERR_NOTSUP;
    return ext4_map_walk(ino->blk, 60, lb, phys_out, uninit_out, sb, scratch,
                         EXT4_MAX_DEPTH);
}

/* ---- 超级块与组描述符写回 ---- */

static int ext4_write_sb(ext4_sb_t *sb)
{
    if (!sb || !sb->sb_raw)
        return VFS_ERR_INVAL;
    if (sb->dev == NULL || sb->dev->bops == NULL ||
        sb->dev->bops->write_blocks == NULL)
        return VFS_ERR_NOTSUP;
    ext4_wr32(sb->sb_raw + 12, (uint32_t)sb->free_blocks);
    ext4_wr32(sb->sb_raw + 16, sb->free_inodes);
    if (sb->is_64bit)
        ext4_wr32(sb->sb_raw + 344, (uint32_t)(sb->free_blocks >> 32));
    return sb->dev->bops->write_blocks(sb->dev, 2, 2, sb->sb_raw);
}

static int ext4_flush_gd(ext4_sb_t *sb)
{
    if (!sb || !sb->gd || sb->gdt_blocks == 0)
        return VFS_ERR_INVAL;
    return ext4_write_fs_blocks(sb, sb->gdt_start, sb->gdt_blocks, sb->gd);
}

static int ext4_is_power(uint32_t n, uint32_t base)
{
    if (n == 0)
        return 0;
    while (n > 1)
    {
        if (n % base != 0)
            return 0;
        n /= base;
    }
    return 1;
}

static int ext4_group_has_super(ext4_sb_t *sb, uint32_t group)
{
    if ((sb->ro_compat & 0x0001u) == 0) /* sparse_super 关闭时每组都有备份 */
        return 1;
    if (group <= 1)
        return 1;
    return ext4_is_power(group, 3) || ext4_is_power(group, 5) ||
           ext4_is_power(group, 7);
}

/* 将主超级块与 GDT 同步到 sparse_super 备份组。 */
static int ext4_sync_backups(ext4_sb_t *sb)
{
    uint32_t g;
    int rc;

    if (!sb || !sb->sb_raw || !sb->gd)
        return VFS_ERR_INVAL;
    if (sb->dev == NULL || sb->dev->bops == NULL ||
        sb->dev->bops->write_blocks == NULL)
        return VFS_ERR_NOTSUP;
    for (g = 1; g < sb->ngroups; g++)
    {
        uint64_t sb_blk;
        uint16_t old_bg;

        if (!ext4_group_has_super(sb, g))
            continue;
        sb_blk = (uint64_t)g * sb->blocks_per_group + sb->first_data_block;
        if (sb_blk >= sb->total_blocks)
            continue;
        old_bg = ext4_rd16(sb->sb_raw + 90);
        ext4_wr16(sb->sb_raw + 90, (uint16_t)g);
        rc = sb->dev->bops->write_blocks(sb->dev,
                                         sb_blk * sb->blk_per_fs, 2,
                                         sb->sb_raw);
        ext4_wr16(sb->sb_raw + 90, old_bg);
        if (rc != 0)
            return rc;
        rc = ext4_write_fs_blocks(sb, sb_blk + 1, sb->gdt_blocks, sb->gd);
        if (rc != 0)
            return rc;
    }
    return VFS_OK;
}

static int ext4_owner_add(ext4_sb_t *sb, void *owner, uint32_t ino)
{
    ext4_open_ref_t *r = (ext4_open_ref_t *)kmalloc(sizeof(*r));

    if (!r)
        return VFS_ERR_NOMEM;
    r->owner = owner;
    r->ino = ino;
    r->next = sb->open_list;
    sb->open_list = r;
    return VFS_OK;
}

static void ext4_owner_del(ext4_sb_t *sb, void *owner)
{
    ext4_open_ref_t **pp = &sb->open_list;

    while (*pp != NULL)
    {
        if ((*pp)->owner == owner)
        {
            ext4_open_ref_t *victim = *pp;

            *pp = victim->next;
            kfree(victim);
            return;
        }
        pp = &(*pp)->next;
    }
}

static int ext4_ino_is_open(ext4_sb_t *sb, uint32_t ino)
{
    ext4_open_ref_t *r;

    for (r = sb->open_list; r != NULL; r = r->next)
    {
        if (r->ino == ino)
            return 1;
    }
    return 0;
}

static void ext4_owner_free_all(ext4_sb_t *sb)
{
    ext4_open_ref_t *r = sb->open_list;

    while (r != NULL)
    {
        ext4_open_ref_t *next = r->next;

        kfree(r);
        r = next;
    }
    sb->open_list = NULL;
}

static uint8_t *ext4_gd_at(ext4_sb_t *sb, uint32_t group)
{
    return sb->gd + (uint64_t)group * sb->desc_size;
}

static uint64_t ext4_gd_block_bitmap(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint64_t lo = ext4_rd32(d + 0);

    if (sb->is_64bit && sb->desc_size >= 64)
        lo |= (uint64_t)ext4_rd32(d + 32) << 32;
    return lo;
}

static uint64_t ext4_gd_inode_bitmap(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint64_t lo = ext4_rd32(d + 4);

    if (sb->is_64bit && sb->desc_size >= 64)
        lo |= (uint64_t)ext4_rd32(d + 36) << 32;
    return lo;
}

static uint64_t ext4_gd_inode_table(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint64_t lo = ext4_rd32(d + 8);

    if (sb->is_64bit && sb->desc_size >= 64)
        lo |= (uint64_t)ext4_rd32(d + 40) << 32;
    return lo;
}

static uint32_t ext4_gd_free_blocks(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint32_t v = ext4_rd16(d + 12);

    if (sb->is_64bit && sb->desc_size >= 64)
        v |= (uint32_t)ext4_rd16(d + 44) << 16;
    return v;
}

static void ext4_gd_set_free_blocks(ext4_sb_t *sb, uint32_t group, uint32_t v)
{
    uint8_t *d = ext4_gd_at(sb, group);

    ext4_wr16(d + 12, (uint16_t)v);
    if (sb->is_64bit && sb->desc_size >= 64)
        ext4_wr16(d + 44, (uint16_t)(v >> 16));
}

static uint32_t ext4_gd_free_inodes(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint32_t v = ext4_rd16(d + 14);

    if (sb->is_64bit && sb->desc_size >= 64)
        v |= (uint32_t)ext4_rd16(d + 46) << 16;
    return v;
}

static void ext4_gd_set_free_inodes(ext4_sb_t *sb, uint32_t group, uint32_t v)
{
    uint8_t *d = ext4_gd_at(sb, group);

    ext4_wr16(d + 14, (uint16_t)v);
    if (sb->is_64bit && sb->desc_size >= 64)
        ext4_wr16(d + 46, (uint16_t)(v >> 16));
}

static uint32_t ext4_gd_used_dirs(ext4_sb_t *sb, uint32_t group)
{
    uint8_t *d = ext4_gd_at(sb, group);
    uint32_t v = ext4_rd16(d + 16);

    if (sb->is_64bit && sb->desc_size >= 64)
        v |= (uint32_t)ext4_rd16(d + 48) << 16;
    return v;
}

static void ext4_gd_set_used_dirs(ext4_sb_t *sb, uint32_t group, uint32_t v)
{
    uint8_t *d = ext4_gd_at(sb, group);

    ext4_wr16(d + 16, (uint16_t)v);
    if (sb->is_64bit && sb->desc_size >= 64)
        ext4_wr16(d + 48, (uint16_t)(v >> 16));
}

/* ---- 节点表读写与节点分配 ---- */

static int ext4_inode_location(ext4_sb_t *sb, uint32_t ino,
                               uint64_t *fsblk_out, uint32_t *inner_out)
{
    uint32_t group;
    uint32_t idx;
    uint64_t off;

    if (!sb || ino == 0)
        return VFS_ERR_INVAL;
    if ((uint64_t)ino > (uint64_t)sb->ngroups * sb->inodes_per_group)
        return VFS_ERR_NOENT;
    group = (ino - 1) / sb->inodes_per_group;
    idx = (ino - 1) % sb->inodes_per_group;
    off = (uint64_t)idx * sb->inode_size;
    *fsblk_out = ext4_gd_inode_table(sb, group) + off / sb->bs;
    *inner_out = (uint32_t)(off % sb->bs);
    if ((uint64_t)*inner_out + sb->inode_size > sb->bs)
        return VFS_ERR_NOTSUP;
    return VFS_OK;
}

static int ext4_write_inode(ext4_sb_t *sb, const ext4_inode_t *ip)
{
    uint8_t *blk;
    uint64_t fsblk = 0;
    uint32_t inner = 0;
    uint8_t *p;
    int rc;

    if (!sb || !ip || ip->ino == 0)
        return VFS_ERR_INVAL;
    rc = ext4_inode_location(sb, ip->ino, &fsblk, &inner);
    if (rc != VFS_OK)
        return rc;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    rc = ext4_read_fs_blocks(sb, fsblk, 1, blk);
    if (rc == 0)
    {
        p = blk + inner;
        ext4_wr16(p + 0, ip->mode);
        ext4_wr16(p + 2, (uint16_t)ip->uid);
        ext4_wr32(p + 4, (uint32_t)ip->size);
        ext4_wr32(p + 8, ip->atime);
        ext4_wr32(p + 12, ip->ctime);
        ext4_wr32(p + 16, ip->mtime);
        ext4_wr16(p + 24, (uint16_t)ip->gid);
        ext4_wr16(p + 26, ip->links);
        ext4_wr32(p + 28, ip->blocks_sectors);
        ext4_wr32(p + 32, ip->flags);
        kernel_memcpy(p + 40, (void *)ip->blk, 60);
        ext4_wr32(p + 108, (uint32_t)(ip->size >> 32));
        if (sb->inode_size >= 124u)
        {
            ext4_wr16(p + 120, (uint16_t)(ip->uid >> 16));
            ext4_wr16(p + 122, (uint16_t)(ip->gid >> 16));
        }
        rc = ext4_write_fs_blocks(sb, fsblk, 1, blk);
    }
    kfree(blk);
    return rc;
}

static int ext4_zero_inode_slot(ext4_sb_t *sb, uint32_t ino)
{
    uint8_t *blk;
    uint64_t fsblk = 0;
    uint32_t inner = 0;
    int rc;

    rc = ext4_inode_location(sb, ino, &fsblk, &inner);
    if (rc != VFS_OK)
        return rc;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    rc = ext4_read_fs_blocks(sb, fsblk, 1, blk);
    if (rc == 0)
    {
        kernel_memset(blk + inner, 0, sb->inode_size);
        rc = ext4_write_fs_blocks(sb, fsblk, 1, blk);
    }
    kfree(blk);
    return rc;
}

static int ext4_bm_test(const uint8_t *bm, uint32_t bit)
{
    return (bm[bit >> 3] & (uint8_t)(1u << (bit & 7u))) != 0;
}

static void ext4_bm_set(uint8_t *bm, uint32_t bit, int set)
{
    uint8_t mask = (uint8_t)(1u << (bit & 7u));

    if (set)
        bm[bit >> 3] |= mask;
    else
        bm[bit >> 3] &= (uint8_t)~mask;
}

static void ext4_init_extent_root(ext4_inode_t *ip)
{
    kernel_memset(ip->blk, 0, sizeof(ip->blk));
    ext4_wr16(ip->blk + 0, EXT4_EXT_MAGIC);
    ext4_wr16(ip->blk + 2, 0);
    ext4_wr16(ip->blk + 4, EXT4_EXT_ROOT_MAX);
    ext4_wr16(ip->blk + 6, 0);
    ext4_wr32(ip->blk + 8, 0);
    ip->flags = EXT4_EXTENTS_FL;
}

static int ext4_alloc_inode(ext4_sb_t *sb, uint16_t mode, int is_dir,
                            ext4_inode_t *ip)
{
    uint8_t *blk;
    uint32_t g;
    int rc = VFS_ERR_NOSPC;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;

    for (g = 0; g < sb->ngroups; g++)
    {
        uint64_t iblock;
        uint32_t total_group;
        uint32_t bit;
        uint32_t old_free;

        if (ext4_gd_free_inodes(sb, g) == 0)
            continue;
        if ((uint64_t)g * sb->inodes_per_group >= sb->inodes_count)
            break;
        total_group = sb->inodes_count - g * sb->inodes_per_group;
        if (total_group > sb->inodes_per_group)
            total_group = sb->inodes_per_group;
        iblock = ext4_gd_inode_bitmap(sb, g);
        rc = ext4_read_fs_blocks(sb, iblock, 1, blk);
        if (rc != 0)
            break;
        for (bit = 0; bit < total_group; bit++)
        {
            if (ext4_bm_test(blk, bit))
                continue;
            ext4_bm_set(blk, bit, 1);
            rc = ext4_write_fs_blocks(sb, iblock, 1, blk);
            if (rc != 0)
                goto out;
            old_free = ext4_gd_free_inodes(sb, g);
            if (old_free > 0)
                ext4_gd_set_free_inodes(sb, g, old_free - 1);
            if (is_dir)
                ext4_gd_set_used_dirs(sb, g,
                                      ext4_gd_used_dirs(sb, g) + 1);
            rc = ext4_flush_gd(sb);
            if (rc != 0)
                goto out;
            if (sb->free_inodes > 0)
                sb->free_inodes--;
            rc = ext4_write_sb(sb);
            if (rc != 0)
                goto out;

            ip->ino = g * sb->inodes_per_group + bit + 1;
            ip->mode = mode;
            ip->links = 0;
            ip->uid = 0;
            ip->gid = 0;
            ip->atime = ext4_now_sec();
            ip->mtime = ip->atime;
            ip->ctime = ip->atime;
            ip->size = 0;
            ip->blocks_sectors = 0;
            ip->is_dir = (uint32_t)is_dir;
            ip->is_reg = (mode & EXT4_S_IFMT) == EXT4_S_IFREG;
            ip->is_lnk = (mode & EXT4_S_IFMT) == EXT4_S_IFLNK;
            ext4_init_extent_root(ip);
            rc = ext4_zero_inode_slot(sb, ip->ino);
            kfree(blk);
            return rc;
        }
    }
    rc = VFS_ERR_NOSPC;

out:
    kfree(blk);
    return rc;
}

static int ext4_free_inode(ext4_sb_t *sb, uint32_t ino, int is_dir)
{
    uint8_t *blk;
    uint64_t iblock;
    uint32_t group;
    uint32_t idx;
    uint32_t old_free;
    int rc;

    if (!sb || ino == 0)
        return VFS_ERR_INVAL;
    group = (ino - 1) / sb->inodes_per_group;
    idx = (ino - 1) % sb->inodes_per_group;
    if (group >= sb->ngroups)
        return VFS_ERR_INVAL;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    iblock = ext4_gd_inode_bitmap(sb, group);
    rc = ext4_read_fs_blocks(sb, iblock, 1, blk);
    if (rc == 0)
    {
        ext4_bm_set(blk, idx, 0);
        rc = ext4_write_fs_blocks(sb, iblock, 1, blk);
    }
    kfree(blk);
    if (rc != 0)
        return rc;

    old_free = ext4_gd_free_inodes(sb, group);
    ext4_gd_set_free_inodes(sb, group, old_free + 1);
    if (is_dir && ext4_gd_used_dirs(sb, group) > 0)
        ext4_gd_set_used_dirs(sb, group,
                              ext4_gd_used_dirs(sb, group) - 1);
    rc = ext4_flush_gd(sb);
    if (rc != 0)
        return rc;
    sb->free_inodes++;
    rc = ext4_write_sb(sb);
    if (rc != 0)
        return rc;
    return ext4_zero_inode_slot(sb, ino);
}

/* ---- 块位图分配与释放 ---- */

static void ext4_bitmap_longest_run(const uint8_t *blk, uint32_t valid,
                                    uint32_t *out_b, uint32_t *out_len)
{
    uint32_t b = 0;
    uint32_t best_b = 0;
    uint32_t best_len = 0;

    while (b < valid)
    {
        uint32_t run = 0;

        while (b + run < valid && run < EXT4_EE_MAX_LEN &&
               !ext4_bm_test(blk, b + run))
            run++;
        if (run > best_len)
        {
            best_len = run;
            best_b = b;
        }
        if (run == 0)
            b++;
        else
            b += run;
        if (best_len >= EXT4_EE_MAX_LEN)
            break;
    }
    *out_b = best_b;
    *out_len = best_len;
}

static int ext4_alloc_blocks(ext4_sb_t *sb, uint32_t want, uint64_t *start_out,
                             uint32_t *count_out)
{
    const uint32_t prefer_run = 16384; /* 优先使用 >=64MiB 的连续空闲区，避免碎片化文件产生过多 extent */
    uint8_t *blk;
    uint8_t *best_blk;
    uint32_t first;
    uint64_t total;
    uint64_t hint;
    uint32_t start_group;
    uint32_t k;
    uint32_t best_group = 0;
    uint32_t best_b = 0;
    uint32_t best_len = 0;
    int have_best_blk = 0;
    int rc = VFS_ERR_NOSPC;

    if (!sb || !start_out || !count_out || want == 0)
        return VFS_ERR_INVAL;
    if (want > EXT4_EE_MAX_LEN)
        want = EXT4_EE_MAX_LEN;
    blk = (uint8_t *)kmalloc(sb->bs);
    best_blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk || !best_blk)
    {
        if (blk)
            kfree(blk);
        if (best_blk)
            kfree(best_blk);
        return VFS_ERR_NOMEM;
    }
    first = sb->first_data_block;
    total = sb->total_blocks;
    hint = sb->alloc_hint;
    if (hint < first || hint >= total)
        hint = first;
    start_group = (uint32_t)((hint - first) / sb->blocks_per_group);
    if (start_group >= sb->ngroups)
        start_group = 0;

    for (k = 0; k < sb->ngroups; k++)
    {
        uint32_t g = (start_group + k) % sb->ngroups;
        uint64_t gfirst = (uint64_t)g * sb->blocks_per_group + first;
        uint32_t valid;
        uint32_t start_bit = 0;
        uint64_t bmap;
        uint32_t bb = 0;
        uint32_t bl = 0;

        if (gfirst >= total)
            continue;
        valid = (uint32_t)(total - gfirst);
        if (valid > sb->blocks_per_group)
            valid = sb->blocks_per_group;
        if (ext4_gd_free_blocks(sb, g) == 0)
            continue;
        if (k == 0)
        {
            uint64_t rel = hint - gfirst;

            if (rel < valid)
                start_bit = (uint32_t)rel;
        }
        bmap = ext4_gd_block_bitmap(sb, g);
        rc = ext4_read_fs_blocks(sb, bmap, 1, blk);
        if (rc != 0)
            break;

        /* 当前分配提示位置若能延续足够长的空闲区，直接从这里分配，保持与前一个 extent 连续 */
        if (k == 0 && start_bit < valid)
        {
            uint32_t run = 0;

            while (start_bit + run < valid && run < want &&
                   !ext4_bm_test(blk, start_bit + run))
                run++;
            if (run == want)
            {
                uint32_t probe = run;

                while (start_bit + probe < valid &&
                       probe < EXT4_EE_MAX_LEN &&
                       !ext4_bm_test(blk, start_bit + probe))
                    probe++;
                if (probe >= prefer_run)
                {
                    best_group = g;
                    best_b = start_bit;
                    best_len = probe;
                    have_best_blk = 0;
                    break;
                }
            }
        }

        ext4_bitmap_longest_run(blk, valid, &bb, &bl);
        if (bl > best_len)
        {
            best_len = bl;
            best_b = bb;
            best_group = g;
            kernel_memcpy(best_blk, blk, sb->bs);
            have_best_blk = 1;
        }
        if (best_len >= prefer_run)
            break;
    }

    if (best_len < want)
    {
        /* 没有满足本次请求长度的连续区，取能找到的最长连续区 */
        if (best_len == 0)
            goto out;
    }
    else
    {
        best_len = want;
    }

    {
        uint64_t gfirst = (uint64_t)best_group * sb->blocks_per_group + first;
        uint32_t valid = (uint32_t)(total - gfirst);
        uint64_t bmap;
        uint32_t old_free;
        int i;

        if (valid > sb->blocks_per_group)
            valid = sb->blocks_per_group;
        bmap = ext4_gd_block_bitmap(sb, best_group);
        if (!(have_best_blk && best_b + best_len <= sb->blocks_per_group))
        {
            rc = ext4_read_fs_blocks(sb, bmap, 1, blk);
            if (rc != 0)
                goto out;
        }
        else
        {
            kernel_memcpy(blk, best_blk, sb->bs);
        }
        for (i = 0; i < (int)best_len; i++)
            ext4_bm_set(blk, best_b + (uint32_t)i, 1);
        rc = ext4_write_fs_blocks(sb, bmap, 1, blk);
        if (rc != 0)
            goto out;
        old_free = ext4_gd_free_blocks(sb, best_group);
        ext4_gd_set_free_blocks(sb, best_group,
                                old_free >= best_len ? old_free - best_len : 0);
        rc = ext4_flush_gd(sb);
        if (rc != 0)
            goto out;
        if (sb->free_blocks >= best_len)
            sb->free_blocks -= best_len;
        else
            sb->free_blocks = 0;
        rc = ext4_write_sb(sb);
        if (rc != 0)
            goto out;
        *start_out = gfirst + best_b;
        *count_out = best_len;
        sb->alloc_hint = *start_out + best_len;
        if (sb->alloc_hint >= total || sb->alloc_hint < first)
            sb->alloc_hint = first;
        kfree(blk);
        kfree(best_blk);
        return VFS_OK;
    }

out:
    kfree(blk);
    kfree(best_blk);
    return rc;
}
static int ext4_free_blocks(ext4_sb_t *sb, uint64_t start, uint32_t count)
{
    uint8_t *blk;
    uint64_t first;
    uint64_t total;
    uint64_t cur;
    uint32_t rem;
    uint32_t freed = 0;
    int rc = VFS_OK;
    int gd_dirty = 0;

    if (!sb || count == 0)
        return VFS_OK;
    first = sb->first_data_block;
    total = sb->total_blocks;
    if (start < first || start >= total)
        return VFS_ERR_RANGE;
    if ((uint64_t)count > total - start)
        count = (uint32_t)(total - start);
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    cur = start;
    rem = count;

    while (rem > 0 && rc == VFS_OK)
    {
        uint32_t g = (uint32_t)((cur - first) / sb->blocks_per_group);
        uint32_t bit = (uint32_t)((cur - first) % sb->blocks_per_group);
        uint32_t run = sb->blocks_per_group - bit;
        uint32_t i;
        uint32_t group_freed = 0;
        uint64_t bmap;

        if (run > rem)
            run = rem;
        if ((uint64_t)run > total - cur)
            run = (uint32_t)(total - cur);
        bmap = ext4_gd_block_bitmap(sb, g);
        rc = ext4_read_fs_blocks(sb, bmap, 1, blk);
        if (rc != 0)
            break;
        for (i = 0; i < run; i++)
        {
            if (ext4_bm_test(blk, bit + i))
            {
                ext4_bm_set(blk, bit + i, 0);
                group_freed++;
            }
        }
        if (group_freed > 0)
        {
            rc = ext4_write_fs_blocks(sb, bmap, 1, blk);
            if (rc != 0)
                break;
            ext4_gd_set_free_blocks(sb, g,
                                    ext4_gd_free_blocks(sb, g) + group_freed);
            freed += group_freed;
            gd_dirty = 1;
        }
        cur += run;
        rem -= run;
    }
    kfree(blk);
    if (rc != 0)
        return rc;
    if (gd_dirty)
    {
        rc = ext4_flush_gd(sb);
        if (rc != 0)
            return rc;
    }
    if (freed > 0)
    {
        sb->free_blocks += freed;
        rc = ext4_write_sb(sb);
        if (rc != 0)
            return rc;
        if (sb->alloc_hint == 0 || start < sb->alloc_hint)
            sb->alloc_hint = start;
    }
    return VFS_OK;
}

/* ---- 深度 0 extent 树操作 ---- */

static int ext4_ext_root_check(const ext4_inode_t *ip, uint16_t *entries,
                               uint16_t *max, uint16_t *depth)
{
    uint16_t magic;

    if ((ip->flags & EXT4_EXTENTS_FL) == 0)
        return VFS_ERR_NOTSUP;
    magic = ext4_rd16(ip->blk + 0);
    if (magic != EXT4_EXT_MAGIC)
        return VFS_ERR_INVAL;
    *entries = ext4_rd16(ip->blk + 2);
    *max = ext4_rd16(ip->blk + 4);
    *depth = ext4_rd16(ip->blk + 6);
    if (*max > EXT4_EXT_ROOT_MAX || *entries > *max)
        return VFS_ERR_INVAL;
    if (*depth != 0)
        return VFS_ERR_NOTSUP;
    return VFS_OK;
}

static void ext4_ee_get(const uint8_t *e, uint32_t *lb, uint16_t *len,
                        uint64_t *phys)
{
    *lb = ext4_rd32(e + 0);
    *len = ext4_rd16(e + 4);
    *phys = (uint64_t)ext4_rd32(e + 8) |
            ((uint64_t)ext4_rd16(e + 6) << 32);
}

static void ext4_ee_set(uint8_t *e, uint32_t lb, uint16_t len, uint64_t phys)
{
    ext4_wr32(e + 0, lb);
    ext4_wr16(e + 4, len);
    ext4_wr16(e + 6, (uint16_t)(phys >> 32));
    ext4_wr32(e + 8, (uint32_t)phys);
}

static int ext4_map_extent_idx(const ext4_inode_t *ip, uint32_t lb,
                               uint64_t *phys_out, int *uninit_out,
                               uint32_t *idx_out)
{
    uint16_t entries, max, depth;
    uint16_t i;
    int rc = ext4_ext_root_check(ip, &entries, &max, &depth);

    (void)max;
    (void)depth;
    if (rc != VFS_OK)
        return rc;
    for (i = 0; i < entries; i++)
    {
        const uint8_t *e = ip->blk + 12 + (uint32_t)i * 12u;
        uint32_t b;
        uint16_t len;
        uint64_t phys;
        uint32_t span;

        ext4_ee_get(e, &b, &len, &phys);
        span = len & EXT4_EE_LEN_MASK;
        if (span == 0)
            continue;
        if (lb >= b && lb < b + span)
        {
            if (phys_out)
                *phys_out = phys + (lb - b);
            if (uninit_out)
                *uninit_out = (len & EXT4_EE_UNINIT) != 0;
            if (idx_out)
                *idx_out = i;
            return VFS_OK;
        }
    }
    return VFS_ERR_NOENT;
}

static int ext4_add_extent(ext4_sb_t *sb, ext4_inode_t *ip, uint32_t lb,
                           uint64_t phys, uint32_t count)
{
    uint16_t entries, max, depth;
    uint16_t pos;
    uint16_t i;
    int rc = ext4_ext_root_check(ip, &entries, &max, &depth);

    (void)depth;
    if (rc != VFS_OK)
        return rc;
    if (count == 0 || count > EXT4_EE_LEN_MASK)
        return VFS_ERR_INVAL;

    pos = entries;
    for (i = 0; i < entries; i++)
    {
        uint8_t *e = ip->blk + 12 + (uint32_t)i * 12u;
        uint32_t b;
        uint16_t len;
        uint64_t p;
        uint32_t span;

        ext4_ee_get(e, &b, &len, &p);
        span = len & EXT4_EE_LEN_MASK;
        if (lb >= b && lb < b + span)
            return VFS_ERR_EXIST; /* 逻辑块已映射 */
        if (b > lb)
        {
            pos = i;
            break;
        }
    }

    if (pos > 0)
    {
        uint8_t *prev = ip->blk + 12 + (uint32_t)(pos - 1) * 12u;
        uint32_t pb;
        uint16_t plen;
        uint64_t pp;
        uint32_t pspan;

        ext4_ee_get(prev, &pb, &plen, &pp);
        pspan = plen & EXT4_EE_LEN_MASK;
        if ((plen & EXT4_EE_UNINIT) == 0 &&
            pb + pspan == lb && pp + pspan == phys &&
            pspan + count <= EXT4_EE_MAX_LEN)
        {
            ext4_ee_set(prev, pb, (uint16_t)(pspan + count), pp);
            ip->blocks_sectors += count * (sb->bs / EXT4_DEV_BLK);
            return VFS_OK;
        }
    }
    if (pos < entries)
    {
        uint8_t *next = ip->blk + 12 + (uint32_t)pos * 12u;
        uint32_t nb;
        uint16_t nlen;
        uint64_t np;
        uint32_t nspan;

        ext4_ee_get(next, &nb, &nlen, &np);
        nspan = nlen & EXT4_EE_LEN_MASK;
        if ((nlen & EXT4_EE_UNINIT) == 0 &&
            lb + count == nb && phys + count == np &&
            nspan + count <= EXT4_EE_MAX_LEN)
        {
            ext4_ee_set(next, lb, (uint16_t)(nspan + count), phys);
            ip->blocks_sectors += count * (sb->bs / EXT4_DEV_BLK);
            return VFS_OK;
        }
    }
    if (entries >= max)
        return VFS_ERR_NOSPC;
    for (i = entries; i > pos; i--)
    {
        kernel_memcpy(ip->blk + 12 + (uint32_t)i * 12u,
                      ip->blk + 12 + (uint32_t)(i - 1) * 12u, 12);
    }
    ext4_ee_set(ip->blk + 12 + (uint32_t)pos * 12u, lb,
                (uint16_t)count, phys);
    ext4_wr16(ip->blk + 2, (uint16_t)(entries + 1));
    ip->blocks_sectors += count * (sb->bs / EXT4_DEV_BLK);
    return VFS_OK;
}

static int ext4_materialize_extent(ext4_sb_t *sb, ext4_inode_t *ip,
                                   uint32_t idx)
{
    uint8_t *e = ip->blk + 12 + idx * 12u;
    uint32_t b;
    uint16_t len;
    uint64_t phys;
    uint32_t span;
    uint32_t i;
    uint8_t *zero;
    int rc = VFS_OK;

    ext4_ee_get(e, &b, &len, &phys);
    if ((len & EXT4_EE_UNINIT) == 0)
        return VFS_OK;
    span = len & EXT4_EE_LEN_MASK;
    zero = (uint8_t *)kmalloc(sb->bs);
    if (!zero)
        return VFS_ERR_NOMEM;
    kernel_memset(zero, 0, sb->bs);
    for (i = 0; i < span; i++)
    {
        rc = ext4_write_fs_blocks(sb, phys + i, 1, zero);
        if (rc != 0)
            break;
    }
    kfree(zero);
    if (rc != 0)
        return rc;
    ext4_ee_set(e, b, (uint16_t)span, phys);
    return VFS_OK;
}

static int ext4_ext_remove_lb(ext4_inode_t *ip, uint32_t lb)
{
    uint16_t entries, max, depth;
    uint16_t i;
    int rc = ext4_ext_root_check(ip, &entries, &max, &depth);

    (void)max;
    (void)depth;
    if (rc != VFS_OK)
        return rc;
    for (i = 0; i < entries; i++)
    {
        uint8_t *e = ip->blk + 12 + (uint32_t)i * 12u;
        uint32_t b;
        uint16_t len;
        uint64_t phys;
        uint32_t span;

        ext4_ee_get(e, &b, &len, &phys);
        span = len & EXT4_EE_LEN_MASK;
        if (span == 0 || lb < b || lb >= b + span)
            continue;
        if (span == 1)
        {
            uint16_t j;

            for (j = i; j + 1 < entries; j++)
            {
                kernel_memcpy(ip->blk + 12 + (uint32_t)j * 12u,
                              ip->blk + 12 + (uint32_t)(j + 1) * 12u, 12);
            }
            ext4_wr16(ip->blk + 2, (uint16_t)(entries - 1));
            return VFS_OK;
        }
        if (lb == b + span - 1)
        {
            ext4_ee_set(e, b, (uint16_t)(len - 1), phys);
            return VFS_OK;
        }
        if (lb == b)
        {
            ext4_ee_set(e, b + 1, (uint16_t)(len - 1), phys + 1);
            return VFS_OK;
        }
        return VFS_ERR_NOTSUP;
    }
    return VFS_ERR_NOENT;
}

static int ext4_dir_next(ext4_sb_t *sb, const ext4_inode_t *dir, uint64_t *off,
                         uint32_t *ino_out, uint32_t *ftype_out,
                         char *name_out, uint32_t name_size)
{
    uint8_t *blk = NULL;
    int rc = VFS_OK;

    if (!dir->is_dir)
        return VFS_ERR_NOTDIR;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;

    while (*off < dir->size)
    {
        uint32_t lb = (uint32_t)(*off / sb->bs);
        uint32_t pos = (uint32_t)(*off % sb->bs);
        uint64_t phys = 0;
        int uninit = 0;

        rc = ext4_map(sb, dir, lb, &phys, &uninit, blk);
        if (rc == VFS_ERR_NOENT || rc == VFS_ERR_NOTSUP)
        {
            *off = ((uint64_t)lb + 1) * sb->bs;
            continue;
        }
        if (rc != VFS_OK)
            break;
        if (!uninit)
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                break;
        }
        else
        {
            kernel_memset(blk, 0, sb->bs);
        }

        while (pos + 8 <= sb->bs)
        {
            uint32_t ino = ext4_rd32(blk + pos);
            uint16_t rec = ext4_rd16(blk + pos + 4);
            uint8_t nlen = blk[pos + 6];
            uint8_t ftype = blk[pos + 7];
            uint32_t k;

            if (rec < 8 || pos + rec > sb->bs)
            {
                rc = VFS_ERR_INVAL;
                goto out;
            }
            *off = (uint64_t)lb * sb->bs + pos + rec;
            if (ino == 0)
            {
                pos += rec;
                continue;
            }
            if (nlen == 0 || (uint32_t)nlen + 8 > rec)
            {
                pos += rec;
                continue;
            }
            if (ino_out)
                *ino_out = ino;
            if (ftype_out)
                *ftype_out = ftype;
            if (name_out && name_size > 0)
            {
                uint32_t cn = nlen < name_size - 1 ? nlen : name_size - 1;

                for (k = 0; k < cn; k++)
                    name_out[k] = (char)blk[pos + 8 + k];
                name_out[cn] = '\0';
            }
            rc = VFS_OK;
            goto out;
        }
    }
    rc = VFS_ERR_NOENT;

out:
    kfree(blk);
    return rc;
}

static int ext4_name_eq(const char *entry, const char *comp, uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i++)
        if (entry[i] != comp[i])
            return 0;
    return entry[len] == '\0';
}

static int ext4_lookup(ext4_sb_t *sb, const char *rel, uint32_t *ino_out)
{
    uint32_t ino = EXT4_ROOT_INO;
    const char *p = rel;
    ext4_inode_t dir;
    int rc;

    if (!rel || !ino_out)
        return VFS_ERR_INVAL;
    while (*p == '/')
        p++;
    if (*p == '\0')
    {
        *ino_out = ino;
        return VFS_OK;
    }

    for (;;)
    {
        const char *comp = p;
        uint32_t len = 0;
        uint64_t off = 0;
        uint32_t found = 0;

        while (*p && *p != '/')
        {
            p++;
            len++;
        }
        if (len == 0 || len >= VFS_NAME_MAX)
            return VFS_ERR_INVAL;

        rc = ext4_read_inode(sb, ino, &dir);
        if (rc != VFS_OK)
            return rc;
        if (!dir.is_dir)
            return VFS_ERR_NOTDIR;
        if ((dir.flags & EXT4_EXTENTS_FL) == 0)
            return VFS_ERR_NOTSUP;

        for (;;)
        {
            uint32_t e_ino, e_ft;
            char e_name[VFS_NAME_MAX];

            rc = ext4_dir_next(sb, &dir, &off, &e_ino, &e_ft, e_name, sizeof(e_name));
            if (rc == VFS_ERR_NOENT)
                return VFS_ERR_NOENT;
            if (rc != VFS_OK)
                return rc;
            if (ext4_name_eq(e_name, comp, len))
            {
                ext4_inode_t t;
                uint16_t mt;

                rc = ext4_read_inode(sb, e_ino, &t);
                if (rc != VFS_OK)
                    return rc;
                mt = t.mode & EXT4_S_IFMT;
                if (mt != EXT4_S_IFREG && mt != EXT4_S_IFDIR &&
                    mt != EXT4_S_IFLNK)
                    return VFS_ERR_NOTSUP;
                found = e_ino;
                break;
            }
        }

        while (*p == '/')
            p++;
        ino = found;
        if (*p == '\0')
        {
            *ino_out = ino;
            return VFS_OK;
        }
    }
}

/* 新分配从最大连续空闲区开始，避免小文件写入被已有碎片切成多个 extent；
 * 内联 extent 根只有 4 项，顺序写大文件时连续分配可保持为单个 extent。 */
static void ext4_pick_alloc_hint(ext4_sb_t *sb)
{
    uint8_t *blk;
    uint64_t best_start = 0;
    uint32_t best_len = 0;
    uint32_t g;

    if (!sb)
        return;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
    {
        sb->alloc_hint = sb->first_data_block;
        return;
    }
    for (g = 0; g < sb->ngroups; g++)
    {
        uint64_t gfirst;
        uint32_t valid;
        uint64_t bmap;
        uint32_t b;

        gfirst = (uint64_t)g * sb->blocks_per_group + sb->first_data_block;
        if (gfirst >= sb->total_blocks)
            continue;
        valid = (uint32_t)(sb->total_blocks - gfirst);
        if (valid > sb->blocks_per_group)
            valid = sb->blocks_per_group;
        if (ext4_gd_free_blocks(sb, g) == 0)
            continue;
        bmap = ext4_gd_block_bitmap(sb, g);
        if (ext4_read_fs_blocks(sb, bmap, 1, blk) != 0)
            continue;
        b = 0;
        while (b < valid)
        {
            uint32_t run = 0;

            if (ext4_bm_test(blk, b))
            {
                b++;
                continue;
            }
            while (b + run < valid && !ext4_bm_test(blk, b + run))
                run++;
            if (run > best_len)
            {
                best_len = run;
                best_start = gfirst + b;
            }
            b += run;
        }
    }
    kfree(blk);
    if (best_len != 0)
        sb->alloc_hint = best_start;
    else
        sb->alloc_hint = sb->first_data_block;
}

static int ext4_mount(vfs_mount_t *m, const char *dev)
{
    ext4_sb_t *sb = NULL;
    uint8_t *sec = NULL;
    vdev_t *vd;
    uint32_t log_bs, incompat;
    uint64_t gdt_bytes, gdt_blocks;
    int rc;

    if (!m || !dev || dev[0] == '\0')
        return VFS_ERR_INVAL;
    vd = vdev_find(dev);
    if (!vd || vd->type != VDEV_BLOCK || !vd->bops || !vd->bops->read_blocks)
        return VFS_ERR_NODEV;
    if (vd->block_size != EXT4_DEV_BLK)
        return VFS_ERR_NOTSUP;

    sb = (ext4_sb_t *)kmalloc(sizeof(ext4_sb_t));
    sec = (uint8_t *)kmalloc(1024);
    if (!sb || !sec)
    {
        rc = VFS_ERR_NOMEM;
        goto fail;
    }
    kernel_memset(sb, 0, (uint32_t)sizeof(*sb));
    sb->dev = vd;

    rc = vd->bops->read_blocks(vd, 2, 2, sec);
    if (rc != 0)
        goto fail;
    if (ext4_rd16(sec + 56) != EXT4_MAGIC)
    {
        rc = VFS_ERR_NODEV;
        goto fail;
    }

    sb->total_blocks = ext4_rd32(sec + 4);
    log_bs = ext4_rd32(sec + 24);
    if (log_bs > 3)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    sb->bs = 1024u << log_bs;
    sb->blk_per_fs = sb->bs / EXT4_DEV_BLK;
    sb->inodes_count = ext4_rd32(sec + 0);
    sb->first_data_block = ext4_rd32(sec + 20);
    sb->blocks_per_group = ext4_rd32(sec + 32);
    sb->inodes_per_group = ext4_rd32(sec + 40);
    sb->inode_size = ext4_rd16(sec + 88);
    if (sb->blocks_per_group == 0 || sb->inodes_per_group == 0)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    if (sb->inode_size < 128 || sb->inode_size > sb->bs)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }

    sb->ro_compat = ext4_rd32(sec + 100);
    incompat = ext4_rd32(sec + 96);
    if ((incompat & ~EXT4_INCOMPAT_SUPP) != 0 || (incompat & EXT4_FT_EXTENTS) == 0)
    {
        log_failure("EXT4", "%s incompat=0x%x unsupported (need extents, no journal/meta_bg)\n",
                    dev, incompat);
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    sb->is_64bit = (incompat & EXT4_FT_64BIT) != 0;
    sb->free_blocks = ext4_rd32(sec + 12);
    sb->free_inodes = ext4_rd32(sec + 16);
    if (sb->is_64bit)
    {
        sb->total_blocks |= (uint64_t)ext4_rd32(sec + 336) << 32;
        sb->free_blocks |= (uint64_t)ext4_rd32(sec + 344) << 32;
    }
    if (sb->total_blocks == 0)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }

    sb->desc_size = sb->is_64bit ? ext4_rd16(sec + 254) : 32;
    if (sb->is_64bit && sb->desc_size < 64)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    if (sb->desc_size < 32 || sb->desc_size > sb->bs)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    sb->ngroups = (uint32_t)((sb->total_blocks + sb->blocks_per_group - 1) / sb->blocks_per_group);
    if (sb->ngroups == 0)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }

    gdt_bytes = (uint64_t)sb->ngroups * sb->desc_size;
    gdt_blocks = (gdt_bytes + sb->bs - 1) / sb->bs;
    if (gdt_blocks == 0 || gdt_blocks > 0xffffffffu)
    {
        rc = VFS_ERR_NOTSUP;
        goto fail;
    }
    sb->gdt_start = sb->bs == 1024 ? 2u : 1u;
    sb->gdt_blocks = (uint32_t)gdt_blocks;
    sb->sb_raw = (uint8_t *)kmalloc(1024);
    sb->gd = (uint8_t *)kmalloc((size_t)(gdt_blocks * sb->bs));
    if (!sb->gd || !sb->sb_raw)
    {
        rc = VFS_ERR_NOMEM;
        goto fail;
    }
    kernel_memcpy(sb->sb_raw, sec, 1024);
    rc = ext4_read_fs_blocks(sb, sb->gdt_start, sb->gdt_blocks, sb->gd);
    if (rc != 0)
        goto fail;
    ext4_pick_alloc_hint(sb);

    {
        ext4_inode_t root;

        rc = ext4_read_inode(sb, EXT4_ROOT_INO, &root);
        if (rc != VFS_OK)
            goto fail;
        if (!root.is_dir)
        {
            rc = VFS_ERR_NOTSUP;
            goto fail;
        }
    }

    {
        char label[17];
        uint32_t k;

        for (k = 0; k < 16; k++)
            label[k] = (char)sec[120 + k];
        label[16] = '\0';
        log_success("EXT4", "%s bs=%u groups=%u inodes/group=%u inode_size=%u 64bit=%u blocks=%llu label='%s'\n",
                    dev, sb->bs, sb->ngroups, sb->inodes_per_group, sb->inode_size,
                    sb->is_64bit, sb->total_blocks, label);
    }
    kfree(sec);
    m->priv = sb;
    return VFS_OK;

fail:
    if (sb)
    {
        if (sb->gd)
            kfree(sb->gd);
        if (sb->sb_raw)
            kfree(sb->sb_raw);
        kfree(sb);
    }
    if (sec)
        kfree(sec);
    return rc;
}

static int ext4_unmount(vfs_mount_t *m)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;

    if (!sb)
        return VFS_OK;
    ext4_owner_free_all(sb);
    if (sb->gd)
        kfree(sb->gd);
    if (sb->sb_raw)
        kfree(sb->sb_raw);
    kfree(sb);
    m->priv = NULL;
    return VFS_OK;
}

/* ---- 目录项与文件写路径 ---- */

typedef struct ext4_dirent_loc
{
    uint32_t ino;
    uint32_t lb;
    uint32_t pos;
    uint32_t prev_pos; /* 0xffffffff 表示块内首个项 */
    uint16_t rec_len;
    uint8_t ftype;
} ext4_dirent_loc_t;

static int ext4_name_cmp(const uint8_t *entry, const char *leaf,
                         uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i++)
    {
        if (entry[i] != (uint8_t)leaf[i])
            return 1;
    }
    return 0;
}

static int ext4_split_path(const char *rel, char *parent, uint32_t pcap,
                           char *leaf, uint32_t lcap)
{
    const char *p = rel;
    const char *slash = NULL;
    const char *q;
    uint32_t plen;
    uint32_t llen;

    while (*p == '/')
        p++;
    if (*p == '\0')
        return VFS_ERR_INVAL;
    for (q = p; *q != '\0'; q++)
    {
        if (*q == '/')
            slash = q;
    }
    if (slash == NULL)
    {
        parent[0] = '\0';
        llen = (uint32_t)kernel_strlen(p);
        if (llen == 0 || llen >= lcap || llen >= VFS_NAME_MAX)
            return VFS_ERR_INVAL;
        kernel_memcpy(leaf, p, llen + 1);
        return VFS_OK;
    }
    plen = (uint32_t)(slash - p);
    llen = (uint32_t)kernel_strlen(slash + 1);
    if (plen >= pcap || llen == 0 || llen >= lcap ||
        llen >= VFS_NAME_MAX)
        return VFS_ERR_INVAL;
    kernel_memcpy(parent, p, plen);
    parent[plen] = '\0';
    kernel_memcpy(leaf, slash + 1, llen + 1);
    return VFS_OK;
}

static int ext4_resolve_parent(ext4_sb_t *sb, const char *parent,
                               uint32_t *ino_out)
{
    if (parent[0] == '\0')
    {
        *ino_out = EXT4_ROOT_INO;
        return VFS_OK;
    }
    return ext4_lookup(sb, parent, ino_out);
}

static int ext4_dir_find(ext4_sb_t *sb, uint32_t dir_ino, const char *leaf,
                         ext4_dirent_loc_t *loc)
{
    ext4_inode_t dir;
    uint8_t *blk;
    uint32_t nlen = (uint32_t)kernel_strlen(leaf);
    uint32_t nblocks;
    uint32_t lb;
    int rc;

    if (loc == NULL)
        return VFS_ERR_INVAL;
    kernel_memset(loc, 0, (uint32_t)sizeof(*loc));
    loc->prev_pos = 0xffffffffu;
    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    if (!dir.is_dir)
        return VFS_ERR_NOTDIR;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    nblocks = (uint32_t)((dir.size + sb->bs - 1u) / sb->bs);
    for (lb = 0; lb < nblocks; lb++)
    {
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t pos = 0;
        uint32_t prev = 0xffffffffu;

        rc = ext4_map(sb, &dir, lb, &phys, &uninit, blk);
        if (rc == VFS_ERR_NOENT || rc == VFS_ERR_NOTSUP)
            continue;
        if (rc != VFS_OK)
            goto out;
        if (uninit)
            kernel_memset(blk, 0, sb->bs);
        else
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                goto out;
        }
        while (pos + 8u <= sb->bs)
        {
            uint32_t ino = ext4_rd32(blk + pos);
            uint16_t rec = ext4_rd16(blk + pos + 4);
            uint8_t nl = blk[pos + 6];
            uint8_t ft = blk[pos + 7];

            if (rec < 8u || pos + rec > sb->bs)
                break;
            if (ino != 0 && nl == nlen &&
                ext4_name_cmp(blk + pos + 8, leaf, nlen) == 0)
            {
                loc->ino = ino;
                loc->lb = lb;
                loc->pos = pos;
                loc->prev_pos = prev;
                loc->rec_len = rec;
                loc->ftype = ft;
                rc = VFS_OK;
                goto out;
            }
            prev = pos;
            pos += rec;
        }
    }
    rc = VFS_ERR_NOENT;

out:
    kfree(blk);
    return rc;
}

static int ext4_dir_add_entry(ext4_sb_t *sb, uint32_t dir_ino,
                              const char *leaf, uint32_t child_ino,
                              uint8_t ftype)
{
    ext4_inode_t dir;
    uint8_t *blk;
    uint32_t nlen = (uint32_t)kernel_strlen(leaf);
    uint32_t needed = (8u + nlen + 3u) & ~3u;
    uint32_t nblocks;
    uint32_t lb;
    int rc;

    if (nlen == 0 || nlen >= VFS_NAME_MAX)
        return VFS_ERR_INVAL;
    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    if (!dir.is_dir)
        return VFS_ERR_NOTDIR;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    nblocks = (uint32_t)((dir.size + sb->bs - 1u) / sb->bs);
    for (lb = 0; lb < nblocks; lb++)
    {
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t pos = 0;

        rc = ext4_map(sb, &dir, lb, &phys, &uninit, blk);
        if (rc == VFS_ERR_NOENT || rc == VFS_ERR_NOTSUP)
            continue;
        if (rc != VFS_OK)
            goto out;
        if (uninit)
            kernel_memset(blk, 0, sb->bs);
        else
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                goto out;
        }
        while (pos + 8u <= sb->bs)
        {
            uint32_t ino = ext4_rd32(blk + pos);
            uint16_t rec = ext4_rd16(blk + pos + 4);
            uint8_t nl = blk[pos + 6];

            if (rec < 8u || pos + rec > sb->bs)
                break;
            if (ino == 0)
            {
                if (rec >= needed)
                {
                    ext4_wr32(blk + pos, child_ino);
                    ext4_wr16(blk + pos + 4, rec);
                    blk[pos + 6] = (uint8_t)nlen;
                    blk[pos + 7] = ftype;
                    kernel_memcpy(blk + pos + 8, (void *)leaf, nlen);
                    rc = ext4_write_fs_blocks(sb, phys, 1, blk);
                    goto out;
                }
            }
            else
            {
                uint32_t actual = (8u + nl + 3u) & ~3u;

                if (actual < rec && rec - actual >= needed)
                {
                    uint32_t np = pos + actual;

                    ext4_wr16(blk + pos + 4, (uint16_t)actual);
                    ext4_wr32(blk + np, child_ino);
                    ext4_wr16(blk + np + 4, (uint16_t)(rec - actual));
                    blk[np + 6] = (uint8_t)nlen;
                    blk[np + 7] = ftype;
                    kernel_memcpy(blk + np + 8, (void *)leaf, nlen);
                    rc = ext4_write_fs_blocks(sb, phys, 1, blk);
                    goto out;
                }
            }
            pos += rec;
        }
    }

    /* 现有块无空间：分配一个新目录块 */
    {
        uint32_t new_lb = (uint32_t)(dir.size / sb->bs);
        uint64_t phys = 0;
        uint32_t got = 0;

        rc = ext4_alloc_blocks(sb, 1, &phys, &got);
        if (rc != VFS_OK)
            goto out;
        if (got != 1)
        {
            ext4_free_blocks(sb, phys, got);
            rc = VFS_ERR_NOSPC;
            goto out;
        }
        kernel_memset(blk, 0, sb->bs);
        ext4_wr32(blk + 0, child_ino);
        ext4_wr16(blk + 4, (uint16_t)sb->bs);
        blk[6] = (uint8_t)nlen;
        blk[7] = ftype;
        kernel_memcpy(blk + 8, (void *)leaf, nlen);
        rc = ext4_write_fs_blocks(sb, phys, 1, blk);
        if (rc != 0)
        {
            ext4_free_blocks(sb, phys, 1);
            goto out;
        }
        rc = ext4_add_extent(sb, &dir, new_lb, phys, 1);
        if (rc != VFS_OK)
        {
            ext4_free_blocks(sb, phys, 1);
            goto out;
        }
        dir.size += sb->bs;
        rc = ext4_write_inode(sb, &dir);
    }

out:
    kfree(blk);
    return rc;
}

/* 把目录块内的有效项紧凑排列，空闲空间并入最后一项的 rec_len。 */
static void ext4_dir_pack_block(uint8_t *blk, uint32_t bs)
{
    uint32_t rd = 0;
    uint32_t wr = 0;
    uint32_t last_live = 0xffffffffu;

    while (rd + 8u <= bs)
    {
        uint32_t ino = ext4_rd32(blk + rd);
        uint16_t rec = ext4_rd16(blk + rd + 4);
        uint8_t nl = blk[rd + 6];

        if (rec < 8u || rd + rec > bs)
            break;
        if (ino != 0 && nl != 0)
        {
            uint32_t need = 8u + nl;
            uint32_t actual = (need + 3u) & ~3u;

            if (actual <= bs - wr)
            {
                if (wr != rd)
                {
                    uint32_t k;

                    for (k = 0; k < need; k++)
                        blk[wr + k] = blk[rd + k];
                }
                ext4_wr16(blk + wr + 4, (uint16_t)actual);
                last_live = wr;
                wr += actual;
            }
        }
        rd += rec;
    }
    if (wr == 0)
    {
        kernel_memset(blk, 0, bs);
        ext4_wr32(blk + 0, 0);
        ext4_wr16(blk + 4, (uint16_t)bs);
    }
    else
    {
        ext4_wr16(blk + last_live + 4, (uint16_t)(bs - last_live));
        if (wr < bs)
            kernel_memset(blk + wr, 0, bs - wr);
    }
}

static int ext4_dir_block_is_empty(const uint8_t *blk, uint32_t bs)
{
    uint32_t pos = 0;

    while (pos + 8u <= bs)
    {
        uint32_t ino = ext4_rd32(blk + pos);
        uint16_t rec = ext4_rd16(blk + pos + 4);

        if (rec < 8u || pos + rec > bs)
            break;
        if (ino != 0)
            return 0;
        pos += rec;
    }
    return 1;
}

static int ext4_dir_trim_tail(ext4_sb_t *sb, uint32_t dir_ino)
{
    ext4_inode_t dir;
    uint8_t *blk;
    int changed = 0;
    int rc;

    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    if (!dir.is_dir || dir.size <= sb->bs)
        return VFS_OK;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    while (dir.size > sb->bs)
    {
        uint32_t lb = (uint32_t)(dir.size / sb->bs - 1u);
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t idx = 0;
        uint32_t sectors = sb->bs / EXT4_DEV_BLK;

        rc = ext4_map_extent_idx(&dir, lb, &phys, &uninit, &idx);
        if (rc != VFS_OK)
            break;
        if (!uninit)
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                break;
            if (!ext4_dir_block_is_empty(blk, sb->bs))
                break;
        }
        rc = ext4_free_blocks(sb, phys, 1);
        if (rc != VFS_OK)
            break;
        rc = ext4_ext_remove_lb(&dir, lb);
        if (rc != VFS_OK)
            break;
        dir.size -= sb->bs;
        if (dir.blocks_sectors >= sectors)
            dir.blocks_sectors -= sectors;
        else
            dir.blocks_sectors = 0;
        changed = 1;
    }
    kfree(blk);
    if (changed)
        rc = ext4_write_inode(sb, &dir);
    return rc;
}

static int ext4_dir_remove_entry(ext4_sb_t *sb, uint32_t dir_ino,
                                 const ext4_dirent_loc_t *loc)
{
    ext4_inode_t dir;
    uint8_t *blk;
    uint64_t phys = 0;
    int uninit = 0;
    int rc;

    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    rc = ext4_map(sb, &dir, loc->lb, &phys, &uninit, blk);
    if (rc != VFS_OK)
        goto out;
    if (uninit)
    {
        rc = VFS_ERR_INVAL;
        goto out;
    }
    rc = ext4_read_fs_blocks(sb, phys, 1, blk);
    if (rc != 0)
        goto out;
    ext4_wr32(blk + loc->pos, 0);
    ext4_dir_pack_block(blk, sb->bs);
    rc = ext4_write_fs_blocks(sb, phys, 1, blk);
    if (rc == 0)
        rc = ext4_dir_trim_tail(sb, dir_ino);

out:
    kfree(blk);
    return rc;
}

/* 返回 1=有非 . / .. 项，0=空，负=错误 */
static int ext4_dir_has_entries(ext4_sb_t *sb, uint32_t dir_ino)
{
    ext4_inode_t dir;
    uint8_t *blk;
    uint32_t nblocks;
    uint32_t lb;
    int rc;

    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    if (!dir.is_dir)
        return VFS_ERR_NOTDIR;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    nblocks = (uint32_t)((dir.size + sb->bs - 1u) / sb->bs);
    for (lb = 0; lb < nblocks; lb++)
    {
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t pos = 0;

        rc = ext4_map(sb, &dir, lb, &phys, &uninit, blk);
        if (rc == VFS_ERR_NOENT || rc == VFS_ERR_NOTSUP)
            continue;
        if (rc != VFS_OK)
            goto out;
        if (uninit)
            kernel_memset(blk, 0, sb->bs);
        else
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                goto out;
        }
        while (pos + 8u <= sb->bs)
        {
            uint32_t ino = ext4_rd32(blk + pos);
            uint16_t rec = ext4_rd16(blk + pos + 4);
            uint8_t nl = blk[pos + 6];

            if (rec < 8u || pos + rec > sb->bs)
                break;
            if (ino != 0 && nl != 0)
            {
                const char *nm = (const char *)(blk + pos + 8);

                if (!(nl == 1 && nm[0] == '.') &&
                    !(nl == 2 && nm[0] == '.' && nm[1] == '.'))
                {
                    rc = 1;
                    goto out;
                }
            }
            pos += rec;
        }
    }
    rc = 0;

out:
    kfree(blk);
    return rc;
}

static int ext4_truncate_inode(ext4_sb_t *sb, ext4_inode_t *ip,
                               uint64_t new_size)
{
    uint16_t entries;
    uint16_t max;
    uint16_t depth;
    uint16_t i;
    uint16_t new_count = 0;
    uint8_t root[60];
    uint32_t keep_blocks;
    uint32_t freed = 0;
    int rc;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    if (!ip->is_reg && !ip->is_dir && !ip->is_lnk)
        return VFS_ERR_NOTSUP;
    if (ip->is_lnk && (ip->flags & EXT4_EXTENTS_FL) == 0)
    {
        if (new_size != 0)
            return VFS_ERR_NOTSUP;
        ip->size = 0;
        return ext4_write_inode(sb, ip);
    }
    if (new_size == ip->size)
        return VFS_OK;
    if (new_size > ip->size)
    {
        ip->size = new_size;
        return ext4_write_inode(sb, ip);
    }
    rc = ext4_ext_root_check(ip, &entries, &max, &depth);
    (void)max;
    (void)depth;
    if (rc != VFS_OK)
        return rc;
    keep_blocks = (uint32_t)((new_size + sb->bs - 1u) / sb->bs);
    kernel_memset(root, 0, sizeof(root));
    ext4_wr16(root + 0, EXT4_EXT_MAGIC);
    ext4_wr16(root + 2, 0);
    ext4_wr16(root + 4, EXT4_EXT_ROOT_MAX);
    ext4_wr16(root + 6, 0);
    ext4_wr32(root + 8, 0);

    for (i = 0; i < entries; i++)
    {
        const uint8_t *e = ip->blk + 12 + (uint32_t)i * 12u;
        uint32_t b;
        uint16_t len;
        uint64_t phys;
        uint32_t span;

        ext4_ee_get(e, &b, &len, &phys);
        span = len & EXT4_EE_LEN_MASK;
        if (span == 0)
            continue;
        if (b >= keep_blocks)
        {
            rc = ext4_free_blocks(sb, phys, span);
            if (rc != VFS_OK)
                return rc;
            freed += span;
        }
        else if (b + span > keep_blocks)
        {
            uint32_t keep = keep_blocks - b;
            uint16_t klen = (uint16_t)(keep | (len & EXT4_EE_UNINIT));

            ext4_ee_set(root + 12 + (uint32_t)new_count * 12u, b, klen,
                        phys);
            new_count++;
            rc = ext4_free_blocks(sb, phys + keep, span - keep);
            if (rc != VFS_OK)
                return rc;
            freed += span - keep;
        }
        else
        {
            kernel_memcpy(root + 12 + (uint32_t)new_count * 12u,
                          (void *)e, 12);
            new_count++;
        }
    }
    kernel_memcpy(ip->blk, root, 60);
    ext4_wr16(ip->blk + 2, new_count);
    if (freed > 0)
    {
        uint32_t sectors = freed * (sb->bs / EXT4_DEV_BLK);

        if (ip->blocks_sectors >= sectors)
            ip->blocks_sectors -= sectors;
        else
            ip->blocks_sectors = 0;
    }
    ip->size = new_size;

    /* 截断到非块边界时清零最后一个保留块的尾部 */
    if (keep_blocks > 0 && (new_size % sb->bs) != 0)
    {
        uint32_t lb = (uint32_t)(new_size / sb->bs);
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t idx = 0;

        if (ext4_map_extent_idx(ip, lb, &phys, &uninit, &idx) == VFS_OK &&
            !uninit)
        {
            uint8_t *blk = (uint8_t *)kmalloc(sb->bs);

            if (!blk)
                return VFS_ERR_NOMEM;
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc == 0)
            {
                kernel_memset(blk + (new_size % sb->bs), 0,
                              sb->bs - (uint32_t)(new_size % sb->bs));
                rc = ext4_write_fs_blocks(sb, phys, 1, blk);
            }
            kfree(blk);
            if (rc != 0)
                return rc;
        }
    }
    return ext4_write_inode(sb, ip);
}

static int ext4_create_file(ext4_sb_t *sb, const char *rel, uint32_t mode,
                            uint32_t uid, uint32_t gid, uint32_t *ino_out)
{
    char parent_path[VFS_PATH_MAX];
    char leaf[VFS_NAME_MAX];
    uint32_t parent = 0;
    ext4_inode_t ip;
    int rc;

    rc = ext4_split_path(rel, parent_path, sizeof(parent_path), leaf,
                         sizeof(leaf));
    if (rc != VFS_OK)
        return rc;
    rc = ext4_resolve_parent(sb, parent_path, &parent);
    if (rc != VFS_OK)
        return rc;
    {
        ext4_dirent_loc_t loc;

        rc = ext4_dir_find(sb, parent, leaf, &loc);
        if (rc == VFS_OK)
            return VFS_ERR_EXIST;
        if (rc != VFS_ERR_NOENT)
            return rc;
    }
    rc = ext4_alloc_inode(sb, (uint16_t)(EXT4_S_IFREG | (mode & 0777u)),
                          0, &ip);
    if (rc != VFS_OK)
        return rc;
    ip.uid = uid;
    ip.gid = gid;
    ip.links = 1;
    rc = ext4_write_inode(sb, &ip);
    if (rc != VFS_OK)
    {
        ext4_free_inode(sb, ip.ino, 0);
        return rc;
    }
    rc = ext4_dir_add_entry(sb, parent, leaf, ip.ino, EXT4_FT_REG);
    if (rc != VFS_OK)
    {
        ext4_free_inode(sb, ip.ino, 0);
        return rc;
    }
    *ino_out = ip.ino;
    return VFS_OK;
}

static int ext4_open(vfs_mount_t *m, const char *rel, int flags, vfs_file_t *f)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t *ip;
    int want_dir;
    int write_mode;
    int dirty = 0;
    int rc;

    if (!sb || !rel || !f)
        return VFS_ERR_INVAL;
    want_dir = (flags & VFS_O_DIRECTORY) != 0;
    write_mode = (flags & 0x03) != VFS_O_RDONLY;
    if (want_dir && write_mode)
        return VFS_ERR_ISDIR;

    rc = ext4_lookup(sb, rel, &ino);
    if (rc == VFS_ERR_NOENT && (flags & VFS_O_CREAT) && !want_dir)
    {
        rc = ext4_create_file(sb, rel, f->create_mode, f->create_uid,
                              f->create_gid, &ino);
        if (rc != VFS_OK)
            return rc;
        dirty = 1;
        rc = ext4_lookup(sb, rel, &ino);
    }
    if (rc != VFS_OK)
        return rc;
    ip = (ext4_inode_t *)kmalloc(sizeof(ext4_inode_t));
    if (!ip)
        return VFS_ERR_NOMEM;
    rc = ext4_read_inode(sb, ino, ip);
    if (rc != VFS_OK)
    {
        kfree(ip);
        return rc;
    }
    if (ip->is_dir && !want_dir)
    {
        kfree(ip);
        return VFS_ERR_ISDIR;
    }
    if (!ip->is_dir && want_dir)
    {
        kfree(ip);
        return VFS_ERR_NOTDIR;
    }
    if (!ip->is_dir && !ip->is_reg)
    {
        kfree(ip);
        return VFS_ERR_NOTSUP;
    }
    if (write_mode && !ip->is_reg)
    {
        kfree(ip);
        return VFS_ERR_ISDIR;
    }
    if ((flags & VFS_O_TRUNC) && ip->is_reg)
    {
        rc = ext4_truncate_inode(sb, ip, 0);
        if (rc != VFS_OK)
        {
            kfree(ip);
            return rc;
        }
        dirty = 1;
    }
    rc = ext4_owner_add(sb, f, ip->ino);
    if (rc != VFS_OK)
    {
        kfree(ip);
        return rc;
    }
    if (dirty)
    {
        rc = ext4_sync_backups(sb);
        if (rc != VFS_OK)
        {
            ext4_owner_del(sb, f);
            kfree(ip);
            return rc;
        }
    }
    f->priv = ip;
    f->is_dir = ip->is_dir;
    f->size = ip->is_dir ? 0 : ip->size;
    f->pos = 0;
    return VFS_OK;
}

static int ext4_close(vfs_file_t *f)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;

    if (sb)
        ext4_owner_del(sb, f);
    if (f->priv)
    {
        kfree(f->priv);
        f->priv = NULL;
    }
    return VFS_OK;
}

static int64_t ext4_read(vfs_file_t *f, void *buf, uint64_t len)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;
    uint8_t *blk = NULL;
    uint8_t *p = (uint8_t *)buf;
    uint64_t done = 0;

    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!ip)
        return VFS_ERR_INVAL;
    if (len == 0)
        return 0;
    if (f->pos >= ip->size)
        return 0;
    if (len > ip->size - f->pos)
        len = ip->size - f->pos;

    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;

    while (len > 0)
    {
        uint32_t lb = (uint32_t)(f->pos / sb->bs);
        uint32_t inner = (uint32_t)(f->pos % sb->bs);
        uint32_t chunk = sb->bs - inner;
        uint64_t phys = 0;
        int uninit = 0;
        int rc;

        if ((uint64_t)chunk > len)
            chunk = (uint32_t)len;
        rc = ext4_map(sb, ip, lb, &phys, &uninit, blk);
        if (rc == VFS_ERR_NOENT || (rc == VFS_OK && uninit))
        {
            kernel_memset(p, 0, chunk);
        }
        else if (rc == VFS_OK)
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                break;
            kernel_memcpy(p, blk + inner, chunk);
        }
        else
        {
            break;
        }
        p += chunk;
        f->pos += chunk;
        done += chunk;
        len -= chunk;
    }

    kfree(blk);
    if (done)
        return (int64_t)done;
    return VFS_ERR_NOTSUP;
}

static int64_t ext4_write(vfs_file_t *f, const void *buf, uint64_t len)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;
    const uint8_t *src = (const uint8_t *)buf;
    uint8_t *blk;
    uint8_t *zero;
    uint64_t start_pos;
    uint64_t end_pos;
    uint32_t lb_start;
    uint32_t lb_end;
    uint32_t lb;
    int rc;

    if (!sb || !ip || (buf == NULL && len != 0))
        return VFS_ERR_INVAL;
    if (f->is_dir || !ip->is_reg)
        return VFS_ERR_ISDIR;
    if (len == 0)
        return 0;
    if (f->flags & VFS_O_APPEND)
        f->pos = ip->size;
    start_pos = f->pos;
    if (start_pos + len < start_pos)
        return VFS_ERR_RANGE;
    end_pos = start_pos + len;
    if (end_pos / sb->bs > 0xffffffffull)
        return VFS_ERR_RANGE;
    lb_start = (uint32_t)(start_pos / sb->bs);
    lb_end = (uint32_t)((end_pos - 1u) / sb->bs);

    blk = (uint8_t *)kmalloc(sb->bs);
    zero = (uint8_t *)kmalloc(sb->bs);
    if (!blk || !zero)
    {
        if (blk)
            kfree(blk);
        if (zero)
            kfree(zero);
        return VFS_ERR_NOMEM;
    }
    kernel_memset(zero, 0, sb->bs);

    /* 先补齐写范围内缺失的逻辑块 */
    lb = lb_start;
    while (lb <= lb_end)
    {
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t idx = 0;
        uint32_t run = 0;
        uint32_t want;
        uint64_t pstart = 0;
        uint32_t got = 0;
        uint32_t j;

        rc = ext4_map_extent_idx(ip, lb, &phys, &uninit, &idx);
        if (rc == VFS_OK)
        {
            if (uninit)
            {
                rc = ext4_materialize_extent(sb, ip, idx);
                if (rc != VFS_OK)
                    goto fail;
            }
            lb++;
            continue;
        }
        if (rc != VFS_ERR_NOENT)
            goto fail;
        while (lb + run <= lb_end)
        {
            uint64_t p2 = 0;
            int u2 = 0;
            uint32_t i2 = 0;
            int r2 = ext4_map_extent_idx(ip, lb + run, &p2, &u2, &i2);

            if (r2 == VFS_OK)
                break;
            if (r2 != VFS_ERR_NOENT)
            {
                rc = r2;
                goto fail;
            }
            run++;
        }
        if (run == 0)
        {
            lb++;
            continue;
        }
        want = run;
        if (want > EXT4_EE_MAX_LEN)
            want = EXT4_EE_MAX_LEN;
        rc = ext4_alloc_blocks(sb, want, &pstart, &got);
        if (rc != VFS_OK)
            goto fail;
        rc = ext4_add_extent(sb, ip, lb, pstart, got);
        if (rc != VFS_OK)
        {
            ext4_free_blocks(sb, pstart, got);
            goto fail;
        }
        for (j = 0; j < got; j++)
        {
            rc = ext4_write_fs_blocks(sb, pstart + j, 1, zero);
            if (rc != 0)
                goto fail;
        }
        lb += got;
    }

    for (lb = lb_start; lb <= lb_end; lb++)
    {
        uint64_t phys = 0;
        int uninit = 0;
        uint32_t idx = 0;
        uint64_t block_start = (uint64_t)lb * sb->bs;
        uint64_t from = start_pos > block_start ? start_pos : block_start;
        uint64_t to = end_pos < block_start + sb->bs
                          ? end_pos
                          : block_start + sb->bs;
        uint32_t boff = (uint32_t)(from - block_start);
        uint32_t blen = (uint32_t)(to - from);
        uint64_t src_off = from - start_pos;

        rc = ext4_map_extent_idx(ip, lb, &phys, &uninit, &idx);
        if (rc != VFS_OK)
            goto fail;
        if (boff == 0 && blen == sb->bs)
        {
            kernel_memcpy(blk, (void *)(src + src_off), sb->bs);
        }
        else
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                goto fail;
            kernel_memcpy(blk + boff, (void *)(src + src_off), blen);
        }
        rc = ext4_write_fs_blocks(sb, phys, 1, blk);
        if (rc != 0)
            goto fail;
    }

    if (end_pos > ip->size)
        ip->size = end_pos;
    ip->mtime = ext4_now_sec();
    ip->ctime = ip->mtime;
    rc = ext4_write_inode(sb, ip);
    if (rc != VFS_OK)
        goto fail;
    rc = ext4_sync_backups(sb);
    if (rc != VFS_OK)
        goto fail;
    f->pos = end_pos;
    f->size = ip->size;
    kfree(blk);
    kfree(zero);
    return (int64_t)len;

fail:
    kfree(blk);
    kfree(zero);
    return rc;
}

static int64_t ext4_seek(vfs_file_t *f, int64_t off, int whence)
{
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;
    int64_t base;

    if (f->is_dir)
        return VFS_ERR_ISDIR;
    if (!ip)
        return VFS_ERR_INVAL;
    if (whence == VFS_SEEK_SET)
        base = off;
    else if (whence == VFS_SEEK_CUR)
        base = (int64_t)f->pos + off;
    else
        base = (int64_t)ip->size + off;
    if (base < 0)
        return VFS_ERR_INVAL;
    f->pos = (uint64_t)base;
    return (int64_t)f->pos;
}

static void ext4_fill_stat_info(const ext4_inode_t *ip, vfs_stat_info_t *out)
{
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    out->size = ip->is_dir ? 0 : ip->size;
    out->blocks = ip->blocks_sectors;
    out->mode = ip->mode;
    out->is_dir = ip->is_dir;
    out->ino = ip->ino;
    out->nlink = ip->links;
    out->uid = ip->uid;
    out->gid = ip->gid;
    out->atime_sec = ip->atime;
    out->mtime_sec = ip->mtime;
    out->ctime_sec = ip->ctime;
}

static int ext4_stat_info(vfs_mount_t *m, const char *rel,
                          vfs_stat_info_t *out)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    int rc;

    if (!sb || !rel || !out)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    ext4_fill_stat_info(&ip, out);
    return VFS_OK;
}

static int ext4_fstat_info(vfs_file_t *f, vfs_stat_info_t *out)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;
    ext4_inode_t fresh;
    int rc;

    if (!sb || !ip || !out)
        return VFS_ERR_INVAL;
    rc = ext4_read_inode(sb, ip->ino, &fresh);
    if (rc != VFS_OK)
        return rc;
    ext4_fill_stat_info(&fresh, out);
    return VFS_OK;
}

static int ext4_chmod(vfs_mount_t *m, const char *rel, uint32_t mode)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    ip.mode = (uint16_t)((ip.mode & EXT4_S_IFMT) | (mode & 0x0fffu));
    ip.ctime = ext4_now_sec();
    return ext4_write_inode(sb, &ip);
}

static int ext4_fchmod(vfs_file_t *f, uint32_t mode)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    ip->mode = (uint16_t)((ip->mode & EXT4_S_IFMT) | (mode & 0x0fffu));
    ip->ctime = ext4_now_sec();
    return ext4_write_inode(sb, ip);
}

static int ext4_chown(vfs_mount_t *m, const char *rel, uint32_t uid,
                      uint32_t gid)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    if (uid != (uint32_t)-1)
        ip.uid = uid;
    if (gid != (uint32_t)-1)
        ip.gid = gid;
    ip.ctime = ext4_now_sec();
    return ext4_write_inode(sb, &ip);
}

static int ext4_fchown(vfs_file_t *f, uint32_t uid, uint32_t gid)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    if (uid != (uint32_t)-1)
        ip->uid = uid;
    if (gid != (uint32_t)-1)
        ip->gid = gid;
    ip->ctime = ext4_now_sec();
    return ext4_write_inode(sb, ip);
}

static void ext4_apply_times(ext4_inode_t *ip, uint64_t atime, uint64_t mtime)
{
    if (atime != VFS_TIME_OMIT)
        ip->atime = (uint32_t)atime;
    if (mtime != VFS_TIME_OMIT)
        ip->mtime = (uint32_t)mtime;
    ip->ctime = ext4_now_sec();
}

static int ext4_utimens(vfs_mount_t *m, const char *rel, uint64_t atime_sec,
                        uint64_t mtime_sec)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    ext4_apply_times(&ip, atime_sec, mtime_sec);
    return ext4_write_inode(sb, &ip);
}

static int ext4_futimens(vfs_file_t *f, uint64_t atime_sec, uint64_t mtime_sec)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    ext4_apply_times(ip, atime_sec, mtime_sec);
    return ext4_write_inode(sb, ip);
}

static int ext4_flush_device(ext4_sb_t *sb)
{
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    rc = ext4_sync_backups(sb);
    if (rc != VFS_OK)
        return rc;
    if (sb->dev && sb->dev->bops && sb->dev->bops->flush)
    {
        int frc = sb->dev->bops->flush(sb->dev);

        if (frc != 0)
            return frc;
    }
    return VFS_OK;
}

static int ext4_fsync(vfs_file_t *f)
{
    return ext4_flush_device((ext4_sb_t *)f->mnt->priv);
}

static int ext4_sync(vfs_mount_t *m)
{
    return ext4_flush_device((ext4_sb_t *)m->priv);
}

static int ext4_readlink(vfs_mount_t *m, const char *rel, char *buf,
                         uint32_t cap)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    uint8_t *blk = NULL;
    uint32_t copied = 0;
    uint64_t off = 0;
    int rc;

    if (!sb || !rel || !buf || cap == 0)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    if (!ip.is_lnk)
        return VFS_ERR_INVAL;
    if (ip.size <= 60u && (ip.flags & EXT4_EXTENTS_FL) == 0 &&
        ip.blocks_sectors == 0)
    {
        uint32_t n = (uint32_t)ip.size;

        if (n > cap)
            n = cap;
        kernel_memcpy(buf, ip.blk, n);
        return (int)n;
    }
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    while (off < ip.size && copied < cap)
    {
        uint32_t lb = (uint32_t)(off / sb->bs);
        uint32_t inner = (uint32_t)(off % sb->bs);
        uint32_t chunk = sb->bs - inner;
        uint64_t phys = 0;
        int uninit = 0;

        if ((uint64_t)chunk > ip.size - off)
            chunk = (uint32_t)(ip.size - off);
        if (chunk > cap - copied)
            chunk = cap - copied;
        rc = ext4_map(sb, &ip, lb, &phys, &uninit, blk);
        if (rc != VFS_OK)
            goto out;
        if (uninit)
            kernel_memset(buf + copied, 0, chunk);
        else
        {
            rc = ext4_read_fs_blocks(sb, phys, 1, blk);
            if (rc != 0)
                goto out;
            kernel_memcpy(buf + copied, blk + inner, chunk);
        }
        off += chunk;
        copied += chunk;
    }
    rc = (int)copied;

out:
    kfree(blk);
    return rc;
}

static int ext4_symlink(vfs_mount_t *m, const char *target, const char *rel)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    char parent_path[VFS_PATH_MAX];
    char leaf[VFS_NAME_MAX];
    uint32_t parent = 0;
    uint32_t tlen;
    ext4_dirent_loc_t loc;
    ext4_inode_t ip;
    int rc;

    if (!sb || !target || !rel || target[0] == '\0')
        return VFS_ERR_INVAL;
    tlen = kernel_strlen(target);
    if (tlen >= VFS_PATH_MAX)
        return VFS_ERR_RANGE;
    rc = ext4_split_path(rel, parent_path, sizeof(parent_path), leaf,
                         sizeof(leaf));
    if (rc != VFS_OK)
        return rc;
    rc = ext4_resolve_parent(sb, parent_path, &parent);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_find(sb, parent, leaf, &loc);
    if (rc == VFS_OK)
        return VFS_ERR_EXIST;
    if (rc != VFS_ERR_NOENT)
        return rc;
    rc = ext4_alloc_inode(sb, EXT4_S_IFLNK | 0777u, 0, &ip);
    if (rc != VFS_OK)
        return rc;
    ip.links = 1;
    if (tlen < 60u)
    {
        kernel_memset(ip.blk, 0, sizeof(ip.blk));
        kernel_memcpy(ip.blk, target, tlen);
        ip.flags = 0;
        ip.blocks_sectors = 0;
        ip.size = tlen;
        rc = ext4_write_inode(sb, &ip);
        if (rc != VFS_OK)
            goto fail_inode;
    }
    else
    {
        uint32_t nblocks = (uint32_t)((tlen + sb->bs - 1u) / sb->bs);
        uint32_t lb;

        ip.size = tlen;
        for (lb = 0; lb < nblocks; lb++)
        {
            uint64_t phys = 0;
            uint32_t got = 0;
            uint8_t *blk;
            uint32_t chunk;

            rc = ext4_alloc_blocks(sb, 1, &phys, &got);
            if (rc != VFS_OK || got == 0)
            {
                if (rc == VFS_OK)
                    rc = VFS_ERR_NOSPC;
                goto fail_inode;
            }
            rc = ext4_add_extent(sb, &ip, lb, phys, got);
            if (rc != VFS_OK)
            {
                ext4_free_blocks(sb, phys, got);
                goto fail_inode;
            }
            blk = (uint8_t *)kmalloc(sb->bs);
            if (!blk)
            {
                rc = VFS_ERR_NOMEM;
                goto fail_inode;
            }
            kernel_memset(blk, 0, sb->bs);
            chunk = tlen - lb * sb->bs;
            if (chunk > sb->bs)
                chunk = sb->bs;
            kernel_memcpy(blk, target + lb * sb->bs, chunk);
            rc = ext4_write_fs_blocks(sb, phys, 1, blk);
            kfree(blk);
            if (rc != 0)
                goto fail_inode;
        }
        rc = ext4_write_inode(sb, &ip);
        if (rc != VFS_OK)
            goto fail_inode;
    }
    rc = ext4_dir_add_entry(sb, parent, leaf, ip.ino, EXT4_FT_LNK);
    if (rc != VFS_OK)
        goto fail_inode;
    return ext4_sync_backups(sb);

fail_inode:
    if (ip.flags & EXT4_EXTENTS_FL)
        ext4_truncate_inode(sb, &ip, 0);
    ext4_free_inode(sb, ip.ino, 0);
    return rc;
}

static int ext4_stat(vfs_mount_t *m, const char *rel, uint64_t *size_out, uint32_t *is_dir_out)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t ip;
    int rc;

    if (!sb || !rel)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, ino, &ip);
    if (rc != VFS_OK)
        return rc;
    if (size_out)
        *size_out = ip.is_dir ? 0 : ip.size;
    if (is_dir_out)
        *is_dir_out = ip.is_dir;
    return VFS_OK;
}

static int ext4_dir_set_dotdot(ext4_sb_t *sb, uint32_t dir_ino,
                               uint32_t new_parent)
{
    ext4_dirent_loc_t loc;
    ext4_inode_t dir;
    uint8_t *blk;
    uint64_t phys = 0;
    int uninit = 0;
    int rc;

    rc = ext4_dir_find(sb, dir_ino, "..", &loc);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, dir_ino, &dir);
    if (rc != VFS_OK)
        return rc;
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
        return VFS_ERR_NOMEM;
    rc = ext4_map(sb, &dir, loc.lb, &phys, &uninit, blk);
    if (rc == VFS_OK && uninit)
        rc = VFS_ERR_INVAL;
    if (rc == VFS_OK)
        rc = ext4_read_fs_blocks(sb, phys, 1, blk);
    if (rc == 0)
    {
        ext4_wr32(blk + loc.pos, new_parent);
        rc = ext4_write_fs_blocks(sb, phys, 1, blk);
    }
    kfree(blk);
    return rc;
}

static int ext4_dir_is_descendant(ext4_sb_t *sb, uint32_t candidate,
                                  uint32_t ancestor)
{
    uint32_t cur = candidate;
    uint32_t guard = 0;

    while (guard++ < 128u)
    {
        ext4_dirent_loc_t loc;

        if (cur == ancestor)
            return 1;
        if (cur == EXT4_ROOT_INO)
            return 0;
        if (ext4_dir_find(sb, cur, "..", &loc) != VFS_OK)
            return 0;
        if (loc.ino == 0 || loc.ino == cur)
            return 0;
        cur = loc.ino;
    }
    return 0;
}

static int ext4_mkdir(vfs_mount_t *m, const char *rel, uint32_t mode,
                      uint32_t uid, uint32_t gid)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    char parent_path[VFS_PATH_MAX];
    char leaf[VFS_NAME_MAX];
    uint32_t parent = 0;
    ext4_inode_t ip;
    ext4_inode_t parent_ip;
    ext4_dirent_loc_t loc;
    uint8_t *blk;
    uint64_t phys = 0;
    uint32_t got = 0;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    rc = ext4_split_path(rel, parent_path, sizeof(parent_path), leaf,
                         sizeof(leaf));
    if (rc != VFS_OK)
        return rc;
    rc = ext4_resolve_parent(sb, parent_path, &parent);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_find(sb, parent, leaf, &loc);
    if (rc == VFS_OK)
        return VFS_ERR_EXIST;
    if (rc != VFS_ERR_NOENT)
        return rc;

    rc = ext4_alloc_inode(sb, (uint16_t)(EXT4_S_IFDIR | (mode & 0777u)),
                          1, &ip);
    if (rc != VFS_OK)
        return rc;
    ip.uid = uid;
    ip.gid = gid;
    ip.links = 2;
    rc = ext4_alloc_blocks(sb, 1, &phys, &got);
    if (rc != VFS_OK)
    {
        ext4_free_inode(sb, ip.ino, 1);
        return rc;
    }
    if (got != 1)
    {
        ext4_free_blocks(sb, phys, got);
        ext4_free_inode(sb, ip.ino, 1);
        return VFS_ERR_NOSPC;
    }
    rc = ext4_add_extent(sb, &ip, 0, phys, 1);
    if (rc != VFS_OK)
    {
        ext4_free_blocks(sb, phys, 1);
        ext4_free_inode(sb, ip.ino, 1);
        return rc;
    }
    blk = (uint8_t *)kmalloc(sb->bs);
    if (!blk)
    {
        ext4_free_blocks(sb, phys, 1);
        ext4_free_inode(sb, ip.ino, 1);
        return VFS_ERR_NOMEM;
    }
    kernel_memset(blk, 0, sb->bs);
    ext4_wr32(blk + 0, ip.ino);
    ext4_wr16(blk + 4, 12);
    blk[6] = 1;
    blk[7] = EXT4_FT_DIR;
    blk[8] = '.';
    ext4_wr32(blk + 12, parent);
    ext4_wr16(blk + 16, (uint16_t)(sb->bs - 12u));
    blk[18] = 2;
    blk[19] = EXT4_FT_DIR;
    blk[20] = '.';
    blk[21] = '.';
    rc = ext4_write_fs_blocks(sb, phys, 1, blk);
    kfree(blk);
    if (rc != 0)
    {
        ext4_free_blocks(sb, phys, 1);
        ext4_free_inode(sb, ip.ino, 1);
        return rc;
    }
    ip.size = sb->bs;
    rc = ext4_write_inode(sb, &ip);
    if (rc != VFS_OK)
    {
        ext4_free_blocks(sb, phys, 1);
        ext4_free_inode(sb, ip.ino, 1);
        return rc;
    }
    rc = ext4_dir_add_entry(sb, parent, leaf, ip.ino, EXT4_FT_DIR);
    if (rc != VFS_OK)
    {
        ext4_free_blocks(sb, phys, 1);
        ext4_free_inode(sb, ip.ino, 1);
        return rc;
    }
    rc = ext4_read_inode(sb, parent, &parent_ip);
    if (rc != VFS_OK)
        return rc;
    if (parent_ip.links < 0xffffu)
        parent_ip.links++;
    rc = ext4_write_inode(sb, &parent_ip);
    if (rc == VFS_OK)
        rc = ext4_sync_backups(sb);
    return rc;
}

static int ext4_rmdir(vfs_mount_t *m, const char *rel)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    char parent_path[VFS_PATH_MAX];
    char leaf[VFS_NAME_MAX];
    uint32_t parent = 0;
    ext4_dirent_loc_t loc;
    ext4_inode_t target;
    ext4_inode_t parent_ip;
    int rc;
    int has;

    if (!sb)
        return VFS_ERR_INVAL;
    rc = ext4_split_path(rel, parent_path, sizeof(parent_path), leaf,
                         sizeof(leaf));
    if (rc != VFS_OK)
        return rc;
    if (kernel_strcmp(leaf, ".") == 0 || kernel_strcmp(leaf, "..") == 0)
        return VFS_ERR_INVAL;
    rc = ext4_resolve_parent(sb, parent_path, &parent);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_find(sb, parent, leaf, &loc);
    if (rc != VFS_OK)
        return rc;
    if (loc.ino == EXT4_ROOT_INO)
        return VFS_ERR_BUSY;
    if (ext4_ino_is_open(sb, loc.ino))
        return VFS_ERR_BUSY;
    rc = ext4_read_inode(sb, loc.ino, &target);
    if (rc != VFS_OK)
        return rc;
    if (!target.is_dir)
        return VFS_ERR_NOTDIR;
    has = ext4_dir_has_entries(sb, loc.ino);
    if (has < 0)
        return has;
    if (has > 0)
        return VFS_ERR_NOTEMPTY;

    rc = ext4_dir_remove_entry(sb, parent, &loc);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_read_inode(sb, parent, &parent_ip);
    if (rc == VFS_OK)
    {
        if (parent_ip.links > 2)
            parent_ip.links--;
        rc = ext4_write_inode(sb, &parent_ip);
    }
    if (rc != VFS_OK)
        return rc;
    rc = ext4_truncate_inode(sb, &target, 0);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_free_inode(sb, loc.ino, 1);
    if (rc == VFS_OK)
        rc = ext4_sync_backups(sb);
    return rc;
}

static int ext4_unlink(vfs_mount_t *m, const char *rel)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    char parent_path[VFS_PATH_MAX];
    char leaf[VFS_NAME_MAX];
    uint32_t parent = 0;
    ext4_dirent_loc_t loc;
    ext4_inode_t target;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    rc = ext4_split_path(rel, parent_path, sizeof(parent_path), leaf,
                         sizeof(leaf));
    if (rc != VFS_OK)
        return rc;
    rc = ext4_resolve_parent(sb, parent_path, &parent);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_find(sb, parent, leaf, &loc);
    if (rc != VFS_OK)
        return rc;
    if (loc.ino == EXT4_ROOT_INO)
        return VFS_ERR_BUSY;
    if (ext4_ino_is_open(sb, loc.ino))
        return VFS_ERR_BUSY;
    rc = ext4_read_inode(sb, loc.ino, &target);
    if (rc != VFS_OK)
        return rc;
    if (target.is_dir)
        return VFS_ERR_ISDIR;
    if (!target.is_reg && !target.is_lnk)
        return VFS_ERR_NOTSUP;
    rc = ext4_dir_remove_entry(sb, parent, &loc);
    if (rc != VFS_OK)
        return rc;
    if (target.is_reg && target.links > 1)
    {
        target.links--;
        rc = ext4_write_inode(sb, &target);
    }
    else
    {
        rc = ext4_truncate_inode(sb, &target, 0);
        if (rc == VFS_OK)
            rc = ext4_free_inode(sb, loc.ino, 0);
    }
    if (rc == VFS_OK)
        rc = ext4_sync_backups(sb);
    return rc;
}

static int ext4_rename(vfs_mount_t *m, const char *from, const char *to)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    char fparent_path[VFS_PATH_MAX];
    char tparent_path[VFS_PATH_MAX];
    char fleaf[VFS_NAME_MAX];
    char tleaf[VFS_NAME_MAX];
    uint32_t fparent = 0;
    uint32_t tparent = 0;
    ext4_dirent_loc_t floc;
    ext4_dirent_loc_t tloc;
    ext4_inode_t src;
    ext4_inode_t dst;
    ext4_inode_t pinode;
    int has_dest = 0;
    int rc;

    if (!sb)
        return VFS_ERR_INVAL;
    rc = ext4_split_path(from, fparent_path, sizeof(fparent_path), fleaf,
                         sizeof(fleaf));
    if (rc != VFS_OK)
        return rc;
    rc = ext4_split_path(to, tparent_path, sizeof(tparent_path), tleaf,
                         sizeof(tleaf));
    if (rc != VFS_OK)
        return rc;
    if (kernel_strcmp(fleaf, ".") == 0 ||
        kernel_strcmp(fleaf, "..") == 0 ||
        kernel_strcmp(tleaf, ".") == 0 ||
        kernel_strcmp(tleaf, "..") == 0)
        return VFS_ERR_INVAL;
    rc = ext4_resolve_parent(sb, fparent_path, &fparent);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_resolve_parent(sb, tparent_path, &tparent);
    if (rc != VFS_OK)
        return rc;
    if (fparent == tparent && kernel_strcmp(fleaf, tleaf) == 0)
        return VFS_OK;
    rc = ext4_dir_find(sb, fparent, fleaf, &floc);
    if (rc != VFS_OK)
        return rc;
    if (floc.ino == EXT4_ROOT_INO)
        return VFS_ERR_BUSY;
    rc = ext4_read_inode(sb, floc.ino, &src);
    if (rc != VFS_OK)
        return rc;
    if (!src.is_dir && !src.is_reg && !src.is_lnk)
        return VFS_ERR_NOTSUP;

    rc = ext4_dir_find(sb, tparent, tleaf, &tloc);
    if (rc == VFS_OK)
    {
        if (tloc.ino == src.ino)
            return VFS_OK;
        has_dest = 1;
        if (ext4_ino_is_open(sb, tloc.ino))
            return VFS_ERR_BUSY;
        rc = ext4_read_inode(sb, tloc.ino, &dst);
        if (rc != VFS_OK)
            return rc;
        if (src.is_dir && !dst.is_dir)
            return VFS_ERR_NOTDIR;
        if (!src.is_dir && dst.is_dir)
            return VFS_ERR_ISDIR;
        if (!dst.is_dir && !dst.is_reg && !dst.is_lnk)
            return VFS_ERR_NOTSUP;
        if (dst.is_dir)
        {
            int has = ext4_dir_has_entries(sb, tloc.ino);

            if (has < 0)
                return has;
            if (has > 0)
                return VFS_ERR_NOTEMPTY;
        }
    }
    else if (rc != VFS_ERR_NOENT)
    {
        return rc;
    }
    if (src.is_dir && ext4_dir_is_descendant(sb, tparent, src.ino))
        return VFS_ERR_INVAL;

    if (has_dest)
    {
        rc = ext4_dir_remove_entry(sb, tparent, &tloc);
        if (rc != VFS_OK)
            return rc;
        if (dst.is_dir)
        {
            rc = ext4_read_inode(sb, tparent, &pinode);
            if (rc != VFS_OK)
                return rc;
            if (pinode.links > 2)
                pinode.links--;
            rc = ext4_write_inode(sb, &pinode);
            if (rc != VFS_OK)
                return rc;
            rc = ext4_truncate_inode(sb, &dst, 0);
            if (rc != VFS_OK)
                return rc;
            rc = ext4_free_inode(sb, tloc.ino, 1);
        }
        else if (dst.is_reg && dst.links > 1)
        {
            dst.links--;
            rc = ext4_write_inode(sb, &dst);
        }
        else
        {
            rc = ext4_truncate_inode(sb, &dst, 0);
            if (rc == VFS_OK)
                rc = ext4_free_inode(sb, tloc.ino, 0);
        }
        if (rc != VFS_OK)
            return rc;
    }

    rc = ext4_dir_add_entry(sb, tparent, tleaf, src.ino,
                            src.is_dir ? EXT4_FT_DIR
                            : src.is_lnk ? EXT4_FT_LNK
                                         : EXT4_FT_REG);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_find(sb, fparent, fleaf, &floc);
    if (rc != VFS_OK)
        return rc;
    rc = ext4_dir_remove_entry(sb, fparent, &floc);
    if (rc != VFS_OK)
        return rc;

    if (src.is_dir && fparent != tparent)
    {
        rc = ext4_read_inode(sb, fparent, &pinode);
        if (rc != VFS_OK)
            return rc;
        if (pinode.links > 2)
            pinode.links--;
        rc = ext4_write_inode(sb, &pinode);
        if (rc != VFS_OK)
            return rc;
        rc = ext4_read_inode(sb, tparent, &pinode);
        if (rc != VFS_OK)
            return rc;
        if (pinode.links < 0xffffu)
            pinode.links++;
        rc = ext4_write_inode(sb, &pinode);
        if (rc != VFS_OK)
            return rc;
        rc = ext4_dir_set_dotdot(sb, src.ino, tparent);
        if (rc != VFS_OK)
            return rc;
    }
    return ext4_sync_backups(sb);
}

static int ext4_truncate(vfs_file_t *f, uint64_t len)
{
    ext4_sb_t *sb = (ext4_sb_t *)f->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)f->priv;
    int rc;

    if (!sb || !ip)
        return VFS_ERR_INVAL;
    if (f->is_dir || ip->is_dir)
        return VFS_ERR_ISDIR;
    rc = ext4_truncate_inode(sb, ip, len);
    if (rc == VFS_OK)
    {
        ip->mtime = ext4_now_sec();
        ip->ctime = ip->mtime;
        rc = ext4_write_inode(sb, ip);
    }
    if (rc == VFS_OK)
    {
        rc = ext4_sync_backups(sb);
        f->size = ip->size;
    }
    return rc;
}

static int ext4_opendir(vfs_mount_t *m, const char *rel, vfs_dir_t *d)
{
    ext4_sb_t *sb = (ext4_sb_t *)m->priv;
    uint32_t ino;
    ext4_inode_t *ip;
    int rc;

    if (!sb || !rel || !d)
        return VFS_ERR_INVAL;
    rc = ext4_lookup(sb, rel, &ino);
    if (rc != VFS_OK)
        return rc;
    ip = (ext4_inode_t *)kmalloc(sizeof(ext4_inode_t));
    if (!ip)
        return VFS_ERR_NOMEM;
    rc = ext4_read_inode(sb, ino, ip);
    if (rc != VFS_OK)
    {
        kfree(ip);
        return rc;
    }
    if (!ip->is_dir)
    {
        kfree(ip);
        return VFS_ERR_NOTDIR;
    }
    rc = ext4_owner_add(sb, d, ino);
    if (rc != VFS_OK)
    {
        kfree(ip);
        return rc;
    }
    d->priv = ip;
    d->pos = (void *)0;
    return VFS_OK;
}

static int ext4_readdir(vfs_dir_t *d, vfs_dirent_t *out)
{
    ext4_sb_t *sb = (ext4_sb_t *)d->mnt->priv;
    ext4_inode_t *ip = (ext4_inode_t *)d->priv;
    uint64_t off = (uint64_t)(uintptr_t)d->pos;
    uint32_t e_ino, e_ft;
    char e_name[VFS_NAME_MAX];
    int rc;

    if (!sb || !ip || !out)
        return VFS_ERR_INVAL;
    rc = ext4_dir_next(sb, ip, &off, &e_ino, &e_ft, e_name, sizeof(e_name));
    if (rc != VFS_OK)
        return rc;
    d->pos = (void *)(uintptr_t)off;
    kernel_strncpy(out->name, e_name, sizeof(out->name));
    out->is_dir = (e_ft == EXT4_FT_DIR);
    out->size = 0;
    return VFS_OK;
}

static int ext4_closedir(vfs_dir_t *d)
{
    ext4_sb_t *sb = (ext4_sb_t *)d->mnt->priv;

    if (sb)
        ext4_owner_del(sb, d);
    if (d->priv)
    {
        kfree(d->priv);
        d->priv = NULL;
    }
    d->pos = NULL;
    return VFS_OK;
}

const fs_driver_t ext4_driver = {
    .name = "ext4",
    .mount = ext4_mount,
    .unmount = ext4_unmount,
    .open = ext4_open,
    .close = ext4_close,
    .read = ext4_read,
    .write = ext4_write,
    .seek = ext4_seek,
    .truncate = ext4_truncate,
    .fsync = ext4_fsync,
    .stat = ext4_stat,
    .stat_info = ext4_stat_info,
    .fstat_info = ext4_fstat_info,
    .chmod = ext4_chmod,
    .fchmod = ext4_fchmod,
    .chown = ext4_chown,
    .fchown = ext4_fchown,
    .utimens = ext4_utimens,
    .futimens = ext4_futimens,
    .symlink = ext4_symlink,
    .readlink = ext4_readlink,
    .sync = ext4_sync,
    .mkdir = ext4_mkdir,
    .rmdir = ext4_rmdir,
    .unlink = ext4_unlink,
    .rename = ext4_rename,
    .opendir = ext4_opendir,
    .readdir = ext4_readdir,
    .closedir = ext4_closedir,
};
