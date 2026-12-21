/* NovaOS SDK — mmap family, threads, futex-based mutex, TLS. */
#include <nova.h>

void *mmap(void *addr, size_t len, int prot, int flags)
{
    long r = nova_syscall6(SYS_MMAP, (long)addr, (long)len, prot, flags, 0, 0);
    return r < 0 ? MAP_FAILED : (void *)r;
}

int munmap(void *addr, size_t len) { return (int)nova_syscall(SYS_MUNMAP, (long)addr, (long)len, 0); }
int mprotect(void *addr, size_t len, int prot)
{
    return (int)nova_syscall(SYS_MPROTECT, (long)addr, (long)len, prot);
}

long futex(volatile uint32_t *addr, int op, uint32_t val, uint64_t timeout_ms)
{
    return nova_syscall6(SYS_FUTEX, (long)addr, op, (long)val, (long)timeout_ms, 0, 0);
}

int gettid(void) { return (int)nova_syscall(SYS_GETTID, 0, 0, 0); }
int getcpu(void) { return (int)nova_syscall(SYS_GETCPU, 0, 0, 0); }

void thread_exit(int code)
{
    nova_syscall(SYS_THREAD_EXIT, code, 0, 0);
    for (;;)
        ;
}

int nova_set_tls(void *block) { return (int)nova_syscall(SYS_SET_TLS, (long)block, 0, 0); }

/* First code of a new thread (the kernel passes `t` in rdi). */
static void thread_entry(nova_thread *t)
{
    t->result = t->fn(t->arg);
    __atomic_store_n(&t->done, 1, __ATOMIC_RELEASE);
    futex(&t->done, FUTEX_WAKE, 1, 0);
    thread_exit(0);
}

#define STACK_SIZE (64 * 1024)

int nova_thread_create(nova_thread *t, int (*fn)(void *), void *arg)
{
    size_t total = STACK_SIZE + PAGE_SIZE;
    uint8_t *m = mmap(NULL, total, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS);
    if (m == MAP_FAILED)
        return -E_NOMEM;
    mprotect(m, PAGE_SIZE, PROT_NONE);                 /* guard page */
    t->done = 0;
    t->fn = fn;
    t->arg = arg;
    t->stack = m;
    t->stack_size = total;
    /* ABI: at function entry rsp % 16 == 8 (as if a call pushed a return). */
    uint64_t top = ((uint64_t)(m + total) & ~15ull) - 8;
    long tid = nova_syscall(SYS_THREAD_CREATE, (long)thread_entry, (long)top, (long)t);
    if (tid < 0) {
        munmap(m, total);
        return (int)tid;
    }
    t->tid = (int)tid;
    return 0;
}

int nova_thread_join(nova_thread *t)
{
    while (!__atomic_load_n(&t->done, __ATOMIC_ACQUIRE))
        futex(&t->done, FUTEX_WAIT, 0, 0);
    /* The thread may still be on its way out of the kernel: its stack is
     * left mapped (it is reused or freed with the process). */
    return t->result;
}

/* Classic three-state futex mutex: 0 free, 1 locked, 2 locked + waiters. */
void nova_mutex_lock(nova_mutex *m)
{
    uint32_t c = 0;
    if (__atomic_compare_exchange_n(&m->state, &c, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
    if (c != 2)
        c = __atomic_exchange_n(&m->state, 2, __ATOMIC_ACQUIRE);
    while (c != 0) {
        futex(&m->state, FUTEX_WAIT, 2, 0);
        c = __atomic_exchange_n(&m->state, 2, __ATOMIC_ACQUIRE);
    }
}

void nova_mutex_unlock(nova_mutex *m)
{
    if (__atomic_fetch_sub(&m->state, 1, __ATOMIC_RELEASE) != 1) {
        __atomic_store_n(&m->state, 0, __ATOMIC_RELEASE);
        futex(&m->state, FUTEX_WAKE, 1, 0);
    }
}
