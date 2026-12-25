#include <kernel/cred.h>
#include <kernel/sched.h>
#include <kernel/string.h>
#include <abi.h>

#define CRED_NONE ((uint32_t)-1)

void cred_init_task(struct task *t)
{
    if (t == NULL)
        return;
    t->uid = 0;
    t->euid = 0;
    t->suid = 0;
    t->gid = 0;
    t->egid = 0;
    t->sgid = 0;
    t->ngroups = 0;
    t->umask = 0022u;
    kernel_strncpy(t->root, "/", sizeof(t->root));
    kernel_strncpy(t->cwd, "/", sizeof(t->cwd));
}

void cred_copy(struct task *dst, const struct task *src)
{
    uint32_t i;

    if (dst == NULL || src == NULL)
        return;
    dst->uid = src->uid;
    dst->euid = src->euid;
    dst->suid = src->suid;
    dst->gid = src->gid;
    dst->egid = src->egid;
    dst->sgid = src->sgid;
    dst->ngroups = src->ngroups;
    dst->umask = src->umask & 0777u;
    for (i = 0; i < src->ngroups && i < NGROUPS_MAX; i++)
        dst->groups[i] = src->groups[i];
    kernel_strncpy(dst->root, src->root[0] == '/' ? src->root : "/",
                   sizeof(dst->root));
    kernel_strncpy(dst->cwd, src->cwd[0] == '/' ? src->cwd : "/",
                   sizeof(dst->cwd));
}

int cred_setuid(struct task *t, uint32_t uid)
{
    if (t == NULL || uid == CRED_NONE)
        return -EINVAL;
    if (t->euid == 0)
    {
        t->uid = uid;
        t->euid = uid;
        t->suid = uid;
        return 0;
    }
    if (uid == t->uid || uid == t->suid)
    {
        t->euid = uid;
        return 0;
    }
    return -EPERM;
}

int cred_setgid(struct task *t, uint32_t gid)
{
    if (t == NULL || gid == CRED_NONE)
        return -EINVAL;
    if (t->euid == 0)
    {
        t->gid = gid;
        t->egid = gid;
        t->sgid = gid;
        return 0;
    }
    if (gid == t->gid || gid == t->sgid)
    {
        t->egid = gid;
        return 0;
    }
    return -EPERM;
}

int cred_seteuid(struct task *t, uint32_t uid)
{
    if (t == NULL || uid == CRED_NONE)
        return -EINVAL;
    if (t->euid == 0 || uid == t->uid || uid == t->suid)
    {
        t->euid = uid;
        return 0;
    }
    return -EPERM;
}

int cred_setegid(struct task *t, uint32_t gid)
{
    if (t == NULL || gid == CRED_NONE)
        return -EINVAL;
    if (t->euid == 0 || gid == t->gid || gid == t->sgid)
    {
        t->egid = gid;
        return 0;
    }
    return -EPERM;
}

int cred_setreuid(struct task *t, uint32_t ruid, uint32_t euid)
{
    uint32_t nr;
    uint32_t ne;
    int changed;

    if (t == NULL)
        return -EINVAL;
    nr = (ruid == CRED_NONE) ? t->uid : ruid;
    ne = (euid == CRED_NONE) ? t->euid : euid;
    if (t->euid != 0)
    {
        if (ruid != CRED_NONE && ruid != t->uid && ruid != t->euid &&
            ruid != t->suid)
            return -EPERM;
        if (euid != CRED_NONE && euid != t->uid && euid != t->euid &&
            euid != t->suid)
            return -EPERM;
    }
    changed = (ruid != CRED_NONE && ruid != t->uid) ||
              (euid != CRED_NONE && euid != t->euid);
    t->uid = nr;
    t->euid = ne;
    if (changed)
        t->suid = ne;
    return 0;
}

int cred_setregid(struct task *t, uint32_t rgid, uint32_t egid)
{
    uint32_t nr;
    uint32_t ne;
    int changed;

    if (t == NULL)
        return -EINVAL;
    nr = (rgid == CRED_NONE) ? t->gid : rgid;
    ne = (egid == CRED_NONE) ? t->egid : egid;
    if (t->euid != 0)
    {
        if (rgid != CRED_NONE && rgid != t->gid && rgid != t->egid &&
            rgid != t->sgid)
            return -EPERM;
        if (egid != CRED_NONE && egid != t->gid && egid != t->egid &&
            egid != t->sgid)
            return -EPERM;
    }
    changed = (rgid != CRED_NONE && rgid != t->gid) ||
              (egid != CRED_NONE && egid != t->egid);
    t->gid = nr;
    t->egid = ne;
    if (changed)
        t->sgid = ne;
    return 0;
}

int cred_setresuid(struct task *t, uint32_t ruid, uint32_t euid,
                   uint32_t suid)
{
    if (t == NULL)
        return -EINVAL;
    if (ruid != CRED_NONE && ruid != t->uid && ruid != t->euid &&
        ruid != t->suid && t->euid != 0)
        return -EPERM;
    if (euid != CRED_NONE && euid != t->uid && euid != t->euid &&
        euid != t->suid && t->euid != 0)
        return -EPERM;
    if (suid != CRED_NONE && suid != t->uid && suid != t->euid &&
        suid != t->suid && t->euid != 0)
        return -EPERM;
    if (ruid != CRED_NONE)
        t->uid = ruid;
    if (euid != CRED_NONE)
        t->euid = euid;
    if (suid != CRED_NONE)
        t->suid = suid;
    return 0;
}

int cred_setresgid(struct task *t, uint32_t rgid, uint32_t egid,
                   uint32_t sgid)
{
    if (t == NULL)
        return -EINVAL;
    if (rgid != CRED_NONE && rgid != t->gid && rgid != t->egid &&
        rgid != t->sgid && t->euid != 0)
        return -EPERM;
    if (egid != CRED_NONE && egid != t->gid && egid != t->egid &&
        egid != t->sgid && t->euid != 0)
        return -EPERM;
    if (sgid != CRED_NONE && sgid != t->gid && sgid != t->egid &&
        sgid != t->sgid && t->euid != 0)
        return -EPERM;
    if (rgid != CRED_NONE)
        t->gid = rgid;
    if (egid != CRED_NONE)
        t->egid = egid;
    if (sgid != CRED_NONE)
        t->sgid = sgid;
    return 0;
}

int cred_setgroups(struct task *t, uint32_t size, const uint32_t *groups)
{
    uint32_t i;

    if (t == NULL || size > NGROUPS_MAX)
        return size > NGROUPS_MAX ? -EINVAL : -EINVAL;
    if (t->euid != 0)
        return -EPERM;
    if (size > 0 && groups == NULL)
        return -EFAULT;
    for (i = 0; i < size; i++)
        t->groups[i] = groups[i];
    t->ngroups = size;
    return 0;
}
