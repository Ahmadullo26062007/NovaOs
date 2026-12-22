/* NovaOS — SMP scheduler (see nova/sched.h).
 *
 * One global ready queue protected by sched_lock; every CPU that takes
 * part in scheduling picks from it. Per-CPU state (current, idle,
 * need_resched, time slice) lives in struct cpu (GS).
 *
 * Locking rules:
 *  - sched_lock is taken with interrupts disabled and is held ACROSS the
 *    context switch: the thread we switch to releases it (in schedule()
 *    after context_switch, or in sched_thread_start for a new thread).
 *    So a thread put back on the ready queue cannot be picked by another
 *    CPU while we are still running on its stack.
 *  - Going to sleep / blocking / exiting: the state change and the switch
 *    happen under one continuous hold of sched_lock (no lost wake-ups, no
 *    CPU resuming a thread that has not finished switching away).
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/smp.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/uaccess.h>

extern void context_switch(uint64_t *save_rsp, uint64_t new_rsp);
extern void thread_trampoline(void);

static spinlock_t sched_lock = SPINLOCK_INIT;
static struct thread boot_thread;
static struct thread *ready_head, *ready_tail;
static struct thread *sleepers;
static struct thread *blocked;          /* futex waiters */
static struct thread *all_threads;
static struct thread *zombies;          /* dead threads, freed after a switch */
static uint32_t next_tid;
static volatile bool running;
static volatile uint64_t switches;

__attribute__((weak)) void arch_thread_switch(struct thread *prev, struct thread *next)
{
    (void)prev;
    (void)next;
}

__attribute__((weak)) void process_reap(struct thread *t)
{
    (void)t;
}

/* ------------------------------------------------------------ queues
 * (all with sched_lock held) */

static void ready_push(struct thread *t)
{
    /* Invariants (a broken one would corrupt the queues silently). */
    if (t->state == T_DEAD)
        panic("sched: dead thread %u '%s' put on the ready queue", t->tid, t->name);
    for (struct thread *q = ready_head; q; q = q->next)
        if (q == t)
            panic("sched: thread %u '%s' queued twice", t->tid, t->name);
    t->state = T_READY;
    t->next = NULL;
    if (ready_tail)
        ready_tail->next = t;
    else
        ready_head = t;
    ready_tail = t;
}

static struct thread *ready_pop(void)
{
    struct thread *t = ready_head;
    if (t) {
        ready_head = t->next;
        if (!ready_head)
            ready_tail = NULL;
        t->next = NULL;
    }
    return t;
}

static void all_remove(struct thread *t)
{
    struct thread **pp = &all_threads;
    while (*pp && *pp != t)
        pp = &(*pp)->all_next;
    if (*pp)
        *pp = t->all_next;
}

static bool list_remove(struct thread **head, struct thread *t)
{
    for (struct thread **pp = head; *pp; pp = &(*pp)->next)
        if (*pp == t) {
            *pp = t->next;
            return true;
        }
    return false;
}

/* ------------------------------------------------------------ switching */

/* Takes the zombie list (lock held) and frees it after unlocking. Every
 * zombie is guaranteed to be off its stack: the CPU that ran it held
 * sched_lock until it had switched away. */
static void finish_switch(uint64_t flags_unused)
{
    (void)flags_unused;
    struct thread *z = zombies;
    zombies = NULL;
    for (struct thread *t = z; t; t = t->next)
        all_remove(t);
    spin_unlock(&sched_lock);
    while (z) {
        struct thread *t = z;
        z = z->next;
        if (t->proc)
            process_reap(t);                 /* address space with the last thread */
        kfree(t->kstack);
        kfree(t->fpu);
        if (t != &boot_thread)
            kfree(t);
    }
}

/* Interrupts disabled, sched_lock held; returns with the lock released. */
static void schedule_locked(void)
{
    struct cpu *c = this_cpu();
    struct thread *prev = c->current;
    if (prev->state == T_RUNNING && prev != c->idle)
        ready_push(prev);

    struct thread *next = ready_pop();
    if (!next)
        next = prev->state == T_RUNNING ? prev : c->idle;

    c->need_resched = false;
    c->slice_left = SCHED_SLICE_MS;
    if (next == prev) {
        prev->state = T_RUNNING;
        finish_switch(0);
        return;
    }
    if (prev->state == T_DEAD) {
        for (struct thread *z = zombies; z; z = z->next)
            if (z == prev)
                panic("sched: thread %u '%s' is already a zombie", prev->tid, prev->name);
        prev->next = zombies;
        zombies = prev;
    } else if (prev == c->idle) {
        prev->state = T_READY;               /* idle is never queued, just parked */
    }
    next->state = T_RUNNING;
    next->cpu_index = c->index;
    c->current = next;
    c->switches++;
    switches++;
    arch_thread_switch(prev, next);
    context_switch(&prev->rsp, next->rsp);
    /* Back in `prev`, possibly on another CPU; the lock is still held. */
    finish_switch(0);
}

static void schedule(void)
{
    spin_lock(&sched_lock);
    schedule_locked();
}

/* First code a new thread runs (from thread_trampoline). */
void sched_thread_start(void);
void sched_thread_start(void)
{
    finish_switch(0);
    cpu_sti();
}

/* ------------------------------------------------------------ setup */

static void idle_main(void *arg)
{
    (void)arg;
    for (;;)
        cpu_sti_hlt();
}

void sched_init(void)
{
    struct cpu *c = this_cpu();
    boot_thread.tid = next_tid++;
    snprintf(boot_thread.name, sizeof(boot_thread.name), "kmain");
    boot_thread.state = T_RUNNING;
    boot_thread.fpu = fpu_alloc_state();
    all_threads = &boot_thread;
    c->current = &boot_thread;

    struct thread *idle = thread_create("idle0", idle_main, NULL);
    if (!idle)
        panic("sched: cannot create the idle thread");
    uint64_t f = spin_lock_irqsave(&sched_lock);
    list_remove(&ready_head, idle);          /* idle threads are never queued */
    ready_tail = NULL;
    for (struct thread *t = ready_head; t; t = t->next)
        ready_tail = t;
    idle->next = NULL;
    idle->state = T_READY;
    c->idle = idle;
    c->slice_left = SCHED_SLICE_MS;
    c->sched_active = true;
    running = true;
    spin_unlock_irqrestore(&sched_lock, f);
    klog("sched", "running: round-robin, %d ms slice, SMP (global run queue)",
         SCHED_SLICE_MS);
}

/* An AP: its boot context becomes its idle thread. It only schedules if
 * its LAPIC timer runs (with "timer=pit" only the BSP has a tick). */
void sched_ap_enter(void)
{
    struct cpu *c = this_cpu();
    struct thread *t = kcalloc(1, sizeof(*t));
    if (!t)
        return;
    snprintf(t->name, sizeof(t->name), "idle%u", c->index);
    t->fpu = fpu_alloc_state();
    t->state = T_RUNNING;
    t->cpu_index = c->index;
    uint64_t f = spin_lock_irqsave(&sched_lock);
    t->tid = next_tid++;
    t->all_next = all_threads;
    all_threads = t;
    c->current = t;
    c->idle = t;
    c->slice_left = SCHED_SLICE_MS;
    c->sched_active = c->local_ticks > 0;
    spin_unlock_irqrestore(&sched_lock, f);
    klog("sched", "CPU %u joins scheduling%s", c->index,
         c->sched_active ? "" : " (no local timer: stays idle)");
}

bool sched_running(void) { return running; }
uint64_t sched_switch_count(void) { return switches; }

struct thread *sched_current(void)
{
    return running ? this_cpu()->current : NULL;
}

struct thread *thread_create(const char *name, void (*fn)(void *), void *arg)
{
    return thread_create_for(name, fn, arg, NULL);
}

struct thread *thread_create_for(const char *name, void (*fn)(void *), void *arg,
                                 struct process *proc)
{
    struct thread *t = kcalloc(1, sizeof(*t));
    void *stack = kmalloc(KSTACK_SIZE);
    void *fpu = fpu_alloc_state();
    if (!t || !stack) {
        kfree(t);
        kfree(stack);
        kfree(fpu);
        return NULL;
    }
    snprintf(t->name, sizeof(t->name), "%s", name);
    t->kstack = stack;
    t->fpu = fpu;

    /* Initial frame consumed by context_switch: r15 r14 r13 r12 rbx rbp ret */
    uint64_t *sp = (uint64_t *)((uint8_t *)stack + KSTACK_SIZE);
    *--sp = 0;                                /* alignment pad */
    *--sp = (uint64_t)thread_trampoline;      /* return address */
    *--sp = 0;                                /* rbp */
    *--sp = 0;                                /* rbx */
    *--sp = (uint64_t)fn;                     /* r12 */
    *--sp = (uint64_t)arg;                    /* r13 */
    *--sp = 0;                                /* r14 */
    *--sp = 0;                                /* r15 */
    t->rsp = (uint64_t)sp;
    t->proc = proc;                           /* before it can run */

    uint64_t f = spin_lock_irqsave(&sched_lock);
    t->tid = next_tid++;
    t->all_next = all_threads;
    all_threads = t;
    ready_push(t);
    spin_unlock_irqrestore(&sched_lock, f);
    return t;
}

/* ------------------------------------------------------------ waiting */

void sched_yield(void)
{
    uint64_t f = irq_save();
    schedule();
    irq_restore(f);
}

void sched_sleep_ms(uint64_t ms)
{
    if (!running) {
        timer_sleep_ms(ms);
        return;
    }
    uint64_t f = irq_save();
    spin_lock(&sched_lock);
    struct thread *t = this_cpu()->current;
    t->wake_ms = timer_uptime_ms() + (ms ? ms : 1);
    t->state = T_SLEEPING;
    t->next = sleepers;
    sleepers = t;
    schedule_locked();
    irq_restore(f);
}

void thread_exit(int code)
{
    cpu_cli();
    spin_lock(&sched_lock);
    struct thread *t = this_cpu()->current;
    t->exit_code = code;
    t->state = T_DEAD;
    schedule_locked();
    panic("thread_exit: dead thread was scheduled again");
}

/* Futex wait: the user word is read under sched_lock, so a concurrent
 * FUTEX_WAKE (which also takes the lock) cannot slip in between. */
int sched_futex_wait(uint64_t key1, uint64_t uaddr, uint32_t val, uint64_t timeout_ms)
{
    uint64_t f = irq_save();
    spin_lock(&sched_lock);
    struct thread *t = this_cpu()->current;
    uint32_t cur;
    int r;
    if (copy_from_user(&cur, uaddr, 4)) {
        r = -14;
    } else if (cur != val) {
        r = -11;                                 /* EAGAIN */
    } else if (t->kill_pending) {
        r = -4;                                  /* EINTR */
    } else {
        t->wait_key1 = key1;
        t->wait_key2 = uaddr;
        t->wait_result = 0;
        t->wake_ms = timeout_ms ? timer_uptime_ms() + timeout_ms : 0;
        t->state = T_BLOCKED;
        t->next = blocked;
        blocked = t;
        schedule_locked();
        irq_restore(f);
        return t->wait_result;
    }
    spin_unlock(&sched_lock);
    irq_restore(f);
    return r;
}

int sched_kwait(uint64_t key1, uint64_t key2, const volatile uint32_t *word, uint32_t val,
                uint64_t timeout_ms)
{
    uint64_t f = irq_save();
    spin_lock(&sched_lock);
    struct thread *t = this_cpu()->current;
    int r;
    if (*word != val) {
        r = -11;
    } else if (t->kill_pending) {
        r = -4;
    } else {
        t->wait_key1 = key1;
        t->wait_key2 = key2;
        t->wait_result = 0;
        t->wake_ms = timeout_ms ? timer_uptime_ms() + timeout_ms : 0;
        t->state = T_BLOCKED;
        t->next = blocked;
        blocked = t;
        schedule_locked();
        irq_restore(f);
        return t->wait_result;
    }
    spin_unlock(&sched_lock);
    irq_restore(f);
    return r;
}

int sched_wake(uint64_t key1, uint64_t key2, int max)
{
    uint64_t f = spin_lock_irqsave(&sched_lock);
    int n = 0;
    struct thread **pp = &blocked;
    while (*pp && n < max) {
        struct thread *t = *pp;
        if (t->wait_key1 == key1 && t->wait_key2 == key2) {
            *pp = t->next;
            t->wait_result = 0;
            ready_push(t);
            n++;
        } else {
            pp = &t->next;
        }
    }
    spin_unlock_irqrestore(&sched_lock, f);
    return n;
}

/* ------------------------------------------------------------ timer */

/* Every scheduling CPU calls this on its own tick (interrupt context).
 * The BSP also wakes sleepers and expires futex timeouts. */
void sched_tick(void)
{
    if (!running)
        return;
    struct cpu *c = this_cpu();
    if (!c->sched_active)
        return;
    c->current->ticks++;

    if (c->index == 0) {
        uint64_t now = timer_uptime_ms();
        spin_lock(&sched_lock);
        struct thread **pp = &sleepers;
        while (*pp) {
            struct thread *t = *pp;
            if (t->wake_ms <= now) {
                *pp = t->next;
                ready_push(t);
            } else {
                pp = &t->next;
            }
        }
        pp = &blocked;
        while (*pp) {
            struct thread *t = *pp;
            if (t->wake_ms && t->wake_ms <= now) {
                *pp = t->next;
                t->wait_result = -110;
                ready_push(t);
            } else {
                pp = &t->next;
            }
        }
        spin_unlock(&sched_lock);
    }

    if (c->current == c->idle && __atomic_load_n(&ready_head, __ATOMIC_RELAXED))
        c->need_resched = true;
    else if (c->slice_left && --c->slice_left == 0)
        c->need_resched = true;
}

void sched_preempt_point(void)
{
    if (!running)
        return;
    struct cpu *c = this_cpu();
    if (c->need_resched && c->sched_active)
        schedule();
}

/* ------------------------------------------------------------ kill */

bool thread_kill(struct thread *t, int code)
{
    if (!t->proc)
        return false;
    uint64_t f = spin_lock_irqsave(&sched_lock);
    if (t->state == T_DEAD || t->kill_pending) {
        bool alive = t->state != T_DEAD;
        spin_unlock_irqrestore(&sched_lock, f);
        return alive;
    }
    t->kill_pending = true;
    t->exit_code = code;
    /* Interrupt a sleep / futex wait so it notices soon. A thread running
     * on another CPU notices at its next kernel entry (at most one tick). */
    if ((t->state == T_SLEEPING && list_remove(&sleepers, t)) ||
        (t->state == T_BLOCKED && list_remove(&blocked, t))) {
        t->wait_result = -4;                     /* EINTR */
        ready_push(t);
    }
    spin_unlock_irqrestore(&sched_lock, f);
    return true;
}

void sched_check_kill(uint64_t cs)
{
    if ((cs & 3) == 3 && running && this_cpu()->current->kill_pending)
        thread_exit(this_cpu()->current->exit_code);
}

/* ------------------------------------------------------------ inspection */

bool sched_thread_info(size_t index, struct thread_info *out)
{
    uint64_t f = spin_lock_irqsave(&sched_lock);
    struct thread *t = all_threads;
    while (t && index--)
        t = t->all_next;
    if (t) {
        out->tid = t->tid;
        out->pid = t->proc ? t->proc->pid : 0;
        out->state = t->state;
        out->ticks = t->ticks;
        out->cpu = t->cpu_index;
        memcpy(out->name, t->name, sizeof(out->name));
    }
    spin_unlock_irqrestore(&sched_lock, f);
    return t != NULL;
}
