/* NovaOS — symmetric multiprocessing: CPU bring-up and per-CPU data. */
#ifndef NOVA_SMP_H
#define NOVA_SMP_H

#include <stdbool.h>
#include <stdint.h>
#include <nova/boot.h>

#define SMP_MAX_CPUS 64

struct cpu {
    uint32_t index;            /* 0 = BSP */
    uint32_t lapic_id;
    volatile bool online;
    volatile uint64_t local_ticks;   /* this CPU's LAPIC timer ticks */
    void *arch;                /* per-CPU GDT/TSS (arch private) */
};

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

#endif
