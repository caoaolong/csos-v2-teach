#ifndef CSOS_LIBC_UNISTD_H
#define CSOS_LIBC_UNISTD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <icmp.h>
#include <netcfg.h>
#include <netinfo.h>

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#endif

ssize_t write(int fd, const void *buf, size_t len);
ssize_t read(int fd, void *buf, size_t len);
void sleep(unsigned long ms);
int usleep(useconds_t usec);
int sched_yield(void);
void _exit(int code) __attribute__((noreturn));
void exit(int code) __attribute__((noreturn));

int close(int fd);
int dup(int oldfd);
int dup2(int oldfd, int newfd);
off_t lseek(int fd, off_t offset, int whence);

int execve(const char *path, char *const argv[], char *const envp[]);
int execvp(const char *file, char *const argv[]);
int execl(const char *path, const char *arg, ...);
int execlp(const char *file, const char *arg, ...);
int execv(const char *path, char *const argv[]);

pid_t fork(void);
pid_t vfork(void);

pid_t wait(int *status);
pid_t waitpid(pid_t pid, int *status, int options);
pid_t wait_nohang(int *status);

pid_t getpid(void);
pid_t getppid(void);
pid_t getpgrp(void);
pid_t getpgid(pid_t pid);
int setpgid(pid_t pid, pid_t pgid);
pid_t setsid(void);
pid_t getsid(pid_t pid);
int setpgrp(void);
uid_t getuid(void);
uid_t geteuid(void);
gid_t getgid(void);
gid_t getegid(void);
int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid);
int getresgid(gid_t *rgid, gid_t *egid, gid_t *sgid);
int setuid(uid_t uid);
int setgid(gid_t gid);
int seteuid(uid_t euid);
int setegid(gid_t egid);
int setreuid(uid_t ruid, uid_t euid);
int setregid(gid_t rgid, gid_t egid);
int setresuid(uid_t ruid, uid_t euid, uid_t suid);
int setresgid(gid_t rgid, gid_t egid, gid_t sgid);
int setgroups(size_t size, const gid_t *list);
int getgroups(int size, gid_t *list);
int initgroups(const char *user, gid_t group);
int chroot(const char *path);

int brk(void *addr);
void *sbrk(int incr);

int pipe(int fds[2]);
int socketpair(int domain, int type, int protocol, int sv[2]);

int chdir(const char *path);
char *getcwd(char *buf, size_t size);
long getdents(const char *path, void *buf, unsigned long cap);

int unlink(const char *path);
int rmdir(const char *path);
int rename(const char *from, const char *to);
int access(const char *path, int mode);
int isatty(int fd);
char *ttyname(int fd);
long readlink(const char *path, char *buf, size_t bufsiz);
int truncate(const char *path, off_t length);
int ftruncate(int fd, off_t length);
int link(const char *oldpath, const char *newpath);
int symlink(const char *target, const char *linkpath);
int fsync(int fd);
void sync(void);
int chown(const char *path, uid_t owner, gid_t group);
int fchown(int fd, uid_t owner, gid_t group);
int gethostname(char *name, size_t len);
unsigned int alarm(unsigned int seconds);
int pause(void);

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

char *mktemp(char *tmpl);

#define _PC_LINK_MAX 0
#define _PC_MAX_CANON 1
#define _PC_MAX_INPUT 2
#define _PC_NAME_MAX 3
#define _PC_PATH_MAX 4
#define _PC_PIPE_BUF 5
#define _PC_CHOWN_RESTRICTED 6
#define _PC_NO_TRUNC 7
#define _PC_VDISABLE 8

long pathconf(const char *path, int name);
long fpathconf(int fd, int name);
long sysconf(int name);
long getpagesize(void);
int fdatasync(int fd);

#define _SC_ARG_MAX 0
#define _SC_CHILD_MAX 1
#define _SC_CLK_TCK 2
#define _SC_NGROUPS_MAX 3
#define _SC_OPEN_MAX 4
#define _SC_STREAM_MAX 5
#define _SC_TZNAME_MAX 6
#define _SC_JOB_CONTROL 7
#define _SC_SAVED_IDS 8
#define _SC_VERSION 9
#define _SC_PAGESIZE 30
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
#define _SC_PHYS_PAGES 85
#define _SC_AVPHYS_PAGES 86

void *fbmap(void);
long fbctl(int op);
long fbflush(unsigned int x, unsigned int y, unsigned int w, unsigned int h);

long listparts(void *buf, unsigned long cap);

long arp_resolve(unsigned long ip_be, unsigned char mac_out[6]);
long arp_table(void *buf, unsigned long cap);
long ping(unsigned long ip_be, csos_pingres_t *out, unsigned long timeout_ms);
long netcfg_get(csos_netcfg_t *out);
long netcfg_set(const csos_netcfg_t *in);
long netdev_info(void *buf, unsigned long cap);
long dhcp_info(csos_dhcp_info_t *out);
long netstat_tcp(void *buf, unsigned long cap);
long netstat_udp(void *buf, unsigned long cap);
long modeset(unsigned long w, unsigned long h);
long wall_time(void);
long hw_caps(void);
void power_off(void);
void reboot_system(void);

#ifdef __cplusplus
}
#endif

#endif
