/* NovaOS — SMEP / SMAP enablement (per CPU). */
#include <arch/x86_64/cpu.h>
#include <nova/kprintf.h>
#include <nova/uaccess.h>

#define CR4_SMEP (1ull << 20)
#define CR4_SMAP (1ull << 21)

extern uint8_t smap_enabled;
static int smep_on;

static inline void write_cr4(uint64_t v) { __asm__ volatile("mov %0, %%cr4" : : "r"(v) : "memory"); }

void cpu_security_init(void)
{
    uint32_t a, b, c, d;
    cpuid(0, 0, &a, &b, &c, &d);
    if (a < 7)
        return;
    cpuid(7, 0, &a, &b, &c, &d);
    uint64_t cr4 = read_cr4();
    if (b & (1u << 7)) {
        cr4 |= CR4_SMEP;
        smep_on = 1;
    }
    if (b & (1u << 20)) {
        cr4 |= CR4_SMAP;
        smap_enabled = 1;
    }
    write_cr4(cr4);
}

int cpu_smap_enabled(void) { return smap_enabled; }
int cpu_smep_enabled(void) { return smep_on; }
