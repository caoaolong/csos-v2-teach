#ifndef CSOS_KERNEL_CRED_H
#define CSOS_KERNEL_CRED_H

#include <stdint.h>

struct task;

void cred_init_task(struct task *t);
void cred_copy(struct task *dst, const struct task *src);

int cred_setuid(struct task *t, uint32_t uid);
int cred_setgid(struct task *t, uint32_t gid);
int cred_seteuid(struct task *t, uint32_t uid);
int cred_setegid(struct task *t, uint32_t gid);
int cred_setreuid(struct task *t, uint32_t ruid, uint32_t euid);
int cred_setregid(struct task *t, uint32_t rgid, uint32_t egid);
int cred_setresuid(struct task *t, uint32_t ruid, uint32_t euid,
                   uint32_t suid);
int cred_setresgid(struct task *t, uint32_t rgid, uint32_t egid,
                   uint32_t sgid);
int cred_setgroups(struct task *t, uint32_t size, const uint32_t *groups);

#endif
