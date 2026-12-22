#ifndef CSOS_CRYPTO_H
#define CSOS_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- SHA-256 ---------- */
typedef struct
{
    uint32_t h[8];
    uint64_t bits;
    uint8_t buf[64];
    size_t used;
} cs_sha256_ctx_t;

void cs_sha256_init(cs_sha256_ctx_t *ctx);
void cs_sha256_update(cs_sha256_ctx_t *ctx, const void *data, size_t len);
void cs_sha256_final(cs_sha256_ctx_t *ctx, uint8_t out[32]);
void cs_sha256(const void *data, size_t len, uint8_t out[32]);
void cs_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *data,
                    size_t len, uint8_t out[32]);
void cs_tls12_prf(const uint8_t *secret, size_t secret_len, const char *label,
                  const uint8_t *seed, size_t seed_len, uint8_t *out,
                  size_t out_len);

/* ---------- AES-128-GCM ---------- */
int cs_aes128_gcm_seal(const uint8_t key[16], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len, const uint8_t *in,
                       size_t in_len, uint8_t *out, uint8_t tag[16]);
int cs_aes128_gcm_open(const uint8_t key[16], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len, const uint8_t *in,
                       size_t in_len, const uint8_t tag[16], uint8_t *out);

/* ---------- X25519 ---------- */
int cs_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t u[32]);
int cs_x25519_public(uint8_t out[32], const uint8_t scalar[32]);

/* ---------- 随机数 ---------- */
int cs_random_bytes(void *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif