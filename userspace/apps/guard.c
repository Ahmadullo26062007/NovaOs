/* guard — a thread recurses until its stack hits the guard page. The whole
 * process (including the main thread blocked in join) must be killed. */
#include <nova.h>

static volatile int keep_going = 1;

static int depth(int n)
{
    volatile char pad[512];
    pad[0] = (char)n;
    if (!keep_going)
        return pad[0];
    return depth(n + 1) + pad[0];
}

static int overflow(void *arg)
{
    (void)arg;
    printf("guard: thread %d recursing...\n", gettid());
    return depth(0);
}

int main(void)
{
    nova_thread t;
    nova_thread_create(&t, overflow, NULL);
    nova_thread_join(&t);
    printf("guard: survived a stack overflow - guard page is BROKEN\n");
    return 1;
}
