#ifndef CSOS_PWD_H
#define CSOS_PWD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/types.h>

struct passwd
{
    char *pw_name;
    char *pw_passwd;
    uid_t pw_uid;
    gid_t pw_gid;
    char *pw_gecos;
    char *pw_dir;
    char *pw_shell;
};

struct passwd *getpwuid(uid_t uid);

#ifdef __cplusplus
}
#endif

#endif