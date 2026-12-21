/* racecopy — one thread keeps passing a buffer to system calls while
 * another thread unmaps and remaps that page. The kernel must answer with
 * EFAULT (or succeed) and never crash. */
#include <nova.h>

#define PAGE ((uint8_t *)0x0000180000000000ull)   /* fixed spot in the mmap window */

static volatile int stop;
static volatile uint64_t ok_calls, efaults;

static int flipper(void *arg)
{
    (void)arg;
    uint64_t flips = 0;
    while (!stop) {
        munmap(PAGE, PAGE_SIZE);
        mmap(PAGE, PAGE_SIZE, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED);
        flips++;
    }
    return (int)(flips > 0);
}

int main(void)
{
    mmap(PAGE, PAGE_SIZE, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED);
    nova_thread t;
    nova_thread_create(&t, flipper, NULL);
    uint64_t start = uptime_ms();
    while (uptime_ms() - start < 1500) {
        /* stat() writes into the page, open() reads a path from it. */
        long r1 = stat("/apps/hello", (struct nova_stat *)PAGE);
        long r2 = open((const char *)PAGE, O_RDONLY);
        if (r2 >= 0)
            close((int)r2);
        if (r1 == -E_FAULT || r2 == -E_FAULT)
            efaults++;
        else
            ok_calls++;
    }
    stop = 1;
    nova_thread_join(&t);
    printf("racecopy: survived, %lu calls ok, %lu returned EFAULT\n", (uint64_t)ok_calls,
           (uint64_t)efaults);
    return 0;
}
