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
    uint64_t gs_base;             /* user GS base (Windows TEB) */
    uint64_t wait_key1, wait_key2;/* T_BLOCKED: what we wait for (futex) */
    int wait_result;              /* 0 = woken, -110 = timed out */
    struct thread *proc_next;     /* other threads of the same process */
    volatile bool kill_pending;   /* exit at the next return to user mode */
    uint32_t cpu_index;           /* CPU it last ran on */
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
/* Futex wait: blocks while the user word at uaddr equals val (checked
 * atomically with the wait). 0 = woken, -11 changed, -110 timeout,
 * -4 interrupted (kill), -14 bad address. */
int sched_futex_wait(uint64_t key1, uint64_t uaddr, uint32_t val, uint64_t timeout_ms);
/* Same for a kernel word: blocks while *word == val (checked under the
 * scheduler lock, so a writer that changes the word and then calls
 * sched_wake(key1, key2) is never missed). Same results. */
int sched_kwait(uint64_t key1, uint64_t key2, const volatile uint32_t *word, uint32_t val,
                uint64_t timeout_ms);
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

/* Snapshot of a thread for "ps" (copied under the lock: safe on SMP). */
struct thread_info {
    uint32_t tid, pid, state, cpu;
    uint64_t ticks;
    char name[24];
};
bool sched_thread_info(size_t index, struct thread_info *out);
/* An application processor turns its boot context into its idle thread. */
void sched_ap_enter(void);
uint64_t sched_switch_count(void);

/* Architecture hook: called with the next thread before switching to it
 * (address space, kernel stack for ring 3 entry). */
void arch_thread_switch(struct thread *prev, struct thread *next);
/* Process hook: a thread of a process was freed (after the switch); the
 * process is torn down with its last thread. */
void process_reap(struct thread *t);

#endif
