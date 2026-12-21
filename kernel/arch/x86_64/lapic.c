/* NovaOS — local APIC: registers, EOI, LINT configuration and timer. */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/lapic.h>
#include <arch/x86_64/pit.h>
#include <nova/kprintf.h>
#include <nova/smp.h>
#include <nova/sched.h>
#include <nova/timer.h>
#include <nova/vmm.h>

#define LAPIC_ID        0x020
#define LAPIC_VERSION   0x030
#define LAPIC_TPR       0x080
#define LAPIC_EOI       0x0B0
#define LAPIC_SVR       0x0F0
#define LAPIC_ICR_LOW   0x300
#define LAPIC_ICR_HIGH  0x310
#define LAPIC_LVT_TIMER 0x320
#define LAPIC_LINT0     0x350
#define LAPIC_LINT1     0x360
#define LAPIC_TIMER_INIT 0x380
#define LAPIC_TIMER_CUR 0x390
#define LAPIC_TIMER_DIV 0x3E0

#define LVT_MASKED    (1u << 16)
#define LVT_PERIODIC  (1u << 17)
#define LVT_EXTINT    (7u << 8)
#define LVT_NMI       (4u << 8)

#define TIMER_DIV_16  0x3

static volatile uint32_t *regs;
static uint64_t ticks_per_ms;
static uint32_t timer_initial;     /* programmed count, shared by all CPUs */

static inline uint32_t rd(uint32_t reg) { return regs[reg / 4]; }
static inline void wr(uint32_t reg, uint32_t v) { regs[reg / 4] = v; }

bool lapic_init(uint64_t madt_phys)
{
    uint64_t msr = rdmsr(MSR_APIC_BASE);
    if (!(msr & (1ull << 11))) {
        klog("lapic", "local APIC is globally disabled");
        return false;
    }
    uint64_t phys = madt_phys ? madt_phys : (msr & 0xFFFFFF000ull);
    regs = vmm_map_mmio(phys, 4096);

    wr(LAPIC_TPR, 0);
    wr(LAPIC_SVR, 0x100 | SPURIOUS_VECTOR);     /* software enable */
    klog("lapic", "id %u, version %#x, phys %#lx", lapic_id(),
         rd(LAPIC_VERSION) & 0xFF, phys);
    return true;
}

bool lapic_present(void) { return regs != NULL; }
uint32_t lapic_id(void) { return regs ? rd(LAPIC_ID) >> 24 : 0; }

void lapic_eoi(void)
{
    wr(LAPIC_EOI, 0);
}

void lapic_enable_virtual_wire(void)
{
    wr(LAPIC_LINT0, LVT_EXTINT);
    wr(LAPIC_LINT1, LVT_NMI);
}

void lapic_disable_virtual_wire(void)
{
    wr(LAPIC_LINT0, LVT_MASKED);
    wr(LAPIC_LINT1, LVT_NMI);
}

/* Every CPU counts its own ticks; only the BSP drives the global clock. */
static void lapic_timer_irq(struct interrupt_frame *f)
{
    (void)f;
    struct cpu *c = this_cpu();
    c->local_ticks++;
    if (c->index == 0)
        timer_tick();                     /* global clock + BSP scheduling */
    else
        sched_tick();                     /* this AP's time slice */
    lapic_eoi();
}

/* Counts LAPIC timer decrements during a PIT-measured 10 ms window.
 * The smallest of several runs is used (least disturbed by the host). */
static uint64_t calibrate(void)
{
    uint64_t best = 0;
    for (int run = 0; run < 3; run++) {
        wr(LAPIC_TIMER_DIV, TIMER_DIV_16);
        wr(LAPIC_LVT_TIMER, LVT_MASKED);
        wr(LAPIC_TIMER_INIT, 0xFFFFFFFFu);
        if (!pit_delay_us(10000))
            return 0;
        uint32_t elapsed = 0xFFFFFFFFu - rd(LAPIC_TIMER_CUR);
        wr(LAPIC_TIMER_INIT, 0);
        if (!best || elapsed < best)
            best = elapsed;
    }
    return best / 10;
}

bool lapic_timer_start(uint32_t hz, uint32_t *actual_hz)
{
    if (!regs)
        return false;
    uint64_t flags = irq_save();
    ticks_per_ms = calibrate();
    if (ticks_per_ms == 0) {
        irq_restore(flags);
        klog("lapic", "timer calibration failed");
        return false;
    }

    uint64_t initial = ticks_per_ms * 1000 / hz;
    if (initial == 0 || initial > 0xFFFFFFFFu) {
        irq_restore(flags);
        klog("lapic", "timer: %u Hz not reachable (%lu ticks/ms)", hz,
             ticks_per_ms);
        return false;
    }

    interrupt_register(LAPIC_TIMER_VECTOR, lapic_timer_irq);
    timer_initial = (uint32_t)initial;
    wr(LAPIC_TIMER_DIV, TIMER_DIV_16);
    wr(LAPIC_LVT_TIMER, LAPIC_TIMER_VECTOR | LVT_PERIODIC);
    wr(LAPIC_TIMER_INIT, timer_initial);
    irq_restore(flags);

    *actual_hz = (uint32_t)(ticks_per_ms * 1000 / initial);
    klog("lapic", "timer: %lu ticks/ms (bus/16), initial count %lu, %u Hz",
         ticks_per_ms, initial, *actual_hz);
    return true;
}

uint64_t lapic_timer_ticks_per_ms(void)
{
    return ticks_per_ms;
}

void lapic_init_ap(void)
{
    wr(LAPIC_TPR, 0);
    wr(LAPIC_SVR, 0x100 | SPURIOUS_VECTOR);
    lapic_disable_virtual_wire();       /* LINT0 masked, LINT1 = NMI */
}

bool lapic_timer_start_ap(void)
{
    if (!timer_initial)
        return false;                   /* BSP did not calibrate (timer=pit) */
    wr(LAPIC_TIMER_DIV, TIMER_DIV_16);
    wr(LAPIC_LVT_TIMER, LAPIC_TIMER_VECTOR | LVT_PERIODIC);
    wr(LAPIC_TIMER_INIT, timer_initial);
    return true;
}

void lapic_send_nmi_all_but_self(void)
{
    if (!regs)
        return;
    wr(LAPIC_ICR_HIGH, 0);
    /* delivery mode NMI (100b), level assert, shorthand "all excluding self" */
    wr(LAPIC_ICR_LOW, (4u << 8) | (1u << 14) | (3u << 18));
    for (int i = 0; i < 100000 && (rd(LAPIC_ICR_LOW) & (1u << 12)); i++)
        cpu_pause();
}

void lapic_send_ipi_all_but_self(uint8_t vector)
{
    if (!regs)
        return;
    wr(LAPIC_ICR_HIGH, 0);
    /* fixed delivery, level assert, shorthand "all excluding self" */
    wr(LAPIC_ICR_LOW, vector | (1u << 14) | (3u << 18));
    for (int i = 0; i < 100000 && (rd(LAPIC_ICR_LOW) & (1u << 12)); i++)
        cpu_pause();
}
