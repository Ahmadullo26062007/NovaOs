/* threadhang — three threads block forever on a futex, the main thread
 * sleeps. Used to test that "kill" ends blocked threads too. */
#include <nova.h>

static volatile uint32_t never;

static int blocker(void *arg)
{
    (void)arg;
    for (;;)
        futex(&never, FUTEX_WAIT, 0, 0);
}

int main(void)
{
    static nova_thread t[3];
    for (int i = 0; i < 3; i++)
        nova_thread_create(&t[i], blocker, NULL);
    printf("threadhang: ready (4 threads)\n");
    for (;;)
        sleep_ms(1000);
}
