/* memfault — writes to memory it made read-only: must be killed. */
#include <nova.h>

int main(void)
{
    volatile uint8_t *p = mmap(NULL, 4096, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS);
    p[0] = 1;
    mprotect((void *)p, 4096, PROT_READ);
    printf("memfault: writing to a read-only page at %p...\n", (void *)p);
    p[0] = 2;
    printf("memfault: write succeeded - mprotect is BROKEN\n");
    return 1;
}
