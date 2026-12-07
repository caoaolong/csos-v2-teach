#ifndef CSOS_UACCESS_H
#define CSOS_UACCESS_H

#include <stdint.h>

/* 内核访问用户内存的唯一入口。
 *
 * 规则：内核不许直接解引用用户指针，一律走这几个函数。它们会在触碰之前
 * 逐页确认目标已映射（并检查可写性），失败返回 -EFAULT，而不是让内核在
 * 拷贝中途吃 #PF —— 内核态缺页会直接 panic 整机。
 *
 * 检查与访问之间不需要加锁：用户地址空间只属于当前任务，而它此刻正阻塞
 * 在本次系统调用里，没有第二条路径能改动自己的页表。
 */

/* 地址范围是否落在用户空间内（只查范围，不查映射）；1=合法 */
int user_range_ok(uint64_t uaddr, uint64_t len);

/* 用户 → 内核：成功返回 0，失败返回 -EFAULT */
int copy_from_user(void *kdst, uint64_t usrc, uint64_t len);

/* 内核 → 用户：成功返回 0，失败返回 -EFAULT */
int copy_to_user(uint64_t udst, const void *ksrc, uint64_t len);

/* 读取以 '\0' 结尾的用户字符串（路径、argv 项）。最多写入 cap-1 字节，
 * 必带终止符；空串、未终止或越界一律返回 -EFAULT。 */
int copy_str_from_user(uint64_t usrc, char *kdst, uint32_t cap);

#endif
