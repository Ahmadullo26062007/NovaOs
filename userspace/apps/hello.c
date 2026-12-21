/* hello — the first NovaOS user program. */
#include <nova.h>

int main(void)
{
    printf("Hello from userspace! I am pid %d, uptime %lu ms.\n", getpid(),
           uptime_ms());
    return 0;
}
