/* NovaOS — scheduler (see nova/sched.h). */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/sched.h>
#include <nova/smp.h>
#include <nova/string.h>
#include <nova/timer.h>

extern void context_switch(uint64_t *save_rsp, uint64_t new_rsp);
extern void thread_trampoline(void);

static struct thread boot_thread;
static struct thread *current;
static struct thread *idle;
static struct thread *ready_head, *ready_tail;
static struct thread *sleepers;
static struct thread *blocked;          /* futex waiters */
static struct thread *all_threads;
static struct thread *zombies;         /* dead threads, freed after a switch */
static volatile bool need_resched;
static uint32_t slice_left;
static uint32_t next_tid;
static bool running;
static uint64_t switches;

__attribute__((weak)) void arch_thread_switch(struct thread *prev, struct thread *next)
{
    (void)prev;
    (void)next;
}

/* ------------------------------------------------------------ queues */

static void ready_push(struct thread *t)
{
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

/* ------------------------------------------------------------ switching */

__attribute__((weak)) void process_reap(struct thread *t)
{
    (void)t;
}

/* Runs on a different stack than any of the zombies. */
static void free_zombie(void)
{
    while (zombies) {
        struct thread *z = zombies;
        zombies = z->next;
        all_remove(z);
        if (z->proc)
            process_reap(z);             /* address space with the last thread */
        kfree(z->kstack);
        kfree(z->fpu);
        if (z != &boot_thread)
            kfree(z);
    }
}

static void add_zombie(struct thread *t)
{
    t->next = zombies;
    zombies = t;
}

/* Must be called with interrupts disabled. */
static void schedule(void)
{
    struct thread *prev = current;
    if (prev->state == T_RUNNING && prev != idle)
        ready_push(prev);

    struct thread *next = ready_pop();
    if (!next)
        next = prev->state == T_RUNNING ? prev : idle;

    need_resched = false;
    slice_left = SCHED_SLICE_MS;
    if (next == prev) {
        prev->state = T_RUNNING;
        return;
    }
    if (prev->state == T_DEAD)
        add_zombie(prev);
    else if (prev == idle)
        prev->state = T_READY;           /* idle is never queued, just parked */
    next->state = T_RUNNING;
    current = next;
    switches++;
    arch_thread_switch(prev, next);
    context_switch(&prev->rsp, next->rsp);
    /* Back in `prev` (possibly much later). */
    free_zombie();
}

/* First code a new thread runs (from thread_trampoline). */
void sched_thread_start(void);
void sched_thread_start(void)
{
    free_zombie();
    cpu_sti();
}

/* ------------------------------------------------------------ API */

static void idle_main(void *arg)
{
    (void)arg;
    for (;;)
        cpu_sti_hlt();
}

void sched_init(void)
{
    boot_thread.tid = next_tid++;
    snprintf(boot_thread.name, sizeof(boot_thread.name), "kmain");
    boot_thread.state = T_RUNNING;
    boot_thread.fpu = fpu_alloc_state();
    boot_thread.all_next = NULL;
    all_threads = &boot_thread;
    current = &boot_thread;

    idle = thread_create("idle", idle_main, NULL);
    if (!idle)
        panic("sched: cannot create the idle thread");
    /* The idle thread is never in the ready queue. */
    uint64_t f = irq_save();
    struct thread **pp = &ready_head;
    while (*pp && *pp != idle)
        pp = &(*pp)->next;
    if (*pp) {
        *pp = idle->next;
        if (ready_tail == idle) {
            ready_tail = NULL;
            for (struct thread *t = ready_head; t; t = t->next)
                ready_tail = t;
        }
    }
    idle->next = NULL;
    idle->state = T_READY;
    slice_left = SCHED_SLICE_MS;
    running = true;
    irq_restore(f);
    klog("sched", "running: round-robin, %d ms slice, BSP only", SCHED_SLICE_MS);
}

bool sched_running(void) { return running; }
struct thread *sched_current(void) { return current; }
uint64_t sched_switch_count(void) { return switches; }

struct thread *thread_create(const char *name, void (*fn)(void *), void *arg)
{
    return thread_create_for(name, fn, arg, NULL);
}

struct thread *thread_create_for(const char *name, void (*fn)(void *), void *arg,
                                 struct process *proc)
{
    struct thread *t = kcalloc(1, sizeof(*t));
    void *stack = kmalloc(KSTACK_SIZE);
    if (!t || !stack) {
        kfree(t);
        kfree(stack);
        return NULL;
    }
    snprintf(t->name, sizeof(t->name), "%s", name);
    t->kstack = stack;
    t->fpu = fpu_alloc_state();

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

    t->proc = proc;                            /* before it can run */
    uint64_t f = irq_save();
    t->tid = next_tid++;
    t->all_next = all_threads;
    all_threads = t;
    ready_push(t);
    irq_restore(f);
    return t;
}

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
    current->wake_ms = timer_uptime_ms() + (ms ? ms : 1);
    current->state = T_SLEEPING;
    current->next = sleepers;
    sleepers = current;
    schedule();
    irq_restore(f);
}

void thread_exit(int code)
{
    cpu_cli();
    current->exit_code = code;
    current->state = T_DEAD;
    schedule();
    panic("thread_exit: dead thread was scheduled again");
}

void sched_tick(void)
{
    if (!running)
        return;
    current->ticks++;

    uint64_t now = timer_uptime_ms();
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

    if (current == idle && ready_head)
        need_resched = true;
    else if (slice_left && --slice_left == 0)
        need_resched = true;
}

void sched_preempt_point(void)
{
    if (need_resched && running && smp_current()->index == 0)
        schedule();
}

struct thread *sched_thread_at(size_t index)
{
    struct thread *t = all_threads;
    while (t && index--)
        t = t->all_next;
    return t;
}

bool thread_kill(struct thread *t, int code)
{
    if (!t->proc)
        return false;
    uint64_t f = irq_save();
    if (t->state == T_DEAD || t->kill_pending) {
        irq_restore(f);
        return t->state != T_DEAD;
    }
    t->kill_pending = true;
    t->exit_code = code;
    /* Interrupt a sleep / futex wait so it notices soon. */
    if (t->state == T_SLEEPING || t->state == T_BLOCKED) {
        struct thread **pp = t->state == T_SLEEPING ? &sleepers : &blocked;
        for (; *pp; pp = &(*pp)->next)
            if (*pp == t) {
                *pp = t->next;
                t->wait_result = -4;             /* EINTR */
                ready_push(t);
                break;
            }
    }
    irq_restore(f);
    return true;
}

void sched_check_kill(uint64_t cs)
{
    if ((cs & 3) == 3 && running && current->kill_pending)
        thread_exit(current->exit_code);
}

int sched_block_locked(uint64_t key1, uint64_t key2, uint64_t timeout_ms)
{
    current->wait_key1 = key1;
    current->wait_key2 = key2;
    current->wait_result = 0;
    current->wake_ms = timeout_ms ? timer_uptime_ms() + timeout_ms : 0;
    current->state = T_BLOCKED;
    current->next = blocked;
    blocked = current;
    schedule();
    return current->wait_result;
}

int sched_wake(uint64_t key1, uint64_t key2, int max)
{
    uint64_t f = irq_save();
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
    irq_restore(f);
    return n;
}
