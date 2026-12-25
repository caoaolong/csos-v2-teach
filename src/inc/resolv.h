#ifndef CSOS_RESOLV_H
#define CSOS_RESOLV_H

#ifdef __cplusplus
extern "C" {
#endif

#define RES_INIT 0x0001
#define RES_DEBUG 0x0002
#define RES_USE_EDNS0 0x0010
#define RES_USE_DNSSEC 0x0020

struct __res_state
{
    int options;
    int retrans;
    int retry;
    unsigned long statp;
};

int res_init(void);
int res_query(const char *dname, int klass, int type, unsigned char *answer,
              int anslen);
int dn_expand(const unsigned char *msg, const unsigned char *eomorig,
              const unsigned char *comp_dn, char *exp_dn, int length);

#ifdef __cplusplus
}
#endif

#endif
