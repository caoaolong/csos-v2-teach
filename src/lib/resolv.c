#include <resolv.h>
#include <errno.h>

int res_init(void)
{
    return 0;
}

int res_query(const char *dname, int klass, int type, unsigned char *answer,
              int anslen)
{
    (void)dname;
    (void)klass;
    (void)type;
    (void)answer;
    (void)anslen;
    errno = ENOSYS;
    return -1;
}

int dn_expand(const unsigned char *msg, const unsigned char *eomorig,
              const unsigned char *comp_dn, char *exp_dn, int length)
{
    (void)msg;
    (void)eomorig;
    (void)comp_dn;
    (void)exp_dn;
    (void)length;
    return -1;
}
