/* NovaOS — sleeping lock for code that performs I/O.
 *
 * Spinlocks disable interrupts, but disk drivers wait on the timer, so
 * long operations (file systems, block devices) use this instead: waiting
 * threads yield the CPU. Scheduling is single-CPU (Phase 5), so a plain
 * atomic flag + yield is enough; before the scheduler starts it spins.
 */
#ifndef NOVA_MUTEX_H
#define NOVA_MUTEX_H

#include <stdbool.h>
#include <nova/sched.h>

typedef struct {
    volatile int locked;
} mutex_t;

#define MUTEX_INIT { 0 }

static inline void mutex_lock(mutex_t *m)
{
    while (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE)) {
        if (sched_running())
            sched_yield();
        else
            __asm__ volatile("pause");
    }
}

static inline void mutex_unlock(mutex_t *m)
{
    __atomic_store_n(&m->locked, 0, __ATOMIC_RELEASE);
}

#endif
