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

struct address_space;
struct thread;

struct process {
    uint32_t pid;
    char name[32];
    struct address_space *as;
    struct thread *thread;
    uint64_t entry;
    struct process *next;
};

void process_init(const struct boot_info *info);

/* Programs available to run (boot modules). */
size_t program_count(void);
const char *program_name(size_t i);

/* Loads the named program and starts it. Returns the pid, or a negative
 * error: -2 not found, -8 bad executable, -12 out of memory. */
int process_spawn(const char *name);
/* Terminates the calling process (from a syscall or a fault). */
NOVA_NORETURN void process_exit(int code);
int process_kill(uint32_t pid);
struct process *process_current(void);

/* Iteration for "ps". */
struct process *process_at(size_t index);

#endif
