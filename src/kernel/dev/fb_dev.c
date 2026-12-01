#include <kernel/dev/fb_dev.h>
#include <fbinfo.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/vdev.h>
#include <kernel/memory/vmm.h>

/* fb0 只读设备，返回显存信息 */

static int64_t fb_read(vdev_t *dev, vfs_file_t *f, void *buf, uint64_t len)
{
    fb_info_t info;
    uint64_t avail;
    uint8_t *p = (uint8_t *)buf;

    (void)dev;
    if (f->is_dir)
        return VFS_ERR_ISDIR;
    vmm_framebuffer_info(&info.phys_base, NULL, &info.width,
                         &info.height, &info.pitch, &info.phys_w_mm,
                         &info.phys_h_mm);
    info.bpp = 32;
    if (info.phys_base == 0)
        return VFS_ERR_NODEV; /* 无显存 */
    avail = sizeof(info) > f->pos ? sizeof(info) - f->pos : 0;
    if (len > avail)
        len = avail;
    if (len == 0)
        return 0; /* 数据读完 */
    kernel_memcpy(p, (uint8_t *)&info + f->pos, (uint32_t)len);
    f->pos += len;
    return (int64_t)len;
}

static int64_t fb_write(vdev_t *dev, vfs_file_t *f, const void *buf, uint64_t len)
{
    (void)dev;
    (void)f;
    (void)buf;
    (void)len;
    return VFS_ERR_NOTSUP; /* 只读设备 */
}

static const vdev_char_ops_t g_fb_ops = {
    .read = fb_read,
    .write = fb_write,
};

static vdev_t g_fb0 = {
    .name = "fb0",
    .type = VDEV_CHAR,
    .major = VDEV_MAJOR_MISC,
    .minor = 0,
    .ops = &g_fb_ops,
};

void init_fb_dev()
{
    if (vdev_register(&g_fb0) != VFS_OK)
        log_failure("FB", "register fb0 failed\n");
}
