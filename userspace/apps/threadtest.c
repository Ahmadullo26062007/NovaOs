/* threadtest — mmap/munmap/mprotect, threads, futex mutex, futex timeouts
 * and per-thread TLS. Prints "threadtest: all checks passed". */
#include <nova.h>

static int failures;

static void check(int ok, const char *what)
{
    printf("threadtest: %-44s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok)
        failures++;
}

#define THREADS 4
#define ITERS   100000

static nova_mutex lock;
static volatile uint64_t counter;

struct tls_block {
    struct tls_block *self;      /* %fs:0 */
    int id;
};

static struct tls_block tls[THREADS + 1];
static volatile uint32_t cpus_seen;

static int worker(void *arg)
{
    int id = (int)(uintptr_t)arg;
    tls[id].self = &tls[id];
    tls[id].id = id;
    nova_set_tls(&tls[id]);
    int tls_ok = 1;
    for (int i = 0; i < ITERS; i++) {
        nova_mutex_lock(&lock);
        uint64_t v = counter;           /* non-atomic read-modify-write: only */
        for (volatile int k = 0; k < 3; k++)   /* correct under the mutex */
            ;
        counter = v + 1;
        nova_mutex_unlock(&lock);
        if ((i & 1023) == 0 && ((struct tls_block *)nova_tls())->id != id)
            tls_ok = 0;
        if ((i & 4095) == 0)
            __atomic_or_fetch(&cpus_seen, 1u << getcpu(), __ATOMIC_RELAXED);
    }
    return tls_ok ? 100 + id : -1;
}

int main(void)
{
    /* ---- mmap family ---- */
    uint8_t *a = mmap(NULL, 1 << 20, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS);
    check(a != MAP_FAILED, "mmap 1 MiB");
    int zero = 1;
    for (int i = 0; i < (1 << 20); i += 4096)
        zero &= a[i] == 0;
    a[0] = 1;
    a[(1 << 20) - 1] = 2;
    check(zero && a[0] == 1 && a[(1 << 20) - 1] == 2, "zeroed + writable");
    check(mprotect(a, 4096, PROT_READ) == 0 && a[0] == 1, "mprotect read-only (read still ok)");
    check(mprotect(a, 4096, PROT_READ | MPROT_WRITE | MPROT_EXEC) < 0, "W+X refused");
    check(mprotect(a, 4096, PROT_READ | MPROT_WRITE) == 0, "mprotect back to RW");
    a[1] = 3;
    check(munmap(a + 4096, 8192) == 0, "munmap a hole in the middle");
    uint8_t *b = mmap(a + 4096, 8192, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED);
    check(b == a + 4096 && b[0] == 0, "MAP_FIXED into the hole (fresh zero page)");
    check(munmap(a, 1 << 20) == 0, "munmap all");
    check(mmap(NULL, 1ull << 40, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS) == MAP_FAILED,
          "oversized mmap refused");

    /* ---- futex basics ---- */
    volatile uint32_t word = 5;
    check(futex(&word, FUTEX_WAIT, 4, 0) == -E_AGAIN, "futex wait, value changed -> EAGAIN");
    uint64_t t0 = uptime_ms();
    long r = futex(&word, FUTEX_WAIT, 5, 50);
    check(r == -E_TIMEDOUT && uptime_ms() - t0 >= 50, "futex wait timeout 50 ms");
    check(futex(&word, FUTEX_WAKE, 1, 0) == 0, "futex wake with no waiters -> 0");

    /* ---- threads + mutex + TLS ---- */
    tls[THREADS].self = &tls[THREADS];
    tls[THREADS].id = THREADS;
    nova_set_tls(&tls[THREADS]);
    nova_thread th[THREADS];
    int created = 1;
    for (int i = 0; i < THREADS; i++)
        created &= nova_thread_create(&th[i], worker, (void *)(uintptr_t)i) == 0;
    check(created, "create 4 threads");
    int results_ok = 1;
    for (int i = 0; i < THREADS; i++)
        results_ok &= nova_thread_join(&th[i]) == 100 + i;
    check(results_ok, "join: results + each thread kept its own TLS");
    check(counter == (uint64_t)THREADS * ITERS, "4 x 100000 increments under mutex exact");
    check(((struct tls_block *)nova_tls())->id == THREADS, "main thread TLS intact");
    check(nova_syscall(SYS_THREAD_CREATE, 0x1000, 0xffffffff80000000ull, 0) < 0,
          "thread with a kernel stack pointer refused");

    printf("threadtest: counter=%lu, tid=%d, threads ran on %d CPU(s)\n", (uint64_t)counter,
           gettid(), __builtin_popcount(cpus_seen));
    printf("threadtest: %s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
    return failures;
}
