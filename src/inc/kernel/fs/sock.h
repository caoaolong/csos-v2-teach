#ifndef CSOS_FS_SOCK_H
#define CSOS_FS_SOCK_H

#include <kernel/fs/vfs.h>

#define SOCK_MSG_MAX 4096u

int sockpair_create(vfs_file_t **a, vfs_file_t **b, int flags);

/* 命名监听服务：名字是内核表里的字符串（不依赖 VFS）。 */
int sock_socket(int flags, vfs_file_t **out);
int sock_bind(vfs_file_t *f, const char *name);
int sock_listen(vfs_file_t *f, int backlog);
int sock_accept(vfs_file_t *f, vfs_file_t **out);
int sock_connect(vfs_file_t *f, const char *name);

/* 已连接 socket 的通用收发：TCP 走 tcp_send/tcp_recv，UDP 使用 connect
 * 记录的默认对端，AF_UNIX/SOCK_SEQPACKET 复用连接内消息队列。 */
int64_t sock_send(vfs_file_t *f, const void *data, uint64_t len, int flags);
int64_t sock_recv(vfs_file_t *f, void *buf, uint64_t cap, int flags);

/* AF_INET/SOCK_DGRAM：UDP 端口与数据报收发。 */
int sock_udp_create(int flags, vfs_file_t **out);
int sock_udp_bind(vfs_file_t *f, uint16_t port_host);
int sock_udp_connect(vfs_file_t *f, uint32_t ip_be, uint16_t port_host);
int64_t sock_udp_sendto(vfs_file_t *f, const void *data, uint32_t len,
                        uint32_t dst_ip_be, uint16_t dst_port_host);
int64_t sock_udp_recvfrom(vfs_file_t *f, void *buf, uint32_t cap,
                          uint32_t *src_ip_be, uint16_t *src_port_host);

/* AF_INET/SOCK_STREAM：TCP 连接管理。错误一律返回负 errno。 */
int sock_is_tcp(vfs_file_t *f);
int sock_tcp_create(int flags, vfs_file_t **out);
int sock_tcp_bind(vfs_file_t *f, uint16_t port_host);
int sock_tcp_listen(vfs_file_t *f, int backlog);
int sock_tcp_accept(vfs_file_t *f, vfs_file_t **out);
int sock_tcp_connect(vfs_file_t *f, uint32_t ip_be, uint16_t port_host);
int sock_tcp_shutdown(vfs_file_t *f, int how);
int sock_tcp_peer(vfs_file_t *f, uint32_t *ip_be, uint16_t *port_host);
int sock_tcp_local(vfs_file_t *f, uint32_t *ip_be, uint16_t *port_host);

extern const fs_driver_t sock_driver;

#endif
