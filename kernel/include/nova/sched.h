/* NovaOS — threads and the preemptive scheduler.
 *
 * Round-robin over one ready queue with a 10 ms time slice, driven by the
 * BSP's timer. Phase 5 schedules on the BSP only; the APs stay idle until
 * SMP scheduling is added. Kernel threads run in ring 0; user processes
 * (see nova/process.h) are threads that also own an address space.
 */
#ifndef NOVA_SCHED_H
#define NOVA_SCHED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <nova/compiler.h>

#define SCHED_SLICE_MS   10
#define KSTACK_SIZE      (16 * 1024)

enum thread_state {
    T_READY, T_RUNNING, T_SLEEPING, T_DEAD, T_BLOCKED,
};

struct process;

struct thread {
    uint32_t tid;
    char name[24];
    enum thread_state state;
    uint64_t rsp;                 /* saved kernel stack pointer */
    void *kstack;                 /* NULL for the boot thread */
    uint64_t wake_ms;
    uint64_t ticks;               /* timer ticks spent running */
    int exit_code;
    struct process *proc;         /* NULL for kernel threads */
    void *fpu;                    /* FXSAVE area (NULL: no FPU support) */
    uint64_t fs_base;             /* user TLS pointer (FS base) */
    uint64_t wait_key1, wait_key2;/* T_BLOCKED: what we wait for (futex) */
    int wait_result;              /* 0 = woken, -110 = timed out */
    struct thread *proc_next;     /* other threads of the same process */
    volatile bool kill_pending;   /* exit at the next return to user mode */
    struct thread *next;          /* ready queue / sleep list */
    struct thread *all_next;      /* list of all threads */
};

/* Turns the current (boot) context into a thread and starts scheduling. */
void sched_init(void);
bool sched_running(void);

struct thread *thread_create(const char *name, void (*fn)(void *), void *arg);
/* Same, for the thread of a user process (proc is set before it can run). */
struct thread *thread_create_for(const char *name, void (*fn)(void *), void *arg,
                                 struct process *proc);
/* Blocks the current thread until sched_wake() with the same key, or the
 * timeout (ms, 0 = none). Must be called with interrupts disabled (so a
 * caller can check a condition atomically). Returns 0 or -110 (timeout). */
int sched_block_locked(uint64_t key1, uint64_t key2, uint64_t timeout_ms);
/* Wakes up to `max` threads blocked on the key; returns how many. */
int sched_wake(uint64_t key1, uint64_t key2, int max);

/* Asks a thread to terminate. It is woken from sleeps/futex waits and
 * exits by itself at its next return to user mode — never while it may
 * hold kernel locks. (Kernel threads are not killable.) */
bool thread_kill(struct thread *t, int code);
/* Safe point: exits the current thread if a kill is pending and the CPU
 * is about to return to user mode (cs = the interrupted code segment). */
void sched_check_kill(uint64_t cs);
struct thread *sched_current(void);
void sched_yield(void);
void sched_sleep_ms(uint64_t ms);
NOVA_NORETURN void thread_exit(int code);

/* Timer tick on the BSP (interrupt context). */
void sched_tick(void);
/* Called at the end of every interrupt: switches if a reschedule is due. */
void sched_preempt_point(void);

/* Iterates all live threads (for "ps"); returns NULL at the end. */
struct thread *sched_thread_at(size_t index);
uint64_t sched_switch_count(void);

/* Architecture hook: called with the next thread before switching to it
 * (address space, kernel stack for ring 3 entry). */
void arch_thread_switch(struct thread *prev, struct thread *next);
/* Process hook: a thread of a process was freed (after the switch); the
 * process is torn down with its last thread. */
void process_reap(struct thread *t);

#endif
