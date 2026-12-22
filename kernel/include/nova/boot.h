/* NovaOS — bootloader-independent boot information.
 *
 * The architecture/bootloader glue (kernel/arch/x86_64/boot/limine.c) fills
 * this in before kmain() is called, so the rest of the kernel never needs to
 * include limine.h directly.
 */
#ifndef NOVA_BOOT_H
#define NOVA_BOOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct boot_framebuffer {
    void    *address;       /* virtual (HHDM) address of pixel 0,0 */
    uint64_t width;         /* pixels */
    uint64_t height;        /* pixels */
    uint64_t pitch;         /* bytes per scanline */
    uint16_t bpp;           /* bits per pixel */
    uint8_t  red_size, red_shift;
    uint8_t  green_size, green_shift;
    uint8_t  blue_size, blue_shift;
};

enum boot_mem_type {
    BOOT_MEM_USABLE = 0,
    BOOT_MEM_RESERVED,
    BOOT_MEM_ACPI_RECLAIMABLE,
    BOOT_MEM_ACPI_NVS,
    BOOT_MEM_BAD,
    BOOT_MEM_BOOTLOADER_RECLAIMABLE,  /* boot stack, boot_info strings... */
    BOOT_MEM_KERNEL_AND_MODULES,
    BOOT_MEM_FRAMEBUFFER,
    BOOT_MEM_RESERVED_MAPPED,
};

struct boot_mem_region {
    uint64_t base;      /* physical */
    uint64_t length;    /* bytes */
    uint32_t type;      /* enum boot_mem_type */
};

#define BOOT_MAX_MEM_REGIONS 256
#define BOOT_MAX_CPUS        64

struct boot_cpu {
    uint32_t lapic_id;
    void    *handle;        /* bootloader-private (Limine MP info) */
};

#define BOOT_MAX_MODULES 64

struct boot_module {
    char        name[32];   /* file name without directory and ".elf" */
    const void *data;       /* HHDM address, read-only */
    size_t      size;
};

struct boot_info {
    const char *bootloader_name;     /* may be NULL */
    const char *bootloader_version;  /* may be NULL */
    uint64_t    base_revision;       /* Limine base revision actually used */

    bool        has_framebuffer;
    struct boot_framebuffer framebuffer;

    uint64_t    hhdm_offset;         /* virt = phys + hhdm_offset */
    uint64_t    kernel_phys_base;
    uint64_t    kernel_virt_base;

    const char *cmdline;             /* kernel command line, never NULL */
    void       *acpi_rsdp;           /* virtual (HHDM) address, or NULL */

    uint32_t    bsp_lapic_id;
    uint32_t    cpu_count;            /* 0 = bootloader gave no CPU list */
    struct boot_cpu cpus[BOOT_MAX_CPUS];

    size_t      module_count;
    struct boot_module modules[BOOT_MAX_MODULES];

    size_t      mem_region_count;
    struct boot_mem_region mem_regions[BOOT_MAX_MEM_REGIONS];
};

const char *boot_mem_type_name(uint32_t type);

/* Releases a parked application processor: it starts running
 * entry(arg) on its own bootloader-provided stack, interrupts off,
 * still on the bootloader's page tables and GDT. */
void boot_start_cpu(const struct boot_cpu *cpu, void (*entry)(uint64_t arg),
                    uint64_t arg);

/* Generic kernel entry point, called by the architecture entry code. */
__attribute__((noreturn)) void kmain(const struct boot_info *info);

#endif
