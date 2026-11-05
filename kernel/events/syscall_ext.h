// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef SYSCALL_EXT_H
#define SYSCALL_EXT_H

#include <stdint.h>
#include "event_queue.h"

/* ============================================================================
 *  Extended Syscall Numbers (30-39)
 *  Added to syscall.c dispatch table default case.
 * ========================================================================== */

/* Filesystem (Ring 3 -> kernel mediator) */
#define SYS_FS_LISTDIR   30   /* int sys_fs_listdir(char* buf, uint32_t buf_size) */

/* Process/resource management */
#define SYS_GET_QUOTA    31   /* int sys_get_quota(resource_quota_t* q) */
#define SYS_SET_QUOTA    32   /* int sys_set_quota(const resource_quota_t* q) */

/* User-mode virtual layout */
#define USER_CODE_VA   0x400000ULL
#define USER_STACK_VA  0x401000ULL
#define USER_STACK_TOP (USER_STACK_VA + 0x1000ULL)

#endif /* SYSCALL_EXT_H */