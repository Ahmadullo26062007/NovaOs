/* NovaOS — SMP bring-up on x86_64.
 *
 * The bootloader parks every AP in long mode. For each one the BSP
 * prepares per-CPU state (struct cpu + GDT/TSS/IST stacks), then releases
 * it into ap_main(), which switches it to the kernel's page tables and
 * descriptor tables, configures its LAPIC and timer, and — once the
 * scheduler runs — turns its boot context into that CPU's idle thread.
 *
 * Per-CPU data is reached through GS (struct cpu, see nova/smp.h).
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/lapic.h>
#include <nova/kprintf.h>
#include <nova/uaccess.h>
#include <nova/syscall.h>
#include <nova/panic.h>
#include <nova/smp.h>
#include <nova/timer.h>
#include <nova/vmm.h>
#include <nova/sched.h>
#include <nova/spinlock.h>

static struct cpu cpus[SMP_MAX_CPUS];
static uint32_t cpu_count = 1;
static volatile uint32_t online = 1;

#define MSR_GS_BASE        0xC0000101u
#define MSR_KERNEL_GS_BASE 0xC0000102u
#define TLB_VECTOR         0xFD

static void set_gs(struct cpu *c)
{
    c->self = c;
    wrmsr(MSR_GS_BASE, (uint64_t)c);
    wrmsr(MSR_KERNEL_GS_BASE, 0);          /* user GS (swapped in on exit) */
}

void smp_init_bsp(const struct boot_info *info)
{
    cpus[0].index = 0;
    cpus[0].lapic_id = info->cpu_count ? info->bsp_lapic_id : lapic_id();
    cpus[0].online = true;
    cpus[0].arch = gdt_bsp_tables();
    set_gs(&cpus[0]);
}

struct cpu *smp_cpu(uint32_t index)
{
    return index < cpu_count ? &cpus[index] : NULL;
}

/* Robust variant of this_cpu(): also works in odd contexts (an NMI that
 * hit while the user GS was loaded) by falling back to the LAPIC id. */
struct cpu *smp_current(void)
{
    uint64_t gs = rdmsr(MSR_GS_BASE);
    if (gs)
        return (struct cpu *)gs;
    if (cpu_count == 1 || !lapic_present())
        return &cpus[0];
    uint32_t id = lapic_id();
    for (uint32_t i = 0; i < cpu_count; i++)
        if (cpus[i].lapic_id == id)
            return &cpus[i];
    return &cpus[0];
}

uint32_t smp_cpu_count(void) { return cpu_count; }
uint32_t smp_online_count(void) { return __atomic_load_n(&online, __ATOMIC_ACQUIRE); }

void smp_halt_others(void)
{
    if (smp_online_count() > 1)
        lapic_send_nmi_all_but_self();
}

/* ---- TLB shootdown ---- */

static spinlock_t tlb_lock = SPINLOCK_INIT;
static volatile uint32_t tlb_pending;

static void tlb_ipi(struct interrupt_frame *f)
{
    (void)f;
    write_cr3(read_cr3());                 /* drop non-global TLB entries */
    __atomic_sub_fetch(&tlb_pending, 1, __ATOMIC_ACQ_REL);
    lapic_eoi();
}

void smp_tlb_shootdown(void)
{
    uint32_t others = smp_online_count() - 1;
    if (!others || !lapic_present())
        return;
    /* Taken with interrupts ON: a CPU waiting here can still answer the
     * shootdown IPI of another CPU, so two shootdowns cannot deadlock. */
    spin_lock(&tlb_lock);
    __atomic_store_n(&tlb_pending, others, __ATOMIC_RELEASE);
    lapic_send_ipi_all_but_self(TLB_VECTOR);
    uint64_t until = timer_uptime_ms() + 100;
    while (__atomic_load_n(&tlb_pending, __ATOMIC_ACQUIRE)) {
        if (timer_uptime_ms() > until) {
            klog("smp", "TLB shootdown: %u CPU(s) did not answer", tlb_pending);
            break;
        }
        cpu_pause();
    }
    spin_unlock(&tlb_lock);
}

NOVA_NORETURN static void ap_main(uint64_t arg)
{
    struct cpu *c = (struct cpu *)arg;

    vmm_init_cpu();                       /* first: our tables + PAT */
    gdt_load_cpu(c->arch);
    set_gs(c);                            /* after the GDT: it resets GS */
    fpu_init_cpu(false);
    cpu_security_init();
    syscall_init_cpu();                   /* SYSCALL MSRs are per CPU */
    idt_load();
    lapic_init_ap();
    bool timer = lapic_timer_start_ap();

    __atomic_store_n(&c->online, true, __ATOMIC_RELEASE);
    __atomic_add_fetch(&online, 1, __ATOMIC_ACQ_REL);
    klog("smp", "CPU %u (APIC id %u) online%s", c->index, c->lapic_id,
         timer ? ", LAPIC timer running" : "");

    smp_ap_scheduler_loop();
}

void smp_ap_scheduler_loop(void)
{
    while (!sched_running())              /* wait for the BSP's sched_init */
        cpu_sti_hlt();
    sched_ap_enter();                     /* this context becomes our idle */
    for (;;)
        cpu_sti_hlt();
}

uint32_t smp_start_aps(const struct boot_info *info)
{
    interrupt_register(TLB_VECTOR, tlb_ipi);
    if (info->cpu_count <= 1) {
        klog("smp", "single CPU system");
        return 1;
    }

    /* Index 0 is always the BSP; APs follow in bootloader order. */
    uint32_t next = 1;
    for (uint32_t i = 0; i < info->cpu_count && next < SMP_MAX_CPUS; i++) {
        const struct boot_cpu *bc = &info->cpus[i];
        if (bc->lapic_id == info->bsp_lapic_id)
            continue;
        struct cpu *c = &cpus[next];
        c->index = next;
        c->lapic_id = bc->lapic_id;
        c->arch = gdt_alloc_cpu();
        if (!c->arch)
            panic("smp: out of memory for CPU %u tables", next);
        next++;
    }
    cpu_count = next;

    for (uint32_t n = 1, i = 0; i < info->cpu_count; i++) {
        const struct boot_cpu *bc = &info->cpus[i];
        if (bc->lapic_id == info->bsp_lapic_id)
            continue;
        struct cpu *c = &cpus[n++];
        boot_start_cpu(bc, ap_main, (uint64_t)c);

        uint64_t until = timer_uptime_ms() + 1000;
        while (!__atomic_load_n(&c->online, __ATOMIC_ACQUIRE) &&
               timer_uptime_ms() < until)
            cpu_pause();
        if (!c->online)
            klog("smp", "CPU %u (APIC id %u) did not come online", c->index,
                 c->lapic_id);
    }
    klog("smp", "%u of %u CPUs online", smp_online_count(), cpu_count);
    return smp_online_count();
}
