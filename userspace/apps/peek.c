/* peek — tries to read kernel memory. Must be killed by a page fault. */
#include <nova.h>

int main(void)
{
    printf("peek: reading kernel memory at 0xffffffff80001000...\n");
    volatile uint64_t v = *(volatile uint64_t *)0xffffffff80001000ull;
    printf("peek: read %lx — isolation is BROKEN\n", (uint64_t)v);
    return 1;
}
