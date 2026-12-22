/* NovaOS — self tests run on every boot (cheap) and opt-in fault tests. */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <nova/blockdev.h>
#include <nova/gfx.h>
#include <nova/heap.h>
#include <nova/sched.h>
#include <nova/smp.h>
#include <nova/process.h>
#include <nova/timer.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pmm.h>
#include <nova/selftest.h>
#include <nova/string.h>
#include <nova/vmm.h>

#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            klog("test", "FAILED: %s (%s:%d)", #cond, __FILE__, __LINE__); \
            return false;                                             \
        }                                                             \
    } while (0)

bool selftest_pmm(void)
{
    size_t before = pmm_free_count();
    uint64_t a = pmm_alloc_page(), b = pmm_alloc_page(), c = pmm_alloc_pages(4);
    CHECK(a && b && c);
    CHECK(a != b && (a % PAGE_SIZE) == 0 && (c % PAGE_SIZE) == 0);
    CHECK(c + 4 * PAGE_SIZE <= a || a + PAGE_SIZE <= c);   /* no overlap */
    CHECK(pmm_free_count() == before - 6);

    /* The memory must be really usable through the HHDM. */
    uint64_t *p = phys_to_virt(a);
    p[0] = 0x1122334455667788ull;
    p[511] = ~p[0];
    CHECK(p[0] == 0x1122334455667788ull && p[511] == ~0x1122334455667788ull);

    pmm_free_page(a);
    pmm_free_page(b);
    pmm_free_pages(c, 4);
    CHECK(pmm_free_count() == before);
    klog("test", "pmm: alloc/free/contiguous OK");
    return true;
}

extern char __text_start[], __rodata_start[];

bool selftest_vmm(void)
{
    /* Kernel text must translate to the physical kernel image. */
    CHECK(vmm_translate((uint64_t)__text_start) != (uint64_t)-1);

    /* Map a fresh page at an unused address, use it, unmap it. */
    uint64_t virt = VMM_HEAP_BASE + VMM_HEAP_MAX - PAGE_SIZE;
    uint64_t phys = pmm_alloc_page();
    CHECK(phys);
    CHECK(vmm_translate(virt) == (uint64_t)-1);
    CHECK(vmm_map_page(virt, phys, VMM_WRITE));
    CHECK(vmm_translate(virt + 0x123) == phys + 0x123);
    volatile uint32_t *v = (volatile uint32_t *)virt;
    *v = 0xC0FFEE;
    CHECK(*(volatile uint32_t *)phys_to_virt(phys) == 0xC0FFEE);
    CHECK(vmm_unmap_page(virt) == phys);
    CHECK(vmm_translate(virt) == (uint64_t)-1);
    pmm_free_page(phys);
    klog("test", "vmm: translate/map/unmap OK");
    return true;
}

bool selftest_heap(void)
{
    struct heap_stats s0, s1;
    heap_get_stats(&s0);

    void *ptrs[32];
    for (int i = 0; i < 32; i++) {
        size_t sz = (size_t)(i * 37 + 1);
        ptrs[i] = kmalloc(sz);
        CHECK(ptrs[i] && ((uintptr_t)ptrs[i] & 15) == 0);
        memset(ptrs[i], i, sz);
    }
    for (int i = 0; i < 32; i++) {
        uint8_t *b = ptrs[i];
        CHECK(b[0] == i && b[i * 37] == i);      /* no overlap */
    }
    /* Free every other block, then the rest: everything must coalesce. */
    for (int i = 0; i < 32; i += 2)
        kfree(ptrs[i]);
    for (int i = 1; i < 32; i += 2)
        kfree(ptrs[i]);

    /* Larger than the initial heap: forces growth. */
    uint8_t *big = kmalloc(256 * 1024);
    CHECK(big);
    big[0] = 1;
    big[256 * 1024 - 1] = 2;
    big = krealloc(big, 300 * 1024);
    CHECK(big && big[0] == 1 && big[256 * 1024 - 1] == 2);
    kfree(big);

    uint32_t *z = kcalloc(100, sizeof(uint32_t));
    CHECK(z && z[0] == 0 && z[99] == 0);
    kfree(z);

    heap_get_stats(&s1);
    CHECK(s1.used_bytes == s0.used_bytes);
    CHECK(s1.free_block_count == 1);
    klog("test", "heap: alloc/free/coalesce/grow/realloc OK (%zu KiB mapped)",
         s1.mapped_bytes >> 10);
    return true;
}

bool selftest_gfx(void)
{
    struct rect a = rect_make(0, 0, 10, 10), b = rect_make(5, 5, 10, 10);
    struct rect i = rect_intersect(a, b), u = rect_union(a, b);
    CHECK(i.x == 5 && i.y == 5 && i.w == 5 && i.h == 5);
    CHECK(u.x == 0 && u.y == 0 && u.w == 15 && u.h == 15);
    CHECK(rect_empty(rect_intersect(a, rect_make(20, 20, 5, 5))));

    struct surface s;
    CHECK(surface_alloc(&s, 16, 8));
    gfx_fill(&s, rect_make(-5, -5, 100, 100), RGB(1, 2, 3));     /* clipped */
    CHECK(s.px[0] == RGB(1, 2, 3) && s.px[16 * 8 - 1] == RGB(1, 2, 3));

    s.clip = rect_make(4, 2, 4, 2);                              /* clip rect */
    gfx_fill(&s, rect_make(0, 0, 16, 8), RGB(9, 9, 9));
    CHECK(s.px[2 * 16 + 4] == RGB(9, 9, 9) && s.px[2 * 16 + 3] == RGB(1, 2, 3));
    CHECK(s.px[4 * 16 + 4] == RGB(1, 2, 3));
    surface_reset_clip(&s);

    gfx_fill(&s, rect_make(0, 0, 16, 8), RGB(0, 0, 0));          /* blending */
    gfx_fill_blend(&s, rect_make(0, 0, 1, 1), ARGB(128, 255, 255, 255));
    uint32_t v = s.px[0] & 0xFF;
    CHECK(v >= 127 && v <= 129);

    struct surface sub = surface_sub(&s, rect_make(8, 4, 8, 4)); /* sub-surface */
    gfx_fill(&sub, rect_make(0, 0, 1, 1), RGB(7, 7, 7));
    CHECK(s.px[4 * 16 + 8] == RGB(7, 7, 7));

    CHECK(gfx_text_width("abc", 2) == 48 && gfx_font_height(1) == 16);
    surface_free(&s);
    klog("test", "gfx: rect math, clipping, blending, sub-surfaces OK");
    return true;
}

bool selftest_address_space(void)
{
    size_t free0 = pmm_free_count();
    struct address_space *as = vmm_space_create();
    CHECK(as);
    uint64_t frame = pmm_alloc_page_zeroed();
    CHECK(frame);
    const uint64_t uva = 0x400000;
    CHECK(vmm_space_map(as, uva, frame, VMM_WRITE));
    CHECK(!vmm_space_map(as, 0xffff800000001000ull, frame, 0));   /* kernel half refused */
    CHECK(vmm_space_translate(as, uva + 8) == frame + 8);
    CHECK(vmm_space_check(as, uva, 4096, true));
    CHECK(!vmm_space_check(as, uva, 4097, false));                /* crosses into unmapped */
    CHECK(!vmm_space_check(as, (uint64_t)__text_start, 1, false)); /* kernel is not user */

    vmm_space_activate(as);
    *(volatile uint64_t *)uva = 0xABCDEF;                         /* through the new tables */
    CHECK(*(volatile uint64_t *)((uint8_t *)__text_start) != 0);  /* kernel still mapped */
    vmm_space_activate(NULL);
    CHECK(*(volatile uint64_t *)phys_to_virt(frame) == 0xABCDEF);
    CHECK(vmm_translate(uva) == (uint64_t)-1);                     /* not in kernel space */

    vmm_space_destroy(as);                                        /* frees frame + tables */
    CHECK(pmm_free_count() == free0);
    klog("test", "address spaces: create/map/check/activate/destroy OK");
    return true;
}

/* Scheduler: one more never-yielding spinner than there are CPUs, plus a
 * thread that yields. Every one of them only makes progress if time slices
 * really rotate (preemption); on SMP they must also spread over CPUs. */
#define ST_MAX 9
static volatile uint64_t st_count[ST_MAX], st_coop;
static volatile uint32_t st_cpus;
static volatile bool st_stop;

static void st_coop_main(void *arg)
{
    (void)arg;
    while (!st_stop) {
        st_coop++;
        sched_yield();
    }
}

static void st_spin_main(void *arg)
{
    uintptr_t i = (uintptr_t)arg;
    while (!st_stop) {
        st_count[i]++;
        __atomic_or_fetch(&st_cpus, 1u << this_cpu()->index, __ATOMIC_RELAXED);
    }
}

static void st_exit_main(void *arg)
{
    (void)arg;
    thread_exit(42);
}

bool selftest_sched(void)
{
    uint64_t sw0 = sched_switch_count();
    uint32_t spinners = smp_online_count() + 1;
    if (spinners > ST_MAX)
        spinners = ST_MAX;
    for (uint32_t i = 0; i < spinners; i++)
        CHECK(thread_create("test-spin", st_spin_main, (void *)(uintptr_t)i));
    CHECK(thread_create("test-coop", st_coop_main, NULL));

    sched_sleep_ms(150);                       /* let them compete */
    uint64_t coop = st_coop;
    uint64_t counts[ST_MAX];
    for (uint32_t i = 0; i < spinners; i++)
        counts[i] = st_count[i];
    st_stop = true;
    sched_sleep_ms(40);                        /* let them exit */

    CHECK(coop > 0);
    for (uint32_t i = 0; i < spinners; i++)
        CHECK(counts[i] > 0);                  /* nobody starved */
    CHECK(sched_switch_count() - sw0 >= 10);   /* time slices really rotate */
    uint32_t used = (uint32_t)__builtin_popcount(st_cpus);
    if (smp_online_count() > 1)
        CHECK(used > 1);                       /* work spread over CPUs */

    /* Threads must be gone (freed) after exiting. */
    struct thread_info ti;
    for (size_t i = 0; sched_thread_info(i, &ti); i++)
        CHECK(strcmp(ti.name, "test-coop") && strcmp(ti.name, "test-spin"));
    CHECK(thread_create("test-exit", st_exit_main, NULL));
    sched_sleep_ms(5);
    klog("test", "sched: %u spinners + 1 yielder all progressed, %lu switches, "
         "work ran on %u CPU(s)", spinners, sched_switch_count() - sw0, used);
    return true;
}

static bool wait_no_processes(uint64_t timeout_ms)
{
    uint64_t until = timer_uptime_ms() + timeout_ms;
    while (process_at(0)) {
        if (timer_uptime_ms() > until)
            return false;
        sched_sleep_ms(5);
    }
    sched_sleep_ms(5);          /* let the scheduler free the zombies */
    return true;
}

/* Processes must give back every page: address space, page tables, kernel
 * stack and bookkeeping — after a normal exit and after a kill. */
int selftest_processes(void)
{
    bool have = false;
    for (size_t i = 0; i < program_count(); i++)
        if (!strcmp(program_name(i), "hello"))
            have = true;
    if (!have)
        return 0;

    CHECK(process_spawn("hello") > 0);             /* warm-up (heap growth) */
    CHECK(wait_no_processes(2000));
    size_t free0 = pmm_free_count();
    struct heap_stats h0, h1;
    heap_get_stats(&h0);

    for (int i = 0; i < 3; i++) {
        CHECK(process_spawn("hello") > 0);
        CHECK(wait_no_processes(2000));
    }
    int pid = process_spawn("spin");
    CHECK(pid > 0);
    sched_sleep_ms(30);
    CHECK(process_kill((uint32_t)pid) == 0);
    CHECK(wait_no_processes(500));

    /* Multi-threaded process with threads blocked in futex waits. */
    bool have_hang = false;
    for (size_t i = 0; i < program_count(); i++)
        if (!strcmp(program_name(i), "threadhang"))
            have_hang = true;
    if (have_hang) {
        pid = process_spawn("threadhang");
        CHECK(pid > 0);
        sched_sleep_ms(60);
        struct process_info pi;
        CHECK(process_info(0, &pi) && pi.nthreads == 4);
        CHECK(process_kill((uint32_t)pid) == 0);
        CHECK(wait_no_processes(500));
    }
    CHECK(process_spawn("nosuchprogram") == -2);

    /* Teardown may still be finishing on another CPU (the process leaves
     * the list before its pages are freed): wait for the counts to return.
     * A real leak never gets there and still fails. */
    uint64_t until = timer_uptime_ms() + 1000;
    for (;;) {
        heap_get_stats(&h1);
        if ((pmm_free_count() == free0 && h1.used_bytes == h0.used_bytes) ||
            timer_uptime_ms() > until)
            break;
        sched_sleep_ms(10);
    }
    if (pmm_free_count() != free0 || h1.used_bytes != h0.used_bytes)
        klog("test", "leak: %ld frames, %ld heap bytes", (long)free0 - (long)pmm_free_count(),
             (long)h1.used_bytes - (long)h0.used_bytes);
    CHECK(pmm_free_count() == free0);
    CHECK(h1.used_bytes == h0.used_bytes);
    klog("test", "processes: spawn/exit/kill leak-free (%zu frames free)", free0);
    return 1;
}

/* Disk test: runs only on the special image made by tools/test-disk.py
 * (signature in sector 0), so it can never touch a real disk's data. */
#define TD_SIGNATURE   "NOVAOS-TESTDISK"
#define TD_READ_COUNT  300          /* > one 64 KiB bounce buffer */
#define TD_WRITE_LBA   1000
#define TD_WRITE_COUNT 3

static uint8_t td_read_byte(uint64_t k, unsigned i)
{
    if (i < 8)
        return (uint8_t)(k >> (8 * i));
    return (uint8_t)(k + i);
}

static uint8_t td_write_byte(uint64_t k, unsigned i)
{
    return (uint8_t)((k * 7 + i) ^ 0xA5);
}

int selftest_disk(void)
{
    for (size_t d = 0; d < blockdev_count(); d++) {
        struct block_device *dev = blockdev_get(d);
        if (dev->sector_size != 512)
            continue;
        uint8_t *buf = kmalloc(TD_READ_COUNT * 512);
        CHECK(buf);
        if (blockdev_read(dev, 0, 1, buf) != 0 ||
            memcmp(buf, TD_SIGNATURE, sizeof(TD_SIGNATURE)) != 0) {
            kfree(buf);
            continue;                       /* not the test disk */
        }
        klog("test", "%s: test disk found, running read/write test", dev->name);

        /* Multi-command read (sectors 1..300) against the known pattern. */
        CHECK(blockdev_read(dev, 1, TD_READ_COUNT, buf) == 0);
        for (unsigned s = 0; s < TD_READ_COUNT; s++)
            for (unsigned i = 0; i < 512; i++)
                CHECK(buf[s * 512 + i] == td_read_byte(s + 1, i));

        /* Read-only disk (safety policy): the write must be refused. */
        if (!dev->writable) {
            CHECK(blockdev_write(dev, TD_WRITE_LBA, TD_WRITE_COUNT, buf) == -2);
            kfree(buf);
            klog("test", "disk self-test: PASS (%s, read-only: write refused)", dev->name);
            return 1;
        }

        /* Write, read back, compare. */
        for (unsigned s = 0; s < TD_WRITE_COUNT; s++)
            for (unsigned i = 0; i < 512; i++)
                buf[s * 512 + i] = td_write_byte(TD_WRITE_LBA + s, i);
        CHECK(blockdev_write(dev, TD_WRITE_LBA, TD_WRITE_COUNT, buf) == 0);
        memset(buf, 0, TD_WRITE_COUNT * 512);
        CHECK(blockdev_read(dev, TD_WRITE_LBA, TD_WRITE_COUNT, buf) == 0);
        for (unsigned s = 0; s < TD_WRITE_COUNT; s++)
            for (unsigned i = 0; i < 512; i++)
                CHECK(buf[s * 512 + i] == td_write_byte(TD_WRITE_LBA + s, i));

        /* Out-of-range access must be refused. */
        CHECK(blockdev_read(dev, dev->sector_count, 1, buf) != 0);

        kfree(buf);
        klog("test", "disk self-test: PASS (%s)", dev->name);
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- KTEST */

#ifdef NOVA_KTEST
static const char rodata_victim[16] = "read-only data";
static uint8_t data_victim[16];   /* filled with 'ret' at run time */

void ktest_run(void)
{
    const char *t = NOVA_KTEST;
    klog("ktest", "running fault test '%s'", t);

    if (!strcmp(t, "legacy") || !strcmp(t, "textmode")) {
        return;   /* not fault tests: they only add command-line options */
    } else if (!strcmp(t, "spawnrace")) {
        return;   /* process.c sleeps after each spawn; the boot self-test checks it */
    } else if (!strcmp(t, "panic")) {
        panic("panic test requested (built with KTEST=panic)");
    } else if (!strcmp(t, "int3")) {
        __asm__ volatile("int3");
        klog("ktest", "int3: execution continued after breakpoint");
    } else if (!strcmp(t, "divzero")) {
        volatile int zero = 0;
        volatile int r = 42 / zero;
        (void)r;
    } else if (!strcmp(t, "pagefault")) {
        volatile uint64_t *bad = (volatile uint64_t *)0xdead0000ull;
        (void)*bad;
    } else if (!strcmp(t, "wx")) {
        /* Writing to .rodata must fault: kernel W^X is enforced. */
        *(volatile char *)&rodata_victim[0] = 'X';
    } else if (!strcmp(t, "nx")) {
        /* Executing writable data must fault: NX is enforced. The runtime
         * store keeps the array in .data/.bss (never folded into .rodata). */
        *(volatile uint8_t *)&data_victim[0] = 0xC3;   /* ret */
        klog("ktest", "jumping to data at %p", (void *)data_victim);
        ((void (*)(void))(uintptr_t)data_victim)();
    } else if (!strcmp(t, "smap") || !strcmp(t, "smep")) {
        /* A user page in a fresh address space; the kernel then touches it
         * directly (SMAP) or jumps into it (SMEP): both must fault. */
        struct address_space *as = vmm_space_create();
        uint64_t frame = pmm_alloc_page_zeroed();
        *(uint8_t *)phys_to_virt(frame) = 0xC3;                  /* ret */
        vmm_space_map(as, 0x400000, frame, !strcmp(t, "smep") ? VMM_EXEC : VMM_WRITE);
        vmm_space_activate(as);
        klog("ktest", "kernel %s user page 0x400000",
             !strcmp(t, "smap") ? "reads" : "executes");
        if (!strcmp(t, "smap"))
            (void)*(volatile uint8_t *)0x400000ull;
        else
            ((void (*)(void))0x400000ull)();
        klog("ktest", "%s did not fault: protection is OFF", t);
    } else if (!strcmp(t, "ud")) {
        __asm__ volatile("ud2");
    } else {
        panic("unknown KTEST '%s'", t);
    }
    klog("ktest", "test '%s' finished without a fatal fault", t);
}
#else
void ktest_run(void) {}
#endif
