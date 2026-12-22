/* NovaOS system call interface for mlibc (numbers: kernel/include/nova/syscall.h). */
#ifndef _NOVA_SYSCALL_H
#define _NOVA_SYSCALL_H

#define NOVA_SYS_EXIT         0
#define NOVA_SYS_WRITE        1
#define NOVA_SYS_GETPID       2
#define NOVA_SYS_YIELD        3
#define NOVA_SYS_SLEEP        4
#define NOVA_SYS_UPTIME       5
#define NOVA_SYS_OPEN        15
#define NOVA_SYS_READ        16
#define NOVA_SYS_CLOSE       17
#define NOVA_SYS_SEEK        18
#define NOVA_SYS_READDIR     19
#define NOVA_SYS_STAT        20
#define NOVA_SYS_MKDIR       21
#define NOVA_SYS_UNLINK      22
#define NOVA_SYS_MMAP        23
#define NOVA_SYS_MUNMAP      24
#define NOVA_SYS_MPROTECT    25
#define NOVA_SYS_THREAD_CREATE 26
#define NOVA_SYS_THREAD_EXIT 27
#define NOVA_SYS_FUTEX       28
#define NOVA_SYS_SET_TLS     29
#define NOVA_SYS_GETTID      30

/* Returns the raw result: >= 0 success, < 0 = -errno (Linux numbering). */
static inline long __nova_syscall(long nr, long a1, long a2, long a3, long a4)
{
	long ret;
	register long r10 __asm__("r10") = a4;
	__asm__ volatile("syscall"
			: "=a"(ret)
			: "a"(nr), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
			: "rcx", "r11", "memory");
	return ret;
}

#endif
