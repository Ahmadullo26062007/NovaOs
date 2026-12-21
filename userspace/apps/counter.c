/* counter — prints a few lines with pauses (tests SYS_SLEEP). */
#include <nova.h>

int main(void)
{
    for (int i = 1; i <= 5; i++) {
        printf("counter[%d]: %d\n", getpid(), i);
        sleep_ms(300);
    }
    printf("counter[%d]: done\n", getpid());
    return 5;
}
