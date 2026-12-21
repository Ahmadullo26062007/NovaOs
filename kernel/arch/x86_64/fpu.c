/* NovaOS — x87/SSE enablement and FXSAVE/FXRSTOR (see fpu.h). */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/string.h>

#define CR0_MP (1ull << 1)
#define CR0_EM (1ull << 2)
#define CR0_TS (1ull << 3)
#define CR0_NE (1ull << 5)
#define CR4_OSFXSR     (1ull << 9)
#define CR4_OSXMMEXCPT (1ull << 10)

static uint8_t initial_state[FPU_STATE_SIZE] __attribute__((aligned(16)));
static bool available;

static inline void write_cr0(uint64_t v) { __asm__ volatile("mov %0, %%cr0" : : "r"(v) : "memory"); }
static inline void write_cr4(uint64_t v) { __asm__ volatile("mov %0, %%cr4" : : "r"(v) : "memory"); }

void fpu_save(void *area)
{
    __asm__ volatile("fxsave64 (%0)" : : "r"(area) : "memory");
}

void fpu_restore(const void *area)
{
    __asm__ volatile("fxrstor64 (%0)" : : "r"(area) : "memory");
}

bool fpu_init_cpu(bool bsp)
{
    uint32_t a, b, c, d;
    cpuid(1, 0, &a, &b, &c, &d);
    if (!(d & (1u << 24)) || !(d & (1u << 26))) {   /* FXSR, SSE2 */
        if (bsp)
            klog("fpu", "CPU lacks FXSR/SSE2: user floating point disabled");
        return false;
    }
    write_cr0((read_cr0() & ~(CR0_EM | CR0_TS)) | CR0_MP | CR0_NE);
    write_cr4(read_cr4() | CR4_OSFXSR | CR4_OSXMMEXCPT);

    if (bsp) {
        uint32_t mxcsr = 0x1F80;                  /* all exceptions masked */
        __asm__ volatile("fninit; ldmxcsr %0" : : "m"(mxcsr));
        fpu_save(initial_state);
        available = true;
        klog("fpu", "x87 + SSE enabled, %d-byte FXSAVE state per thread",
             FPU_STATE_SIZE);
    }
    return true;
}

void *fpu_alloc_state(void)
{
    if (!available)
        return NULL;
    void *p = kmalloc(FPU_STATE_SIZE);          /* kmalloc is 16-byte aligned */
    if (p)
        memcpy(p, initial_state, FPU_STATE_SIZE);
    return p;
}
