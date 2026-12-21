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
    T_READY, T_RUNNING, T_SLEEPING, T_DEAD,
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
/* Terminates a thread that is not currently running. */
bool thread_kill(struct thread *t, int code);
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
/* Process hook: frees a dead process' resources (after the switch). */
void process_reap(struct process *p);

#endif
