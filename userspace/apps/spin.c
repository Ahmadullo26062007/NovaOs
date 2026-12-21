/* spin — burns the CPU for ~3 s without ever yielding. The desktop and the
 * shell must stay responsive: that only works with preemption. */
#include <nova.h>

int main(void)
{
    uint64_t start = uptime_ms(), last = start;
    volatile uint64_t n = 0;
    while (uptime_ms() - start < 3000) {
        n++;
        if (uptime_ms() - last >= 1000) {
            last = uptime_ms();
            printf("spin[%d]: still running (%lu iterations)\n", getpid(), (uint64_t)n);
        }
    }
    printf("spin[%d]: finished\n", getpid());
    return 0;
}
