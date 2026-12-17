#include "dirent.h"
#include "unistd.h"
#include "stdlib.h"
#include "string.h"
#include "errno.h"

#define DIR_CHUNK 128

struct __csos_dir
{
    csos_dirent_t *ents;
    long count;
    long index;
    struct dirent ent;
};

DIR *opendir(const char *name)
{
    DIR *d;
    long n;

    if (name == NULL)
    {
        errno = EINVAL;
        return NULL;
    }
    d = (DIR *)malloc(sizeof(*d));
    if (d == NULL)
        return NULL;
    d->ents = (csos_dirent_t *)malloc(sizeof(csos_dirent_t) * DIR_CHUNK);
    if (d->ents == NULL)
    {
        free(d);
        return NULL;
    }
    n = getdents(name, d->ents, DIR_CHUNK);
    if (n < 0)
    {
        int e = errno;

        free(d->ents);
        free(d);
        errno = e;
        return NULL;
    }
    d->count = n;
    d->index = 0;
    return d;
}

struct dirent *readdir(DIR *dirp)
{
    csos_dirent_t *ce;

    if (dirp == NULL)
    {
        errno = EBADF;
        return NULL;
    }
    if (dirp->index >= dirp->count)
        return NULL;
    ce = &dirp->ents[dirp->index++];
    memset(&dirp->ent, 0, sizeof(dirp->ent));
    dirp->ent.d_ino = (ino_t)(dirp->index);
    dirp->ent.d_off = (off_t)dirp->index;
    dirp->ent.d_reclen = (unsigned short)sizeof(dirp->ent);
    dirp->ent.d_type = ce->is_dir ? DT_DIR : DT_REG;
    strncpy(dirp->ent.d_name, ce->name, sizeof(dirp->ent.d_name) - 1);
    dirp->ent.d_name[sizeof(dirp->ent.d_name) - 1] = '\0';
    return &dirp->ent;
}

int closedir(DIR *dirp)
{
    if (dirp == NULL)
    {
        errno = EBADF;
        return -1;
    }
    free(dirp->ents);
    free(dirp);
    return 0;
}

void rewinddir(DIR *dirp)
{
    if (dirp != NULL)
        dirp->index = 0;
}

long telldir(DIR *dirp)
{
    return dirp != NULL ? dirp->index : -1;
}

void seekdir(DIR *dirp, long loc)
{
    if (dirp != NULL && loc >= 0 && loc <= dirp->count)
        dirp->index = loc;
}
