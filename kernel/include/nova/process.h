/* NovaOS — user processes.
 *
 * A process = an address space + one thread running in ring 3. Programs
 * are static ELF64 executables shipped as Limine modules (/boot/apps/).
 */
#ifndef NOVA_PROCESS_H
#define NOVA_PROCESS_H

#include <stddef.h>
#include <stdint.h>
#include <nova/boot.h>
#include <nova/compiler.h>

#define USER_STACK_TOP   ((uint64_t)0x00007FFFFFFFF000)
#define USER_STACK_PAGES 16            /* 64 KiB */
#define PROCESS_MAX      64
#define PROCESS_FDS      16
#define USER_MAP_BASE    ((uint64_t)0x0000100000000000)
#define USER_MAP_LIMIT   ((uint64_t)64 << 20)   /* 64 MiB per process */

struct address_space;
struct thread;
struct file;

struct process {
    uint32_t pid;
    char name[32];
    struct address_space *as;
    struct thread *thread;
    uint64_t entry;
    uint64_t map_next;            /* next free address for SYS_MAP */
    char arg[128];                /* argument string (SYS_GETARG) */
    struct file *fds[PROCESS_FDS];  /* 0..2 are the console */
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
/* A path ("/disk0/x.elf") loads the program through the VFS. */
/* Boot module (file in /boot/apps) by name, or NULL. */
const struct boot_module *program_find(const char *name);
/* Terminates the calling process (from a syscall or a fault). */
NOVA_NORETURN void process_exit(int code);
int process_kill(uint32_t pid);
/* Maps `bytes` of zeroed RW memory; returns the address or 0. */
uint64_t process_map(struct process *p, uint64_t bytes);
struct process *process_current(void);

/* Iteration for "ps". */
struct process *process_at(size_t index);

#endif
