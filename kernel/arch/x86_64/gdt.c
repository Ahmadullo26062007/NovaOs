/* NovaOS — per-CPU GDT and TSS (see arch/x86_64/gdt.h for the layout).
 *
 * Every CPU needs its own TSS (and therefore its own GDT slot for it): the
 * TSS holds that CPU's IST stacks and, later, its ring-0 stack pointer.
 */
#include <stdint.h>
#include <arch/x86_64/gdt.h>
#include <nova/compiler.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/string.h>

struct NOVA_PACKED tss {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
};
_Static_assert(sizeof(struct tss) == 104, "TSS must be 104 bytes");

struct NOVA_PACKED gdtr {
    uint16_t limit;
    uint64_t base;
};

#define IST_STACK_SIZE 16384

struct gdt_cpu {
    uint64_t gdt[7] __attribute__((aligned(16)));  /* 5 + TSS (2 slots) */
    struct tss tss __attribute__((aligned(16)));
    uint8_t ist_stacks[3][IST_STACK_SIZE] __attribute__((aligned(16)));
};

static struct gdt_cpu bsp_tables;

/* Access byte bits */
#define A_PRESENT   (1ull << 47)
#define A_DPL3      (3ull << 45)
#define A_CODEDATA  (1ull << 44)
#define A_EXEC      (1ull << 43)
#define A_RW        (1ull << 41)
#define F_LONG      (1ull << 53)

#define SEG_KCODE (A_PRESENT | A_CODEDATA | A_EXEC | A_RW | F_LONG)
#define SEG_KDATA (A_PRESENT | A_CODEDATA | A_RW)
#define SEG_UCODE (SEG_KCODE | A_DPL3)
#define SEG_UDATA (SEG_KDATA | A_DPL3)

extern void gdt_load(const struct gdtr *gdtr, uint16_t code, uint16_t data);
extern void tss_load(uint16_t selector);

static void set_tss_descriptor(uint64_t *gdt, int index, uint64_t base,
                               uint32_t limit)
{
    uint64_t low = 0;
    low |= limit & 0xFFFFull;
    low |= (base & 0xFFFFFFull) << 16;
    low |= 0x9ull << 40;                  /* type: available 64-bit TSS */
    low |= A_PRESENT;
    low |= ((uint64_t)(limit >> 16) & 0xF) << 48;
    low |= ((base >> 24) & 0xFFull) << 56;
    gdt[index] = low;
    gdt[index + 1] = base >> 32;
}

void gdt_load_cpu(struct gdt_cpu *g)
{
    g->gdt[0] = 0;
    g->gdt[1] = SEG_KCODE;
    g->gdt[2] = SEG_KDATA;
    g->gdt[3] = SEG_UDATA;
    g->gdt[4] = SEG_UCODE;

    memset(&g->tss, 0, sizeof(g->tss));
    g->tss.iomap_base = sizeof(g->tss);   /* no I/O permission bitmap */
    for (int i = 0; i < 3; i++)
        g->tss.ist[i] = (uint64_t)&g->ist_stacks[i][IST_STACK_SIZE];
    set_tss_descriptor(g->gdt, 5, (uint64_t)&g->tss, sizeof(g->tss) - 1);

    struct gdtr gdtr = { .limit = sizeof(g->gdt) - 1, .base = (uint64_t)g->gdt };
    gdt_load(&gdtr, GDT_KERNEL_CODE, GDT_KERNEL_DATA);
    tss_load(GDT_TSS);
}

void gdt_init(void)
{
    gdt_load_cpu(&bsp_tables);
    klog("gdt", "loaded: kcode=%#x kdata=%#x tss=%#x, IST stacks ready",
         GDT_KERNEL_CODE, GDT_KERNEL_DATA, GDT_TSS);
}

struct gdt_cpu *gdt_alloc_cpu(void)
{
    struct gdt_cpu *g = kcalloc(1, sizeof(*g));
    return g;
}

void tss_set_kernel_stack(struct gdt_cpu *g, uint64_t rsp0)
{
    g->tss.rsp[0] = rsp0;
}

/* Ring-0 stack for interrupts that arrive while the BSP runs user code. */
void tss_set_rsp0(uint64_t rsp0)
{
    bsp_tables.tss.rsp[0] = rsp0;
}
