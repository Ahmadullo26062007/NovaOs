/* NovaOS — SMP bring-up on x86_64.
 *
 * The bootloader parks every AP in long mode. For each one the BSP
 * prepares per-CPU state (struct cpu + GDT/TSS/IST stacks), then releases
 * it into ap_main(), which switches it to the kernel's page tables and
 * descriptor tables, configures its LAPIC and timer, and parks it in an
 * interrupt-driven idle loop (the scheduler arrives in Phase 5).
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/lapic.h>
#include <nova/kprintf.h>
#include <nova/uaccess.h>
#include <nova/panic.h>
#include <nova/smp.h>
#include <nova/timer.h>
#include <nova/vmm.h>

static struct cpu cpus[SMP_MAX_CPUS];
static uint32_t cpu_count = 1;
static volatile uint32_t online = 1;

void smp_init_bsp(const struct boot_info *info)
{
    cpus[0].index = 0;
    cpus[0].lapic_id = info->cpu_count ? info->bsp_lapic_id : lapic_id();
    cpus[0].online = true;
}

struct cpu *smp_cpu(uint32_t index)
{
    return index < cpu_count ? &cpus[index] : NULL;
}

struct cpu *smp_current(void)
{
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

NOVA_NORETURN static void ap_main(uint64_t arg)
{
    struct cpu *c = (struct cpu *)arg;

    vmm_init_cpu();                       /* first: our tables + PAT */
    gdt_load_cpu(c->arch);
    fpu_init_cpu(false);
    cpu_security_init();
    idt_load();
    lapic_init_ap();
    bool timer = lapic_timer_start_ap();

    __atomic_store_n(&c->online, true, __ATOMIC_RELEASE);
    __atomic_add_fetch(&online, 1, __ATOMIC_ACQ_REL);
    klog("smp", "CPU %u (APIC id %u) online%s", c->index, c->lapic_id,
         timer ? ", LAPIC timer running" : "");

    for (;;)
        cpu_sti_hlt();                    /* idle until the scheduler exists */
}

uint32_t smp_start_aps(const struct boot_info *info)
{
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
