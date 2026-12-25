#include <kernel/dev/random_dev.h>
#include <kernel/vdev.h>
#include <kernel/cpu.h>
#include <kernel/tsc.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>
#include <kernel/serial.h>

#define RAND_MINOR_RANDOM 8
#define RAND_MINOR_URANDOM 9

static spinlock_t g_rand_lock = SPINLOCK_INIT;
static uint32_t g_key[8];
static uint32_t g_counter[2];
static uint32_t g_nonce[3];
static uint32_t g_block[16];
static uint32_t g_block_used = 16;
static int g_seeded;

static uint32_t rol32(uint32_t x, int n)
{
    return (x << n) | (x >> (32 - n));
}

static uint32_t load32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void chacha_qr(uint32_t *x, int a, int b, int c, int d)
{
    x[a] += x[b]; x[d] = rol32(x[d] ^ x[a], 16);
    x[c] += x[d]; x[b] = rol32(x[b] ^ x[c], 12);
    x[a] += x[b]; x[d] = rol32(x[d] ^ x[a], 8);
    x[c] += x[d]; x[b] = rol32(x[b] ^ x[c], 7);
}

static void chacha_block_locked(void)
{
    static const char sigma[] = "expand 32-byte k";
    uint32_t x[16];
    int i;

    x[0] = load32_le((const uint8_t *)sigma + 0);
    x[1] = load32_le((const uint8_t *)sigma + 4);
    x[2] = load32_le((const uint8_t *)sigma + 8);
    x[3] = load32_le((const uint8_t *)sigma + 12);
    for (i = 0; i < 8; i++)
        x[4 + i] = g_key[i];
    x[12] = g_counter[0];
    x[13] = g_counter[1];
    x[14] = g_nonce[0];
    x[15] = g_nonce[1];
    for (i = 0; i < 16; i++)
        g_block[i] = x[i];
    for (i = 0; i < 10; i++)
    {
        chacha_qr(x, 0, 4, 8, 12);
        chacha_qr(x, 1, 5, 9, 13);
        chacha_qr(x, 2, 6, 10, 14);
        chacha_qr(x, 3, 7, 11, 15);
        chacha_qr(x, 0, 5, 10, 15);
        chacha_qr(x, 1, 6, 11, 12);
        chacha_qr(x, 2, 7, 8, 13);
        chacha_qr(x, 3, 4, 9, 14);
    }
    for (i = 0; i < 16; i++)
        g_block[i] += x[i];
    g_counter[0]++;
    if (g_counter[0] == 0)
        g_counter[1]++;
    g_block_used = 0;
}

static int cpu_has_rdrand(void)
{
    static int cached = -1;

    if (cached < 0)
    {
        uint32_t eax, ebx, ecx, edx;

        __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(1u));
        (void)eax; (void)ebx; (void)edx;
        cached = ((ecx >> 30) & 1u) ? 1 : 0;
    }
    return cached;
}

static int rdrand64(uint64_t *out)
{
    uint8_t ok = 0;

    __asm__ volatile("rdrand %0; setc %1" : "=r"(*out), "=qm"(ok));
    return ok != 0;
}

static void rand_seed_locked(void)
{
    uint64_t s;
    int i;

    s = monotonic_us() ^ rdtsc() ^ 0x9e3779b97f4a7c15ULL;
    if (cpu_has_rdrand())
    {
        for (i = 0; i < 8; i++)
        {
            uint64_t r = 0;

            if (rdrand64(&r))
            {
                s ^= r;
                s = (s << 13) | (s >> 51);
            }
        }
    }
    for (i = 0; i < 8; i++)
    {
        s += 0x9e3779b97f4a7c15ULL;
        s = (s ^ (s >> 30)) * 0xbf58476d1ce4e5b9ULL;
        s = (s ^ (s >> 27)) * 0x94d049bb133111ebULL;
        g_key[i] = (uint32_t)(s ^ (s >> 31));
    }
    g_counter[0] = 0;
    g_counter[1] = 0;
    for (i = 0; i < 3; i++)
    {
        s += 0x9e3779b97f4a7c15ULL;
        s = (s ^ (s >> 30)) * 0xbf58476d1ce4e5b9ULL;
        s = (s ^ (s >> 27)) * 0x94d049bb133111ebULL;
        g_nonce[i] = (uint32_t)(s ^ (s >> 31));
    }
    g_block_used = 16;
    g_seeded = 1;
}

void kernel_random_bytes(void *buf, uint64_t len)
{
    uint8_t *out = (uint8_t *)buf;
    uint64_t done = 0;
    uint64_t flags;

    if (out == NULL || len == 0)
        return;
    flags = spin_lock_irqsave(&g_rand_lock);
    if (!g_seeded)
        rand_seed_locked();
    while (done < len)
    {
        uint64_t off;

        if (g_block_used >= 16)
            chacha_block_locked();
        off = (uint64_t)g_block_used * 4;
        while (g_block_used < 16 && done < len)
        {
            uint32_t v = g_block[g_block_used];
            uint8_t b[4];
            uint64_t i;

            store32_le(b, v);
            for (i = 0; i < 4 && done < len; i++, off++)
                out[done++] = b[i];
            g_block_used++;
        }
    }
    spin_unlock_irqrestore(&g_rand_lock, flags);
}

static int64_t random_read(vdev_t *dev, vfs_file_t *f, void *buf, uint64_t len)
{
    (void)dev;
    (void)f;
    if (len == 0)
        return 0;
    kernel_random_bytes(buf, len);
    return (int64_t)len;
}

static int64_t random_write(vdev_t *dev, vfs_file_t *f, const void *buf,
                            uint64_t len)
{
    (void)dev;
    (void)f;
    (void)buf;
    return (int64_t)len;
}

static const vdev_char_ops_t g_random_ops = {
    .read = random_read,
    .write = random_write,
};

static vdev_t g_random = {
    .name = "random",
    .type = VDEV_CHAR,
    .major = VDEV_MAJOR_MEM,
    .minor = RAND_MINOR_RANDOM,
    .ops = &g_random_ops,
};

static vdev_t g_urandom = {
    .name = "urandom",
    .type = VDEV_CHAR,
    .major = VDEV_MAJOR_MEM,
    .minor = RAND_MINOR_URANDOM,
    .ops = &g_random_ops,
};

void init_random_dev(void)
{
    if (vdev_register(&g_random) != VFS_OK)
        log_failure("RANDOM", "register random failed\n");
    if (vdev_register(&g_urandom) != VFS_OK)
        log_failure("RANDOM", "register urandom failed\n");
}
