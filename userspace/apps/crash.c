/* crash — writes to address 0. Only this process may die. */
#include <nova.h>

int main(void)
{
    printf("crash: writing to a NULL pointer...\n");
    *(volatile int *)0 = 1;
    printf("crash: this line must never appear\n");
    return 0;
}
