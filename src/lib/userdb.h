#ifndef CSOS_USERDB_H
#define CSOS_USERDB_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <sys/types.h>

/* 用户/组数据库（/etc/passwd、/etc/shadow、/etc/group）辅助接口。 */
int userdb_hash_password(const char *password, char *out, size_t cap);
int userdb_verify_password(const char *password, const char *hash);
int userdb_check_login(const char *user, const char *password);
int userdb_get_password_hash(const char *user, char *out, size_t cap);
int userdb_set_password(const char *user, const char *hash);

int userdb_add_user(const char *name, uid_t uid, gid_t gid,
                    const char *gecos, const char *home, const char *shell,
                    const char *hash);
int userdb_del_user(const char *name);
int userdb_add_group(const char *name, gid_t gid, const char *members);
int userdb_del_group(const char *name);
int userdb_add_user_to_group(const char *user, const char *group);
int userdb_set_user_groups(const char *user, const char *groups_csv);
int userdb_remove_user_from_groups(const char *user);

uid_t userdb_next_uid(void);
gid_t userdb_next_gid(void);

int userdb_passwd_field(const char *user, int field, const char *value);
int userdb_passwd_rename(const char *old_name, const char *new_name);
int userdb_group_field(const char *group, int field, const char *value);

#ifdef __cplusplus
}
#endif

#endif
