/* NovaOS — symmetric multiprocessing: CPU bring-up and per-CPU data. */
#ifndef NOVA_SMP_H
#define NOVA_SMP_H

#include <stdbool.h>
#include <stdint.h>
#include <nova/boot.h>

#define SMP_MAX_CPUS 64

struct thread;

/* Per-CPU data, reached through the GS base in kernel mode. The first
 * three fields are used by assembly (usermode.asm): keep their offsets. */
struct cpu {
    uint64_t user_rsp_scratch; /* 0:  SYSCALL entry scratch */
    uint64_t kernel_rsp;       /* 8:  kernel stack of the current thread */
    struct cpu *self;          /* 16: this structure */
    uint32_t index;            /* 0 = BSP */
    uint32_t lapic_id;
    volatile bool online;
    volatile uint64_t local_ticks;   /* this CPU's LAPIC timer ticks */
    void *arch;                /* per-CPU GDT/TSS (arch private) */
    /* scheduler state of this CPU */
    struct thread *current;
    struct thread *idle;
    volatile bool need_resched;
    uint32_t slice_left;
    volatile bool sched_active; /* takes part in scheduling */
    uint64_t switches;
};

/* Fast: the CPU we run on (valid in kernel mode once GS is set up). */
static inline struct cpu *this_cpu(void)
{
    struct cpu *c;
    __asm__ volatile("mov %%gs:16, %0" : "=r"(c));
    return c;
}

/* Registers the BSP; must run before anything calls smp_current(). */
void smp_init_bsp(const struct boot_info *info);
/* Starts every application processor; returns the number online (incl. BSP). */
uint32_t smp_start_aps(const struct boot_info *info);

uint32_t smp_cpu_count(void);          /* CPUs reported by the bootloader */
uint32_t smp_online_count(void);
struct cpu *smp_cpu(uint32_t index);
struct cpu *smp_current(void);
/* Sends an NMI to every other CPU (used by panic). */
void smp_halt_others(void);
/* Flushes the user TLB entries on every other CPU and waits for them
 * (call with interrupts enabled, holding no spinlocks). */
void smp_tlb_shootdown(void);
/* An AP joins the scheduler (called by the AP once sched_init has run). */
void smp_ap_scheduler_loop(void) __attribute__((noreturn));

#endif
