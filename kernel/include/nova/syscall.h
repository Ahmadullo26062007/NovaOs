/* NovaOS — system call numbers (shared with userspace/include/nova.h).
 *
 * Calling convention (x86_64 SYSCALL): rax = number; arguments in rdi, rsi,
 * rdx, r10, r8, r9; result in rax (negative = -errno). rcx and r11 are
 * clobbered, every other register is preserved.
 */
#ifndef NOVA_SYSCALL_H
#define NOVA_SYSCALL_H

#define SYS_EXIT     0   /* exit(code)                         */
#define SYS_WRITE    1   /* write(fd, buf, len) -> bytes       */
#define SYS_GETPID   2   /* getpid() -> pid                    */
#define SYS_YIELD    3   /* yield()                            */
#define SYS_SLEEP    4   /* sleep_ms(ms)                       */
#define SYS_UPTIME   5   /* uptime_ms() -> milliseconds        */
#define SYS_COUNT    6

#define E_BADF   9
#define E_FAULT  14
#define E_INVAL  22
#define E_NOSYS  38

#ifndef __ASSEMBLER__
void syscall_init(void);
#endif

#endif
