#include <kernel/uaccess.h>
#include <kernel/kernel.h>
#include <kernel/user.h>
#include <kernel/memory/vmm.h>
#include <kernel/memory/pmm.h>
#include <kernel/string.h>
#include <abi.h>

static int user_range_in(uint64_t base, uint64_t end, uint64_t addr,
                         uint64_t len)
{
    return addr >= base && addr < end && len <= end - addr;
}

int user_range_ok(uint64_t uaddr, uint64_t len)
{
    if (len == 0)
        return 1;
    if (uaddr + len < uaddr) /* 回绕 */
        return 0;
    return user_range_in(USER_IMAGE_BASE, USER_IMAGE_END, uaddr, len) ||
           user_range_in(USER_MMAP_BASE, USER_MMAP_END, uaddr, len) ||
           user_range_in(USER_STACK_LIMIT, USER_STACK_TOP, uaddr, len);
}

/* 确认一页可以访问：已映射直接用；不在场则按需求分页规则补上
 * （映像段是懒加载的，open() 的路径字面量常常还躺在未触碰的 .rodata 页里），
 * 补不上才判定为非法地址。 */
static int user_page_ready(uint64_t vaddr, int for_write)
{
    if (vmm_user_page_ok(vaddr, for_write))
        return 0;
    /* err 位：P=0（页不在场）| U=1（用户访问）| W=for_write */
    if (vmm_handle_demand_fault(vaddr, for_write ? 0x6 : 0x4) != 0 &&
        vmm_handle_stack_fault(vaddr, for_write ? 0x6 : 0x4) != 0)
        return -EFAULT;
    /* 补上的页可能只读（.rodata 之类），写它仍会缺页，必须再确认权限 */
    if (for_write && !vmm_user_page_ok(vaddr, 1))
        return -EFAULT;
    return 0;
}

/* 按"当前页剩余字节"分块搬运：每跨一页做一次映射确认，页内直接 memcpy。
 * 页已确认存在，因此页内不会缺页；写 COW 页会触发一次复制，由缺页处理
 * 完成并自动重试，属于可恢复情形。 */
int copy_from_user(void *kdst, uint64_t usrc, uint64_t len)
{
    uint64_t off = 0;
    uint8_t *src = (uint8_t *)(uintptr_t)usrc;

    if (len == 0)
        return 0;
    if (!user_range_ok(usrc, len))
        return -EFAULT;
    while (off < len)
    {
        uint64_t p = usrc + off;
        uint64_t n = PAGE_SIZE - (p & (PAGE_SIZE - 1));
        int rc;

        if (n > len - off)
            n = len - off;
        rc = user_page_ready(p, 0);
        if (rc != 0)
            return rc;
        kernel_memcpy((uint8_t *)kdst + off, src + off, (uint32_t)n);
        off += n;
    }
    return 0;
}

int copy_to_user(uint64_t udst, const void *ksrc, uint64_t len)
{
    uint64_t off = 0;
    uint8_t *dst = (uint8_t *)(uintptr_t)udst;
    const uint8_t *src = (const uint8_t *)ksrc;

    if (len == 0)
        return 0;
    if (!user_range_ok(udst, len))
        return -EFAULT;
    while (off < len)
    {
        uint64_t p = udst + off;
        uint64_t n = PAGE_SIZE - (p & (PAGE_SIZE - 1));
        int rc;

        if (n > len - off)
            n = len - off;
        rc = user_page_ready(p, 1);
        if (rc != 0)
            return rc;
        kernel_memcpy(dst + off, (void *)(uintptr_t)src + off, (uint32_t)n);
        off += n;
    }
    return 0;
}

int copy_str_from_user(uint64_t usrc, char *kdst, uint32_t cap)
{
    uint32_t i = 0;

    if (cap == 0)
        return -EFAULT;
    if (!user_range_ok(usrc, 1))
        return -EFAULT;
    while (i + 1 < cap)
    {
        uint64_t p = usrc + i;
        uint64_t n = PAGE_SIZE - (p & (PAGE_SIZE - 1));
        int rc;

        rc = user_page_ready(p, 0);
        if (rc != 0)
            return rc;
        while (n-- > 0 && i + 1 < cap)
        {
            char c = *(const char *)(uintptr_t)(usrc + i);

            kdst[i++] = c;
            if (c == '\0')
                return 0; /* 空串也算成功读取，由调用方决定是否合法 */
        }
    }
    return -EFAULT;
}
