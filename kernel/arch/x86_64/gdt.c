/* NovaOS — GDT and TSS setup (see arch/x86_64/gdt.h for the layout). */
#include <stdint.h>
#include <arch/x86_64/gdt.h>
#include <nova/compiler.h>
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

/* 5 normal descriptors + 1 TSS descriptor (two slots). */
static uint64_t gdt[7] __attribute__((aligned(16)));
static struct tss tss __attribute__((aligned(16)));

#define IST_STACK_SIZE 16384
static uint8_t ist_stacks[3][IST_STACK_SIZE] __attribute__((aligned(16)));

/* Access byte bits */
#define A_PRESENT   (1ull << 47)
#define A_DPL3      (3ull << 45)
#define A_CODEDATA  (1ull << 44)   /* S bit: code/data (not system) */
#define A_EXEC      (1ull << 43)
#define A_RW        (1ull << 41)   /* readable code / writable data */
#define F_LONG      (1ull << 53)   /* L bit: 64-bit code segment */

#define SEG_KCODE (A_PRESENT | A_CODEDATA | A_EXEC | A_RW | F_LONG)
#define SEG_KDATA (A_PRESENT | A_CODEDATA | A_RW)
#define SEG_UCODE (SEG_KCODE | A_DPL3)
#define SEG_UDATA (SEG_KDATA | A_DPL3)

extern void gdt_load(const struct gdtr *gdtr, uint16_t code, uint16_t data);
extern void tss_load(uint16_t selector);

static void set_tss_descriptor(int index, uint64_t base, uint32_t limit)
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

void gdt_init(void)
{
    gdt[0] = 0;
    gdt[1] = SEG_KCODE;
    gdt[2] = SEG_KDATA;
    gdt[3] = SEG_UDATA;
    gdt[4] = SEG_UCODE;

    memset(&tss, 0, sizeof(tss));
    tss.iomap_base = sizeof(tss);         /* no I/O permission bitmap */
    tss.ist[IST_DOUBLE_FAULT - 1]  = (uint64_t)&ist_stacks[0][IST_STACK_SIZE];
    tss.ist[IST_NMI - 1]           = (uint64_t)&ist_stacks[1][IST_STACK_SIZE];
    tss.ist[IST_MACHINE_CHECK - 1] = (uint64_t)&ist_stacks[2][IST_STACK_SIZE];
    set_tss_descriptor(5, (uint64_t)&tss, sizeof(tss) - 1);

    struct gdtr gdtr = { .limit = sizeof(gdt) - 1, .base = (uint64_t)gdt };
    gdt_load(&gdtr, GDT_KERNEL_CODE, GDT_KERNEL_DATA);
    tss_load(GDT_TSS);

    klog("gdt", "loaded: kcode=%#x kdata=%#x tss=%#x, IST stacks ready",
         GDT_KERNEL_CODE, GDT_KERNEL_DATA, GDT_TSS);
}

void tss_set_kernel_stack(uint64_t rsp0)
{
    tss.rsp[0] = rsp0;
}
