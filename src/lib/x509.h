#ifndef CSOS_X509_H
#define CSOS_X509_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CSOS_X509_CA_FILE "/etc/ssl/certs/ca.pem"

typedef struct
{
    uint8_t n[520];
    size_t n_len;
    uint32_t e;
    uint8_t issuer[192];
    size_t issuer_len;
    uint8_t subject[192];
    size_t subject_len;
    const uint8_t *san;
    size_t san_len;
    uint8_t cn[128];
    size_t cn_len;
    int64_t not_before;
    int64_t not_after;
} cs_x509_cert_t;

int cs_x509_parse(const uint8_t *der, size_t len, cs_x509_cert_t *out);
int cs_x509_rsa_verify_sha256(const cs_x509_cert_t *cert, const uint8_t *msg,
                              size_t msg_len, const uint8_t *sig,
                              size_t sig_len);
int cs_x509_verify_chain(const uint8_t *const *ders, const size_t *lens,
                         int count, const char *hostname, int64_t now,
                         cs_x509_cert_t *leaf_out);

#ifdef __cplusplus
}
#endif

#endif