/* NovaOS SDK — userspace API (Phase 5).
 *
 * Programs are static ELF64 executables linked at 0x400000 with
 * userspace/user.ld. Floating point / SSE is not available yet: the kernel
 * does not save FPU state, so build with -mno-sse -mno-mmx -mno-80387.
 */
#ifndef NOVA_USER_H
#define NOVA_USER_H

#include <stddef.h>
#include <stdint.h>

/* Keep in sync with kernel/include/nova/syscall.h */
#define SYS_EXIT     0
#define SYS_WRITE    1
#define SYS_GETPID   2
#define SYS_YIELD    3
#define SYS_SLEEP    4
#define SYS_UPTIME   5

#define E_BADF   9
#define E_FAULT  14
#define E_INVAL  22
#define E_NOSYS  38

static inline long nova_syscall(long nr, long a1, long a2, long a3)
{
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
    return ret;
}

__attribute__((noreturn)) void exit(int code);
long write(int fd, const void *buf, size_t len);
int getpid(void);
void yield(void);
void sleep_ms(uint64_t ms);
uint64_t uptime_ms(void);

int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int puts(const char *s);
size_t strlen(const char *s);

#endif
