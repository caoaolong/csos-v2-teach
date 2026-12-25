#include <x509.h>
#include <crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ======================= DER 解析 ======================= */
typedef struct
{
    const uint8_t *raw;
    size_t raw_len;
    const uint8_t *val;
    size_t len;
    uint8_t tag;
} der_tlv_t;

static int der_next(const uint8_t **pp, const uint8_t *end, der_tlv_t *out)
{
    const uint8_t *p = *pp;
    const uint8_t *start = p;
    uint8_t tag;
    size_t len;

    if (p >= end)
        return -1;
    tag = *p++;
    if ((tag & 0x1f) == 0x1f)
        return -1;
    if (p >= end)
        return -1;
    len = *p++;
    if (len & 0x80u)
    {
        size_t n = len & 0x7fu;
        size_t i;

        if (n == 0 || n > 4 || (size_t)(end - p) < n)
            return -1;
        len = 0;
        for (i = 0; i < n; i++)
            len = (len << 8) | *p++;
    }
    if ((size_t)(end - p) < len)
        return -1;
    out->raw = start;
    out->raw_len = (size_t)(p + len - start);
    out->tag = tag;
    out->val = p;
    out->len = len;
    *pp = p + len;
    return 0;
}

static int der_enter(const der_tlv_t *t, const uint8_t **pp,
                     const uint8_t **end)
{
    if ((t->tag & 0xe0) != 0x20)
        return -1;
    *pp = t->val;
    *end = t->val + t->len;
    return 0;
}

static int oid_eq(const uint8_t *p, size_t len, const uint8_t *oid,
                  size_t oid_len)
{
    return len == oid_len && memcmp(p, oid, oid_len) == 0;
}

static const uint8_t oid_rsa_enc[] = {0x2a, 0x86, 0x48, 0x86, 0xf7,
                                      0x0d, 0x01, 0x01, 0x01};
static const uint8_t oid_sha256_rsa[] = {0x2a, 0x86, 0x48, 0x86, 0xf7,
                                         0x0d, 0x01, 0x01, 0x0b};
static const uint8_t oid_sha384_rsa[] = {0x2a, 0x86, 0x48, 0x86, 0xf7,
                                         0x0d, 0x01, 0x01, 0x0c};
static const uint8_t oid_cn[] = {0x55, 0x04, 0x03};
static const uint8_t oid_san[] = {0x55, 0x1d, 0x11};

static int64_t days_from_civil(int y, int m, int d)
{
    long era;
    int yoe, doy, doe;

    y -= m <= 2 ? 1 : 0;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (int)(y - era * 400);
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static int parse_2digits(const char *p, int *out)
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9')
        return -1;
    *out = (p[0] - '0') * 10 + (p[1] - '0');
    return 0;
}

static int parse_time_tlv(const der_tlv_t *t, int64_t *out)
{
    int y, mo, d, hh, mm, ss;
    const char *s = (const char *)t->val;
    size_t n = t->len;

    if (t->tag == 0x17 && n >= 13 && s[n - 1] == 'Z')
    {
        if (parse_2digits(s, &y) || parse_2digits(s + 2, &mo) ||
            parse_2digits(s + 4, &d) || parse_2digits(s + 6, &hh) ||
            parse_2digits(s + 8, &mm) || parse_2digits(s + 10, &ss))
            return -1;
        y += y >= 50 ? 1900 : 2000;
    }
    else if (t->tag == 0x18 && n >= 15 && s[n - 1] == 'Z')
    {
        y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 +
            (s[3] - '0');
        if (parse_2digits(s + 4, &mo) || parse_2digits(s + 6, &d) ||
            parse_2digits(s + 8, &hh) || parse_2digits(s + 10, &mm) ||
            parse_2digits(s + 12, &ss))
            return -1;
    }
    else
        return -1;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || hh > 23 || mm > 59 ||
        ss > 60)
        return -1;
    *out = days_from_civil(y, mo, d) * 86400 + hh * 3600 + mm * 60 + ss;
    return 0;
}

static void store_cn(const der_tlv_t *subject, cs_x509_cert_t *out)
{
    const uint8_t *p = subject->val;
    const uint8_t *end = subject->val + subject->len;
    der_tlv_t rdn;

    while (p < end && der_next(&p, end, &rdn) == 0)
    {
        const uint8_t *sp = rdn.val;
        const uint8_t *send = rdn.val + rdn.len;
        der_tlv_t atv;

        while (sp < send && der_next(&sp, send, &atv) == 0)
        {
            const uint8_t *ap = atv.val;
            const uint8_t *aend = atv.val + atv.len;
            der_tlv_t oid, val;

            if (der_next(&ap, aend, &oid) != 0 ||
                der_next(&ap, aend, &val) != 0)
                continue;
            if (oid_eq(oid.val, oid.len, oid_cn, sizeof(oid_cn)) &&
                out->cn_len == 0 && val.len < sizeof(out->cn))
            {
                memcpy(out->cn, val.val, val.len);
                out->cn[val.len] = '\0';
                out->cn_len = val.len;
            }
        }
    }
}

static void parse_extensions(const der_tlv_t *exts, cs_x509_cert_t *out)
{
    const uint8_t *p = exts->val;
    const uint8_t *end = exts->val + exts->len;
    der_tlv_t ext;

    while (p < end && der_next(&p, end, &ext) == 0)
    {
        const uint8_t *ep = ext.val;
        const uint8_t *eend = ext.val + ext.len;
        der_tlv_t oid, f;

        if (der_next(&ep, eend, &oid) != 0 || oid.tag != 0x06)
            continue;
        if (ep < eend && *ep == 0x01)
        {
            if (der_next(&ep, eend, &f) != 0)
                continue;
        }
        if (der_next(&ep, eend, &f) != 0 || f.tag != 0x04)
            continue;
        if (oid_eq(oid.val, oid.len, oid_san, sizeof(oid_san)))
        {
            out->san = f.val;
            out->san_len = f.len;
        }
    }
}

int cs_x509_parse(const uint8_t *der, size_t len, cs_x509_cert_t *out)
{
    const uint8_t *p = der;
    const uint8_t *end = der + len;
    der_tlv_t outer, tbs, sigalg, sigval;
    const uint8_t *tp, *tend;
    der_tlv_t f;

    memset(out, 0, sizeof(*out));
    if (der_next(&p, end, &outer) != 0 || outer.tag != 0x30)
        return -1;
    p = outer.val;
    end = outer.val + outer.len;
    if (der_next(&p, end, &tbs) != 0 || tbs.tag != 0x30)
        return -1;
    if (der_next(&p, end, &sigalg) != 0 || sigalg.tag != 0x30)
        return -1;
    if (der_next(&p, end, &sigval) != 0 || sigval.tag != 0x03 ||
        sigval.len < 2 || sigval.val[0] != 0)
        return -1;
    {
        const uint8_t *sp = sigalg.val;
        der_tlv_t alg;

        if (der_next(&sp, sigalg.val + sigalg.len, &alg) != 0 ||
            (!oid_eq(alg.val, alg.len, oid_sha256_rsa,
                     sizeof(oid_sha256_rsa)) &&
             !oid_eq(alg.val, alg.len, oid_sha384_rsa,
                     sizeof(oid_sha384_rsa))))
            return -1;
    }

    tp = tbs.val;
    tend = tbs.val + tbs.len;
    if (tp < tend && *tp == 0xa0)
    {
        if (der_next(&tp, tend, &f) != 0)
            return -1;
    }
    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x02) /* serial */
        return -1;
    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x30) /* signature */
        return -1;
    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x30 ||
        f.raw_len > sizeof(out->issuer))
        return -1;
    memcpy(out->issuer, f.raw, f.raw_len);
    out->issuer_len = f.raw_len;

    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x30) /* validity */
        return -1;
    {
        const uint8_t *vp = f.val;
        const uint8_t *vend = f.val + f.len;
        der_tlv_t nb, na;

        if (der_next(&vp, vend, &nb) != 0 ||
            der_next(&vp, vend, &na) != 0)
            return -1;
        if (parse_time_tlv(&nb, &out->not_before) != 0 ||
            parse_time_tlv(&na, &out->not_after) != 0)
            return -1;
    }

    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x30 ||
        f.raw_len > sizeof(out->subject))
        return -1;
    memcpy(out->subject, f.raw, f.raw_len);
    out->subject_len = f.raw_len;
    store_cn(&f, out);

    if (der_next(&tp, tend, &f) != 0 || f.tag != 0x30) /* SPKI */
        return -1;
    {
        const uint8_t *sp = f.val;
        const uint8_t *send = f.val + f.len;
        der_tlv_t alg, bits, rsa, ni, ei;
        const uint8_t *rp;
        const uint8_t *rend;

        if (der_next(&sp, send, &alg) != 0 || alg.tag != 0x30 ||
            der_next(&sp, send, &bits) != 0 || bits.tag != 0x03 ||
            bits.len < 2 || bits.val[0] != 0)
            return -1;
        {
            const uint8_t *ap = alg.val;
            der_tlv_t oid;

            if (der_next(&ap, alg.val + alg.len, &oid) != 0 ||
                !oid_eq(oid.val, oid.len, oid_rsa_enc, sizeof(oid_rsa_enc)))
                return -1;
        }
        rp = bits.val + 1;
        rend = bits.val + bits.len;
        if (der_next(&rp, rend, &rsa) != 0 || rsa.tag != 0x30)
            return -1;
        rp = rsa.val;
        rend = rsa.val + rsa.len;
        if (der_next(&rp, rend, &ni) != 0 || ni.tag != 0x02 ||
            der_next(&rp, rend, &ei) != 0 || ei.tag != 0x02)
            return -1;
        while (ni.len > 1 && ni.val[0] == 0)
        {
            ni.val++;
            ni.len--;
        }
        if (ni.len > sizeof(out->n))
            return -1;
        memcpy(out->n, ni.val, ni.len);
        out->n_len = ni.len;
        {
            size_t i = 0;
            uint32_t e = 0;

            while (i < ei.len && ei.val[i] == 0)
                i++;
            if (ei.len - i == 0 || ei.len - i > 4)
                return -1;
            for (; i < ei.len; i++)
                e = (e << 8) | ei.val[i];
            out->e = e;
        }
    }

    while (tp < tend)
    {
        if (der_next(&tp, tend, &f) != 0)
            break;
        if (f.tag == 0xa3 && f.len > 0)
        {
            const uint8_t *ep = f.val;
            const uint8_t *eend = f.val + f.len;
            der_tlv_t seq;

            if (der_next(&ep, eend, &seq) == 0 && seq.tag == 0x30)
                parse_extensions(&seq, out);
        }
    }
    if (out->n_len == 0 || out->e == 0)
        return -1;
    return 0;
}

/* ======================= 大整数 / RSA ======================= */
#define BN_WORDS 128

typedef struct
{
    uint32_t w[BN_WORDS];
    int n;
} bn_t;

static void bn_zero(bn_t *a)
{
    memset(a->w, 0, sizeof(a->w));
    a->n = 1;
}

static void bn_trim(bn_t *a)
{
    while (a->n > 1 && a->w[a->n - 1] == 0)
        a->n--;
}

static void bn_from_be(bn_t *a, const uint8_t *p, size_t len)
{
    size_t i;

    bn_zero(a);
    while (len > 0 && *p == 0)
    {
        p++;
        len--;
    }
    if (len == 0)
        return;
    if (len > BN_WORDS * 4)
        len = BN_WORDS * 4;
    a->n = (int)((len + 3) / 4);
    for (i = 0; i < len; i++)
    {
        size_t pos = len - 1 - i;

        a->w[i / 4] |= (uint32_t)p[pos] << ((i % 4) * 8);
    }
}

static int bn_cmp(const bn_t *a, const bn_t *b)
{
    int i;

    if (a->n != b->n)
        return a->n > b->n ? 1 : -1;
    for (i = a->n - 1; i >= 0; i--)
    {
        if (a->w[i] != b->w[i])
            return a->w[i] > b->w[i] ? 1 : -1;
    }
    return 0;
}

static void bn_mul_full(uint32_t r[BN_WORDS * 2], const bn_t *a, const bn_t *b)
{
    int i, j;

    memset(r, 0, sizeof(uint32_t) * BN_WORDS * 2);
    for (i = 0; i < a->n; i++)
    {
        uint64_t carry = 0;

        for (j = 0; j < b->n; j++)
        {
            uint64_t cur = (uint64_t)a->w[i] * b->w[j] + r[i + j] + carry;

            r[i + j] = (uint32_t)cur;
            carry = cur >> 32;
        }
        r[i + b->n] += (uint32_t)carry;
    }
}

static void bn_mod_words(bn_t *out, const uint32_t *num, int num_words,
                         const bn_t *mod)
{
    uint32_t rem[BN_WORDS + 1];
    int bits = num_words * 32;
    int i;

    memset(rem, 0, sizeof(rem));
    for (i = bits - 1; i >= 0; i--)
    {
        uint32_t carry = 0;
        int j;
        int ge;
        uint64_t borrow = 0;

        for (j = 0; j <= mod->n; j++)
        {
            uint32_t nc = rem[j] >> 31;

            rem[j] = (rem[j] << 1) | carry;
            carry = nc;
        }
        rem[0] |= (num[i >> 5] >> (i & 31)) & 1u;
        ge = rem[mod->n] != 0;
        if (!ge)
        {
            ge = 1;
            for (j = mod->n - 1; j >= 0; j--)
            {
                if (rem[j] != mod->w[j])
                {
                    ge = rem[j] > mod->w[j];
                    break;
                }
            }
        }
        if (ge)
        {
            for (j = 0; j < mod->n; j++)
            {
                uint64_t bi = (uint64_t)mod->w[j] + borrow;

                if (rem[j] >= bi)
                {
                    rem[j] = (uint32_t)(rem[j] - bi);
                    borrow = 0;
                }
                else
                {
                    rem[j] = (uint32_t)((1ULL << 32) + rem[j] - bi);
                    borrow = 1;
                }
            }
            for (j = mod->n; borrow && j <= mod->n; j++)
            {
                if (rem[j] >= borrow)
                {
                    rem[j] -= (uint32_t)borrow;
                    borrow = 0;
                }
                else
                {
                    rem[j] = 0xffffffffu;
                    borrow = 1;
                }
            }
        }
    }
    bn_zero(out);
    out->n = mod->n;
    for (i = 0; i < mod->n; i++)
        out->w[i] = rem[i];
    bn_trim(out);
}

static void bn_mod_mul(bn_t *out, const bn_t *a, const bn_t *b,
                       const bn_t *mod)
{
    uint32_t prod[BN_WORDS * 2];
    int nw;

    bn_mul_full(prod, a, b);
    nw = (a->n > b->n ? a->n : b->n) * 2;
    if (nw > BN_WORDS * 2)
        nw = BN_WORDS * 2;
    bn_mod_words(out, prod, nw, mod);
}

static int bn_modexp(bn_t *out, const bn_t *base_in, uint32_t exp,
                     const bn_t *mod)
{
    bn_t base = *base_in;
    bn_t result;
    int bit;

    if (bn_cmp(&base, mod) >= 0)
    {
        /* 签名值必须小于模数 */
        return -1;
    }
    bn_zero(&result);
    result.w[0] = 1;
    bit = 31;
    while (bit > 0 && ((exp >> bit) & 1u) == 0)
        bit--;
    for (; bit >= 0; bit--)
    {
        bn_mod_mul(&result, &result, &result, mod);
        if ((exp >> bit) & 1u)
            bn_mod_mul(&result, &result, &base, mod);
    }
    *out = result;
    return 0;
}

int cs_x509_rsa_verify_sha256(const cs_x509_cert_t *cert, const uint8_t *msg,
                              size_t msg_len, const uint8_t *sig,
                              size_t sig_len)
{
    static const uint8_t prefix[] = {
        0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65,
        0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20};
    uint8_t digest[32];
    uint8_t em[520];
    bn_t n, s, m;
    size_t k = cert->n_len;
    size_t i;
    size_t idx;

    if (k == 0 || k > sizeof(em) || sig_len != k)
        return -1;
    bn_from_be(&n, cert->n, cert->n_len);
    bn_from_be(&s, sig, sig_len);
    if (bn_modexp(&m, &s, cert->e, &n) != 0)
        return -1;
    for (i = 0; i < k; i++)
    {
        size_t pos = k - 1 - i;

        em[i] = (pos / 4 < (size_t)m.n)
                    ? (uint8_t)(m.w[pos / 4] >> ((pos % 4) * 8))
                    : 0;
    }
    if (em[0] != 0 || em[1] != 1)
        return -1;
    idx = 2;
    while (idx < k && em[idx] == 0xff)
        idx++;
    if (idx - 2 < 8 || idx >= k || em[idx] != 0)
        return -1;
    idx++;
    if (k - idx != sizeof(prefix) + 32)
        return -1;
    if (memcmp(em + idx, prefix, sizeof(prefix)) != 0)
        return -1;
    cs_sha256(msg, msg_len, digest);
    if (memcmp(em + idx + sizeof(prefix), digest, 32) != 0)
        return -1;
    return 0;
}

/* ======================= 主机名与证书链 ======================= */
static char lower_char(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int hostname_match_one(const char *pat, size_t plen, const char *host)
{
    size_t hlen = strlen(host);
    size_t i;

    if (plen == 0)
        return 0;
    if (plen > 2 && pat[0] == '*' && pat[1] == '.')
    {
        size_t slen = plen - 1;
        size_t first_dot = 0;

        while (first_dot < hlen && host[first_dot] != '.')
            first_dot++;
        if (first_dot == hlen || hlen - first_dot != slen)
            return 0;
        for (i = 0; i < slen; i++)
        {
            if (lower_char(host[first_dot + i]) != lower_char(pat[1 + i]))
                return 0;
        }
        return 1;
    }
    if (hlen != plen)
        return 0;
    for (i = 0; i < plen; i++)
    {
        if (lower_char(host[i]) != lower_char(pat[i]))
            return 0;
    }
    return 1;
}

static int hostname_match(const cs_x509_cert_t *cert, const char *host)
{
    if (cert->san_len > 0)
    {
        const uint8_t *p = cert->san;
        const uint8_t *end = cert->san + cert->san_len;
        der_tlv_t seq;

        if (der_next(&p, end, &seq) == 0 && seq.tag == 0x30)
        {
            const uint8_t *gp = seq.val;
            const uint8_t *gend = seq.val + seq.len;
            der_tlv_t gn;

            while (gp < gend && der_next(&gp, gend, &gn) == 0)
            {
                if (gn.tag == 0x82 &&
                    hostname_match_one((const char *)gn.val, gn.len, host))
                    return 0;
            }
        }
        return -1;
    }
    if (cert->cn_len > 0 &&
        hostname_match_one((const char *)cert->cn, cert->cn_len, host))
        return 0;
    return -1;
}

static int base64_val(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

static int load_pem_file(const char *path, uint8_t ***ders, size_t **lens,
                         int *count)
{
    FILE *f;
    char *text;
    size_t cap = 65536;
    size_t n = 0;
    long r;
    static const char begin_m[] = "-----BEGIN CERTIFICATE-----";
    static const char end_m[] = "-----END CERTIFICATE-----";
    const char *p;
    int max = 64;

    *ders = NULL;
    *lens = NULL;
    *count = 0;
    f = fopen(path, "rb");
    if (f == NULL)
        return -1;
    text = (char *)malloc(cap + 1);
    if (text == NULL)
    {
        fclose(f);
        return -1;
    }
    while ((r = (long)fread(text + n, 1, cap - n, f)) > 0)
    {
        n += (size_t)r;
        if (n == cap)
            break;
    }
    fclose(f);
    text[n] = '\0';
    *ders = (uint8_t **)calloc((size_t)max, sizeof(uint8_t *));
    *lens = (size_t *)calloc((size_t)max, sizeof(size_t));
    if (*ders == NULL || *lens == NULL)
    {
        free(text);
        return -1;
    }
    p = text;
    while (*count < max)
    {
        const char *b = strstr(p, begin_m);
        const char *e;
        const char *q;
        uint8_t *der;
        size_t dcap = 8192;
        size_t dn = 0;
        int val = 0;
        int nbits = 0;
        uint32_t acc = 0;

        if (b == NULL)
            break;
        b += strlen(begin_m);
        e = strstr(b, end_m);
        if (e == NULL)
            break;
        der = (uint8_t *)malloc(dcap);
        if (der == NULL)
            break;
        for (q = b; q < e; q++)
        {
            int v;
            char c = *q;

            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                continue;
            v = base64_val((unsigned char)c);
            if (v < 0)
                continue;
            acc = (acc << 6) | (uint32_t)v;
            nbits += 6;
            if (nbits >= 8)
            {
                nbits -= 8;
                if (dn < dcap)
                    der[dn++] = (uint8_t)(acc >> nbits);
            }
        }
        (*ders)[*count] = der;
        (*lens)[*count] = dn;
        (*count)++;
        p = e + strlen(end_m);
    }
    free(text);
    return *count > 0 ? 0 : -1;
}

static void free_pem_file(uint8_t **ders, size_t *lens, int count)
{
    int i;

    for (i = 0; i < count; i++)
        free(ders[i]);
    free(ders);
    free(lens);
}

static int verify_signed_by(const uint8_t *child_der, size_t child_len,
                            const uint8_t *issuer_der, size_t issuer_len)
{
    const uint8_t *p = child_der;
    const uint8_t *end = child_der + child_len;
    der_tlv_t outer, tbs, sigalg, sigval;
    const uint8_t *sp;
    cs_x509_cert_t issuer;

    if (der_next(&p, end, &outer) != 0 || outer.tag != 0x30)
        return -1;
    p = outer.val;
    end = outer.val + outer.len;
    if (der_next(&p, end, &tbs) != 0 || tbs.tag != 0x30 ||
        der_next(&p, end, &sigalg) != 0 || sigalg.tag != 0x30 ||
        der_next(&p, end, &sigval) != 0 || sigval.tag != 0x03 ||
        sigval.len < 2 || sigval.val[0] != 0)
        return -1;
    sp = sigalg.val;
    {
        der_tlv_t alg;

        if (der_next(&sp, sigalg.val + sigalg.len, &alg) != 0 ||
            !oid_eq(alg.val, alg.len, oid_sha256_rsa,
                    sizeof(oid_sha256_rsa)))
            return -1;
    }
    if (cs_x509_parse(issuer_der, issuer_len, &issuer) != 0)
        return -1;
    return cs_x509_rsa_verify_sha256(&issuer, tbs.raw, tbs.raw_len,
                                     sigval.val + 1, sigval.len - 1);
}

int cs_x509_verify_chain(const uint8_t *const *ders, const size_t *lens,
                         int count, const char *hostname, int64_t now,
                         cs_x509_cert_t *leaf_out)
{
    uint8_t **roots = NULL;
    size_t *root_lens = NULL;
    int nroots = 0;
    cs_x509_cert_t leaf;
    const uint8_t *cur_der;
    size_t cur_len;
    const char *ca_file;
    int depth;

    if (count <= 0 || ders == NULL || lens == NULL)
        return -1;
    if (cs_x509_parse(ders[0], lens[0], &leaf) != 0)
        return -1;
    if (leaf.not_before > now || leaf.not_after < now)
        return -1;
    if (hostname != NULL && hostname_match(&leaf, hostname) != 0)
        return -1;
    ca_file = getenv("SSL_CERT_FILE");
    if (ca_file == NULL || ca_file[0] == '\0')
        ca_file = CSOS_X509_CA_FILE;
    if (load_pem_file(ca_file, &roots, &root_lens, &nroots) != 0)
        return -1;

    cur_der = ders[0];
    cur_len = lens[0];
    for (depth = 0; depth < count + 2; depth++)
    {
        cs_x509_cert_t cur;
        int i;
        int matched = 0;

        if (cs_x509_parse(cur_der, cur_len, &cur) != 0)
            break;
        for (i = 0; i < nroots; i++)
        {
            cs_x509_cert_t root;

            if (cs_x509_parse(roots[i], root_lens[i], &root) != 0)
                continue;
            if (root.subject_len == cur.issuer_len &&
                memcmp(root.subject, cur.issuer, cur.issuer_len) == 0 &&
                verify_signed_by(cur_der, cur_len, roots[i],
                                 root_lens[i]) == 0)
            {
                free_pem_file(roots, root_lens, nroots);
                if (leaf_out != NULL)
                    *leaf_out = leaf;
                return 0;
            }
        }
        for (i = 1; i < count; i++)
        {
            cs_x509_cert_t inter;

            if (ders[i] == cur_der)
                continue;
            if (cs_x509_parse(ders[i], lens[i], &inter) != 0)
                continue;
            if (inter.subject_len == cur.issuer_len &&
                memcmp(inter.subject, cur.issuer, cur.issuer_len) == 0 &&
                verify_signed_by(cur_der, cur_len, ders[i], lens[i]) == 0)
            {
                cur_der = ders[i];
                cur_len = lens[i];
                matched = 1;
                break;
            }
        }
        if (!matched)
            break;
    }
    free_pem_file(roots, root_lens, nroots);
    return -1;
}