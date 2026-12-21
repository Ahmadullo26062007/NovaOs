/* tlbtest — TLB shootdown across CPUs. A thread keeps reading a page on
 * one CPU; the main thread (normally on another CPU) makes the page
 * inaccessible. With a correct shootdown the reader faults at once and
 * the whole process is killed before main can report anything. A stale
 * TLB lets the reader go on, and main reports it. */
#include <nova.h>

static volatile uint8_t *page;
static volatile int reader_cpu = -1;
static volatile uint64_t reads;

static int reader(void *arg)
{
    (void)arg;
    reader_cpu = getcpu();
    for (;;) {
        (void)page[0];
        reads++;
    }
}

int main(void)
{
    page = mmap(NULL, PAGE_SIZE, PROT_READ | MPROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS);
    page[0] = 1;
    nova_thread t;
    nova_thread_create(&t, reader, NULL);
    while (reads < 1000000)
        sleep_ms(10);
    printf("tlbtest: reader on CPU %d, main on CPU %d; revoking access to %p\n",
           reader_cpu, getcpu(), (void *)page);
    mprotect((void *)page, PAGE_SIZE, PROT_NONE);
    /* mprotect has returned: every CPU must have flushed already. Measure
     * the reader during a short window right now (no syscalls, no sleep:
     * a later CR3 reload on the reader's CPU must not hide the bug). */
    uint64_t before = reads;
    for (volatile int i = 0; i < 300000; i++)
        ;
    uint64_t delta = reads - before;
    if (delta == 0) {
        printf("tlbtest: 0 reads after access was revoked - shootdown OK\n");
        return 0;
    }
    printf("tlbtest: reader did %lu reads after access was revoked - STALE TLB, "
           "shootdown BROKEN\n", delta);
    return 1;
}
