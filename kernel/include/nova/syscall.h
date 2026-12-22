/* NovaOS — system call numbers (shared with userspace/include/nova.h).
 *
 * Calling convention (x86_64 SYSCALL): rax = number; arguments in rdi, rsi,
 * rdx, r10, r8, r9; result in rax (negative = -errno). rcx and r11 are
 * clobbered, every other register is preserved.
 */
#ifndef NOVA_SYSCALL_H
#define NOVA_SYSCALL_H

#include <stdint.h>

#define SYS_EXIT     0   /* exit(code)                         */
#define SYS_WRITE    1   /* write(fd, buf, len) -> bytes       */
#define SYS_GETPID   2   /* getpid() -> pid                    */
#define SYS_YIELD    3   /* yield()                            */
#define SYS_SLEEP    4   /* sleep_ms(ms)                       */
#define SYS_UPTIME   5   /* uptime_ms() -> milliseconds        */
#define SYS_MAP      6   /* map(bytes) -> address of zeroed RW memory   */
#define SYS_WIN_CREATE  7   /* win_create(w, h, title) -> handle        */
#define SYS_WIN_PRESENT 8   /* win_present(handle, pixels)              */
#define SYS_WIN_EVENT   9   /* win_event(handle, struct nova_event *) -> 1/0 */
#define SYS_WIN_DESTROY 10  /* win_destroy(handle)                      */
#define SYS_AUDIO_PLAY  11  /* audio_play(samples, frames) -> frames queued */
#define SYS_FILE_READ   12  /* file_read(name, buf, size) -> file size   */
#define SYS_PROTECT     13  /* protect(addr, len, prot) prot: 1=W 2=X    */
#define SYS_GETARG      14  /* getarg(buf, size) -> length               */
#define SYS_OPEN        15  /* open(path, flags) -> fd                     */
#define SYS_READ        16  /* read(fd, buf, len) -> bytes                 */
#define SYS_CLOSE       17  /* close(fd)                                   */
#define SYS_SEEK        18  /* seek(fd, offset, whence) -> new position    */
#define SYS_READDIR     19  /* readdir(path, index, struct vfs_dirent *)   */
#define SYS_STAT        20  /* stat(path, struct vfs_stat *)               */
#define SYS_MKDIR       21  /* mkdir(path)                                 */
#define SYS_UNLINK      22  /* unlink(path)                                */
#define SYS_MMAP        23  /* mmap(addr, len, prot, flags) -> addr        */
#define SYS_MUNMAP      24  /* munmap(addr, len)                           */
#define SYS_MPROTECT    25  /* mprotect(addr, len, prot)                   */
#define SYS_THREAD_CREATE 26 /* thread_create(entry, stack, arg) -> tid    */
#define SYS_THREAD_EXIT 27  /* thread_exit(code, notify): *notify = 1 + wake */
#define SYS_FUTEX       28  /* futex(addr, op, value, timeout_ms)          */
#define SYS_SET_TLS     29  /* set_tls(base): FS base of this thread       */
#define SYS_GETTID      30
#define SYS_GETCPU      31  /* getcpu() -> index of the CPU we run on       */
#define SYS_SET_GS      32  /* set_gs(base): user GS base of this thread  */
#define SYS_SET_EXC_HANDLER 33  /* set_exc_handler(entry): user CPU faults go
                                    to entry(struct nova_exception *) (rdi)   */
#define SYS_VMQUERY     34  /* vmquery(addr, struct nova_vmregion *): pages
                                    from addr with the same state           */
#define SYS_CPUCOUNT    35  /* cpucount() -> CPUs online                  */
#define SYS_RENAME      36  /* rename(from, to): same file system         */
#define SYS_FTRUNCATE   37  /* ftruncate(fd, size)                        */
#define SYS_CONSOLE     38  /* console(op, arg, buf, n): CONSOLE_* below   */
#define SYS_LOCK        39  /* lock(fd, offset, length, flags): LOCK_* below */
#define SYS_COUNT    40

/* SYS_LOCK flags: byte-range locks with Windows semantics (nova/vfs.h) */
#define LOCK_EXCLUSIVE 1
#define LOCK_WAIT      2        /* block until granted (else -E_AGAIN) */
#define LOCK_UNLOCK    4        /* remove the lock on exactly this range */

/* SYS_CONSOLE operations (console input of the foreground process; fd 0
 * reads the same input as bytes). Modes: 1 = line editing, 2 = echo. */
#define CONSOLE_GETMODE  0
#define CONSOLE_SETMODE  1      /* arg = mode */
#define CONSOLE_PENDING  2      /* -> keys queued */
#define CONSOLE_FLUSH    3
#define CONSOLE_READKEYS 4      /* arg = CONSOLE_KEYS_*, buf = uint16_t[n] key
                                   codes (char | KEYMOD_* bits, KEY_* codes) */
#define CONSOLE_KEYS_WAIT 1
#define CONSOLE_KEYS_PEEK 2

/* SYS_VMQUERY result: the run of pages starting at the page of addr that
 * share one state (scanned up to NOVA_VMQUERY_MAX bytes). */
struct nova_vmregion {
    uint64_t base, size;
    uint32_t mapped;        /* 0: no memory there */
    uint32_t prot;          /* MPROT_* bits; 0 = no access */
};
#define NOVA_VMQUERY_MAX (64ull << 20)

/* Pushed on the user stack when a CPU exception in user mode is delivered
 * to the process's handler (instead of killing the process). */
struct nova_exception {
    uint64_t vector, error_code, address;    /* address: CR2 for #PF */
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rflags;
};

/* POSIX-style protection and mapping flags (mmap family) */
#define MPROT_READ   1
#define MPROT_WRITE  2
#define MPROT_EXEC   4
#define MAP_PRIVATE  0x02
#define MAP_FIXED    0x10
#define MAP_ANONYMOUS 0x20

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1

#define PROT_WRITE 1
#define PROT_EXEC  2

#define E_BADF   9
#define E_AGAIN  11
#define E_INTR   4
#define E_NOMEM  12
#define E_FAULT  14
#define E_ACCES  13         /* also: the range is locked (vfs_lock) */
#define E_INVAL  22
#define E_NOENT  2
#define E_IO     5
#define E_EXIST  17
#define E_NODEV  19
#define E_NOTDIR 20
#define E_XDEV   18
#define E_ISDIR  21
#define E_MFILE  24
#define E_NOSPC  28
#define E_ROFS   30
#define E_NAMETOOLONG 36
#define E_NOSYS  38
#define E_NOTEMPTY 39
#define E_TIMEDOUT 110

/* Window events (struct nova_event.type) */
#define EV_KEY        1   /* data = character or KEY_* code | KEYMOD_* bits */
#define EV_MOUSE_MOVE 2   /* x, y = position in the window, data = buttons */
#define EV_MOUSE_DOWN 3
#define EV_MOUSE_UP   4
#define EV_CLOSE      5   /* the user closed the window */

#ifndef __ASSEMBLER__
void syscall_init(void);
/* Per-CPU part (MSRs); called by every application processor too. */
void syscall_init_cpu(void);
#endif

#endif
