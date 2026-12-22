/* NovaOS — user processes.
 *
 * A process = an address space + one thread running in ring 3. Programs
 * are static ELF64 executables shipped as Limine modules (/boot/apps/).
 */
#ifndef NOVA_PROCESS_H
#define NOVA_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <nova/boot.h>
#include <nova/compiler.h>

#define USER_STACK_TOP   ((uint64_t)0x00007FFFFFFFF000)
#define USER_STACK_PAGES 16            /* 64 KiB */
#define PROCESS_MAX      64
#define PROCESS_FDS      16
#define PROCESS_REGIONS  256
#define PROCESS_THREADS  64
#define USER_MAP_BASE    ((uint64_t)0x0000100000000000)
#define USER_MAP_END     ((uint64_t)0x0000200000000000)   /* mmap window */
#define USER_MAP_LIMIT   ((uint64_t)256 << 20)            /* 256 MiB per process */

struct address_space;
struct thread;
struct file;

struct process {
    uint32_t pid;
    char name[32];
    struct address_space *as;
    struct thread *thread;        /* main thread */
    struct thread *threads;       /* all threads (linked by proc_next) */
    uint32_t nthreads;            /* threads not yet freed */
    bool exiting;
    uint64_t entry;
    uint64_t initial_rsp;         /* argc/argv/envp/auxv (System V ABI) */
    uint64_t exc_handler;         /* user CPU-fault handler (0: faults kill) */
    /* mmap window bookkeeping: sorted, non-overlapping [start, end) */
    uint32_t nregions;
    struct { uint64_t start, end; } regions[PROCESS_REGIONS];
    uint64_t mapped_bytes;
    char arg[128];                /* argument string (SYS_GETARG) */
    struct file *fds[PROCESS_FDS];  /* 0..2 are the console */
    void *destroyed_by;           /* diagnosis: teardown caller */
    uint32_t reaped_tid;          /* diagnosis: last thread reaped */
    struct process *next;
};

void process_init(const struct boot_info *info);

/* Programs available to run (boot modules). */
size_t program_count(void);
const char *program_name(size_t i);

/* Loads the named program and starts it. Returns the pid, or a negative
 * error: -2 not found, -8 bad executable, -12 out of memory. */
int process_spawn(const char *name);
int process_spawn_arg(const char *name, const char *arg);
/* Same, as the console's foreground process (nova/conin.h): it gets the
 * keyboard input until it exits. */
int process_spawn_fg(const char *name, const char *arg);
/* A path ("/disk0/x.elf") loads the program through the VFS. */
/* Boot module (file in /boot/apps) by name, or NULL. */
const struct boot_module *program_find(const char *name);
/* Terminates the calling process (from a syscall or a fault). */
NOVA_NORETURN void process_exit(int code);
int process_kill(uint32_t pid);
/* Maps `bytes` of zeroed RW memory; returns the address or 0. */
uint64_t process_map(struct process *p, uint64_t bytes);

/* mmap family (anonymous memory). prot: VMM_* flags or VMM_NONE.
 * Returns the address or a negative errno. */
int64_t process_mmap(struct process *p, uint64_t addr, uint64_t len, uint32_t prot,
                     bool fixed);
int64_t process_munmap(struct process *p, uint64_t addr, uint64_t len);
/* New user thread starting at entry(arg) on `stack`; returns its tid. */
int64_t process_thread_create(struct process *p, uint64_t entry, uint64_t stack,
                              uint64_t arg);
/* Ends only the calling thread (the process ends with its last thread). */
NOVA_NORETURN void process_thread_exit(int code);
struct process *process_current(void);

/* Iteration (do not dereference across time: use process_info). */
struct process *process_at(size_t index);
struct process_info {
    uint32_t pid, nthreads;
    char name[32];
};
/* Snapshot of the index-th process, taken under the process lock. */
bool process_info(size_t index, struct process_info *out);

#endif
