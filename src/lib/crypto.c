#include <crypto.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern long wall_time(void);

/* ======================= SHA-256 ======================= */
static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static uint32_t rotr32(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_block(cs_sha256_ctx_t *ctx, const uint8_t p[64])
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (i = 16; i < 64; i++)
    {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^
                      (w[i - 2] >> 10);

        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = ctx->h[0];
    b = ctx->h[1];
    c = ctx->h[2];
    d = ctx->h[3];
    e = ctx->h[4];
    f = ctx->h[5];
    g = ctx->h[6];
    h = ctx->h[7];
    for (i = 0; i < 64; i++)
    {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + sha256_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    ctx->h[0] += a;
    ctx->h[1] += b;
    ctx->h[2] += c;
    ctx->h[3] += d;
    ctx->h[4] += e;
    ctx->h[5] += f;
    ctx->h[6] += g;
    ctx->h[7] += h;
}

void cs_sha256_init(cs_sha256_ctx_t *ctx)
{
    ctx->h[0] = 0x6a09e667u;
    ctx->h[1] = 0xbb67ae85u;
    ctx->h[2] = 0x3c6ef372u;
    ctx->h[3] = 0xa54ff53au;
    ctx->h[4] = 0x510e527fu;
    ctx->h[5] = 0x9b05688cu;
    ctx->h[6] = 0x1f83d9abu;
    ctx->h[7] = 0x5be0cd19u;
    ctx->bits = 0;
    ctx->used = 0;
}

void cs_sha256_update(cs_sha256_ctx_t *ctx, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    ctx->bits += (uint64_t)len * 8u;
    if (ctx->used != 0)
    {
        size_t take = 64 - ctx->used;

        if (take > len)
            take = len;
        memcpy(ctx->buf + ctx->used, p, take);
        ctx->used += take;
        p += take;
        len -= take;
        if (ctx->used == 64)
        {
            sha256_block(ctx, ctx->buf);
            ctx->used = 0;
        }
    }
    while (len >= 64)
    {
        sha256_block(ctx, p);
        p += 64;
        len -= 64;
    }
    if (len != 0)
    {
        memcpy(ctx->buf, p, len);
        ctx->used = len;
    }
}

void cs_sha256_final(cs_sha256_ctx_t *ctx, uint8_t out[32])
{
    uint64_t bits = ctx->bits;
    uint8_t pad[72];
    size_t pad_len;
    int i;

    pad[0] = 0x80;
    pad_len = ctx->used < 56 ? 56 - ctx->used : 120 - ctx->used;
    memset(pad + 1, 0, pad_len - 1);
    for (i = 0; i < 8; i++)
        pad[pad_len + i] = (uint8_t)(bits >> (56 - i * 8));
    cs_sha256_update(ctx, pad, pad_len + 8);
    for (i = 0; i < 8; i++)
    {
        out[i * 4] = (uint8_t)(ctx->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(ctx->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(ctx->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)ctx->h[i];
    }
}

void cs_sha256(const void *data, size_t len, uint8_t out[32])
{
    cs_sha256_ctx_t ctx;

    cs_sha256_init(&ctx);
    cs_sha256_update(&ctx, data, len);
    cs_sha256_final(&ctx, out);
}

void cs_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *data,
                    size_t len, uint8_t out[32])
{
    uint8_t k[64];
    uint8_t pad[64];
    uint8_t inner[32];
    cs_sha256_ctx_t ctx;
    size_t i;

    memset(k, 0, sizeof(k));
    if (key_len > 64)
        cs_sha256(key, key_len, k);
    else
        memcpy(k, key, key_len);
    for (i = 0; i < 64; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x36);
    cs_sha256_init(&ctx);
    cs_sha256_update(&ctx, pad, 64);
    cs_sha256_update(&ctx, data, len);
    cs_sha256_final(&ctx, inner);
    for (i = 0; i < 64; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x5c);
    cs_sha256_init(&ctx);
    cs_sha256_update(&ctx, pad, 64);
    cs_sha256_update(&ctx, inner, 32);
    cs_sha256_final(&ctx, out);
}

void cs_tls12_prf(const uint8_t *secret, size_t secret_len, const char *label,
                  const uint8_t *seed, size_t seed_len, uint8_t *out,
                  size_t out_len)
{
    uint8_t labelseed[256];
    uint8_t a[32];
    uint8_t tmp[32];
    size_t llen = strlen(label);
    size_t n = 0;
    size_t pos = 0;

    if (llen + seed_len + 1 > sizeof(labelseed))
        return;
    memcpy(labelseed, label, llen);
    n = llen;
    memcpy(labelseed + n, seed, seed_len);
    n += seed_len;
    cs_hmac_sha256(secret, secret_len, labelseed, n, a);
    while (pos < out_len)
    {
        uint8_t data[256 + 32];
        size_t take;

        memcpy(data, a, 32);
        memcpy(data + 32, labelseed, n);
        cs_hmac_sha256(secret, secret_len, data, 32 + n, tmp);
        take = out_len - pos;
        if (take > 32)
            take = 32;
        memcpy(out + pos, tmp, take);
        pos += take;
        cs_hmac_sha256(secret, secret_len, a, 32, a);
    }
}

/* ======================= AES-128 ======================= */
static const uint8_t aes_sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b,
    0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0,
    0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26,
    0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2,
    0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0,
    0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed,
    0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f,
    0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5,
    0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec,
    0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14,
    0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c,
    0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d,
    0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f,
    0x4b, 0xbd, 0x8b, 0x8a, 0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e,
    0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f,
    0xb0, 0x54, 0xbb, 0x16};

static const uint8_t aes_rcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10,
                                     0x20, 0x40, 0x80, 0x1b, 0x36};

static uint8_t aes_xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0));
}

static void aes128_expand(const uint8_t key[16], uint8_t rk[176])
{
    int i;

    memcpy(rk, key, 16);
    for (i = 16; i < 176; i += 4)
    {
        uint8_t t[4];

        memcpy(t, rk + i - 4, 4);
        if (i % 16 == 0)
        {
            uint8_t tmp = t[0];

            t[0] = (uint8_t)(aes_sbox[t[1]] ^ aes_rcon[i / 16 - 1]);
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[tmp];
        }
        rk[i] = (uint8_t)(rk[i - 16] ^ t[0]);
        rk[i + 1] = (uint8_t)(rk[i - 15] ^ t[1]);
        rk[i + 2] = (uint8_t)(rk[i - 14] ^ t[2]);
        rk[i + 3] = (uint8_t)(rk[i - 13] ^ t[3]);
    }
}

static void aes128_encrypt_block(const uint8_t rk[176], const uint8_t in[16],
                                 uint8_t out[16])
{
    uint8_t s[16];
    int r, i;

    for (i = 0; i < 16; i++)
        s[i] = (uint8_t)(in[i] ^ rk[i]);
    for (r = 1; r <= 10; r++)
    {
        uint8_t t[16];

        for (i = 0; i < 16; i++)
            t[i] = aes_sbox[s[i]];
        /* ShiftRows: 列主序 4x4 */
        s[0] = t[0];
        s[1] = t[5];
        s[2] = t[10];
        s[3] = t[15];
        s[4] = t[4];
        s[5] = t[9];
        s[6] = t[14];
        s[7] = t[3];
        s[8] = t[8];
        s[9] = t[13];
        s[10] = t[2];
        s[11] = t[7];
        s[12] = t[12];
        s[13] = t[1];
        s[14] = t[6];
        s[15] = t[11];
        if (r != 10)
        {
            for (i = 0; i < 4; i++)
            {
                uint8_t a0 = s[i * 4];
                uint8_t a1 = s[i * 4 + 1];
                uint8_t a2 = s[i * 4 + 2];
                uint8_t a3 = s[i * 4 + 3];
                uint8_t x = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);

                s[i * 4] ^= (uint8_t)(x ^ aes_xtime((uint8_t)(a0 ^ a1)));
                s[i * 4 + 1] ^=
                    (uint8_t)(x ^ aes_xtime((uint8_t)(a1 ^ a2)));
                s[i * 4 + 2] ^=
                    (uint8_t)(x ^ aes_xtime((uint8_t)(a2 ^ a3)));
                s[i * 4 + 3] ^=
                    (uint8_t)(x ^ aes_xtime((uint8_t)(a3 ^ a0)));
            }
        }
        for (i = 0; i < 16; i++)
            s[i] ^= rk[r * 16 + i];
    }
    memcpy(out, s, 16);
}

/* ======================= AES-128-GCM ======================= */
static void ghash_mul(uint8_t x[16], const uint8_t h[16])
{
    uint8_t z[16];
    uint8_t v[16];
    int i, j;

    memset(z, 0, 16);
    memcpy(v, h, 16);
    for (i = 0; i < 128; i++)
    {
        if ((x[i >> 3] >> (7 - (i & 7))) & 1u)
            for (j = 0; j < 16; j++)
                z[j] ^= v[j];
        {
            int lsb = v[15] & 1;
            int k;

            for (k = 15; k > 0; k--)
                v[k] = (uint8_t)((v[k] >> 1) | ((v[k - 1] & 1) << 7));
            v[0] >>= 1;
            if (lsb)
                v[0] ^= 0xe1;
        }
    }
    memcpy(x, z, 16);
}

static void ghash_add(uint8_t y[16], const uint8_t h[16],
                      const uint8_t *data, size_t len)
{
    while (len > 0)
    {
        uint8_t blk[16];
        size_t take = len > 16 ? 16 : len;
        int i;

        memset(blk, 0, sizeof(blk));
        memcpy(blk, data, take);
        for (i = 0; i < 16; i++)
            y[i] ^= blk[i];
        ghash_mul(y, h);
        data += take;
        len -= take;
    }
}

static void inc32(uint8_t ctr[16])
{
    uint32_t v = ((uint32_t)ctr[12] << 24) | ((uint32_t)ctr[13] << 16) |
                 ((uint32_t)ctr[14] << 8) | (uint32_t)ctr[15];
    v++;
    ctr[12] = (uint8_t)(v >> 24);
    ctr[13] = (uint8_t)(v >> 16);
    ctr[14] = (uint8_t)(v >> 8);
    ctr[15] = (uint8_t)v;
}

static void gcm_crypt(const uint8_t rk[176], const uint8_t j0[16],
                      const uint8_t *in, uint8_t *out, size_t len)
{
    uint8_t ctr[16];
    uint8_t ks[16];
    size_t off = 0;

    memcpy(ctr, j0, 16);
    while (off < len)
    {
        size_t take = len - off > 16 ? 16 : len - off;
        size_t i;

        inc32(ctr);
        aes128_encrypt_block(rk, ctr, ks);
        for (i = 0; i < take; i++)
            out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
        off += take;
    }
}

static void gcm_tag(const uint8_t rk[176], const uint8_t j0[16],
                    const uint8_t h[16], const uint8_t *aad, size_t aad_len,
                    const uint8_t *ct, size_t ct_len, uint8_t tag[16])
{
    uint8_t y[16];
    uint8_t lens[16];
    uint8_t e0[16];
    uint64_t ab = (uint64_t)aad_len * 8u;
    uint64_t cb = (uint64_t)ct_len * 8u;
    int i;

    memset(y, 0, sizeof(y));
    ghash_add(y, h, aad, aad_len);
    ghash_add(y, h, ct, ct_len);
    for (i = 0; i < 8; i++)
    {
        lens[i] = (uint8_t)(ab >> (56 - i * 8));
        lens[8 + i] = (uint8_t)(cb >> (56 - i * 8));
    }
    ghash_add(y, h, lens, 16);
    aes128_encrypt_block(rk, j0, e0);
    for (i = 0; i < 16; i++)
        tag[i] = (uint8_t)(y[i] ^ e0[i]);
}

static void gcm_setup(const uint8_t key[16], const uint8_t iv[12],
                      uint8_t rk[176], uint8_t h[16], uint8_t j0[16])
{
    uint8_t zero[16];

    aes128_expand(key, rk);
    memset(zero, 0, sizeof(zero));
    aes128_encrypt_block(rk, zero, h);
    memcpy(j0, iv, 12);
    j0[12] = 0;
    j0[13] = 0;
    j0[14] = 0;
    j0[15] = 1;
}

int cs_aes128_gcm_seal(const uint8_t key[16], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len, const uint8_t *in,
                       size_t in_len, uint8_t *out, uint8_t tag[16])
{
    uint8_t rk[176], h[16], j0[16];

    gcm_setup(key, iv, rk, h, j0);
    gcm_crypt(rk, j0, in, out, in_len);
    gcm_tag(rk, j0, h, aad, aad_len, out, in_len, tag);
    return 0;
}

int cs_aes128_gcm_open(const uint8_t key[16], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len, const uint8_t *in,
                       size_t in_len, const uint8_t tag[16], uint8_t *out)
{
    uint8_t rk[176], h[16], j0[16], want[16];
    uint8_t diff = 0;
    int i;

    gcm_setup(key, iv, rk, h, j0);
    gcm_tag(rk, j0, h, aad, aad_len, in, in_len, want);
    for (i = 0; i < 16; i++)
        diff |= (uint8_t)(want[i] ^ tag[i]);
    if (diff != 0)
        return -1;
    gcm_crypt(rk, j0, in, out, in_len);
    return 0;
}

/* ======================= X25519 (TweetNaCl 风格) ======================= */
typedef long long gf_t[16];

static void gf_car(gf_t o)
{
    int i;
    long long c;

    for (i = 0; i < 16; i++)
    {
        o[i] += (1LL << 16);
        c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void gf_sel(gf_t p, gf_t q, int b)
{
    long long t, c, i;

    c = ~(b - 1);
    for (i = 0; i < 16; i++)
    {
        t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void gf_pack(uint8_t o[32], const gf_t n)
{
    int i, j, b;
    gf_t m, t;

    for (i = 0; i < 16; i++)
        t[i] = n[i];
    gf_car(t);
    gf_car(t);
    gf_car(t);
    for (j = 0; j < 2; j++)
    {
        m[0] = t[0] - 0xffed;
        for (i = 1; i < 15; i++)
        {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        gf_sel(t, m, 1 - b);
    }
    for (i = 0; i < 16; i++)
    {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void gf_unpack(gf_t o, const uint8_t n[32])
{
    int i;

    for (i = 0; i < 16; i++)
        o[i] = (long long)n[2 * i] + ((long long)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void gf_add(gf_t o, const gf_t a, const gf_t b)
{
    int i;

    for (i = 0; i < 16; i++)
        o[i] = a[i] + b[i];
}

static void gf_sub(gf_t o, const gf_t a, const gf_t b)
{
    int i;

    for (i = 0; i < 16; i++)
        o[i] = a[i] - b[i];
}

static void gf_mul(gf_t o, const gf_t a, const gf_t b)
{
    long long t[31];
    int i, j;

    for (i = 0; i < 31; i++)
        t[i] = 0;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 16; j++)
            t[i + j] += a[i] * b[j];
    for (i = 0; i < 15; i++)
        t[i] += 38 * t[i + 16];
    for (i = 0; i < 16; i++)
        o[i] = t[i];
    gf_car(o);
    gf_car(o);
}

static void gf_sq(gf_t o, const gf_t a)
{
    gf_mul(o, a, a);
}

static void gf_inv(gf_t o, const gf_t i)
{
    gf_t c;
    int a;

    for (a = 0; a < 16; a++)
        c[a] = i[a];
    for (a = 253; a >= 0; a--)
    {
        gf_sq(c, c);
        if (a != 2 && a != 4)
            gf_mul(c, c, i);
    }
    for (a = 0; a < 16; a++)
        o[a] = c[a];
}

int cs_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t u[32])
{
    static const gf_t a24 = {0xDB41, 1};
    uint8_t z[32];
    gf_t x, a, b, c, d, e, f;
    int i;
    long long r;

    memcpy(z, scalar, 32);
    z[31] = (uint8_t)((z[31] & 127) | 64);
    z[0] &= 248;
    gf_unpack(x, u);
    for (i = 0; i < 16; i++)
    {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (i = 254; i >= 0; i--)
    {
        r = (z[i >> 3] >> (i & 7)) & 1;
        gf_sel(a, b, (int)r);
        gf_sel(c, d, (int)r);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_add(c, b, d);
        gf_sub(b, b, d);
        gf_sq(d, e);
        gf_sq(f, a);
        gf_mul(a, c, a);
        gf_mul(c, b, e);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_sq(b, a);
        gf_sub(c, d, f);
        gf_mul(a, c, a24);
        gf_add(a, a, d);
        gf_mul(c, c, a);
        gf_mul(a, d, f);
        gf_mul(d, b, x);
        gf_sq(b, e);
        gf_sel(a, b, (int)r);
        gf_sel(c, d, (int)r);
    }
    gf_inv(c, c);
    gf_mul(a, a, c);
    gf_pack(out, a);
    return 0;
}

int cs_x25519_public(uint8_t out[32], const uint8_t scalar[32])
{
    static const uint8_t base[32] = {9};

    return cs_x25519(out, scalar, base);
}

/* ======================= 随机数 ======================= */
static uint64_t splitmix64(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static int cpu_has_rdrand(void)
{
    static int cached = -1;

    if (cached < 0)
    {
        uint32_t eax, ebx, ecx, edx;

        __asm__ volatile("cpuid"
                         : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(1u));
        (void)ebx;
        (void)edx;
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

int cs_random_bytes(void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    uint64_t state;
    struct timespec ts;
    uint64_t tsc;
    uint64_t x;
    size_t off = 0;

    __asm__ volatile("rdtsc" : "=A"(tsc));
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    state = (uint64_t)wall_time() ^ (uint64_t)ts.tv_sec ^
            ((uint64_t)ts.tv_nsec << 17) ^ (tsc * 0x9e3779b97f4a7c15ULL) ^
            (uint64_t)(uintptr_t)&state;
    state ^= state >> 33;
    state *= 0xff51afd7ed558ccdULL;
    state ^= state >> 33;

    if (cpu_has_rdrand())
    {
        while (off < len)
        {
            int tries;
            int got = 0;

            for (tries = 0; tries < 10; tries++)
            {
                if (rdrand64(&x))
                {
                    got = 1;
                    break;
                }
            }
            if (!got)
                break;
            {
                size_t take = len - off > 8 ? 8 : len - off;
                size_t i;

                for (i = 0; i < take; i++)
                    p[off + i] = (uint8_t)(x >> (i * 8));
                off += take;
            }
        }
    }
    while (off < len)
    {
        x = splitmix64(&state);
        {
            size_t take = len - off > 8 ? 8 : len - off;
            size_t i;

            for (i = 0; i < take; i++)
                p[off + i] = (uint8_t)(x >> (i * 8));
            off += take;
        }
    }
    return 0;
}