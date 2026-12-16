#ifndef CSOS_LIBC_UNISTD_H
#define CSOS_LIBC_UNISTD_H

#include <abi.h>
#include <stat.h>
#include <icmp.h>
#include <netcfg.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/wait.h>

long write(int fd, const void *buf, unsigned long len);
long read(int fd, void *buf, unsigned long len);
void sleep(unsigned long ms);
void exit(int code);

long open(const char *path, int flags);
long close(int fd);
long dup2(int oldfd, int newfd);
long lseek(int fd, long offset, int whence);

long execve(const char *path, char *const argv[], char *const envp[]);
int execvp(const char *file, char *const argv[]);

long fork();
pid_t vfork(void);

long wait(int *status);
long wait_nohang(int *status);

long getpid(void);

long getppid(void);

long brk(void *addr);
void *sbrk(long incr);

long pipe(int fds[2]);

long socketpair(int domain, int type, int protocol, int sv[2]);

int listen(int fd, int backlog);
int accept(int fd);

void *fbmap();

long fbctl(int op);

long mkfifo(const char *path, int mode);
long chdir(const char *path);
long getcwd(char *buf, unsigned long size);
long getdents(const char *path, void *buf, unsigned long cap);

long unlink(const char *path);
long mkdir(const char *path, int mode);
long rmdir(const char *path);
long rename(const char *from, const char *to);
long stat(const char *path, csos_stat_t *out);

long listparts(void *buf, unsigned long cap);

long arp_resolve(unsigned long ip_be, unsigned char mac_out[6]);
long arp_table(void *buf, unsigned long cap);

long ping(unsigned long ip_be, csos_pingres_t *out, unsigned long timeout_ms);

long netcfg_get(csos_netcfg_t *out);
long netcfg_set(const csos_netcfg_t *in);

long modeset(unsigned long w, unsigned long h);

#endif
