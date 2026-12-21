/* NovaOS — Limine boot protocol glue for x86_64.
 *
 * This is the only file that includes limine.h. It declares the boot
 * requests, validates the responses and translates them into the generic
 * struct boot_info consumed by kmain().
 */
#include <stddef.h>
#include <stdint.h>
#include <limine.h>
#include <arch/x86_64/cpu.h>
#include <nova/boot.h>
#include <nova/compiler.h>
#include <nova/kprintf.h>
#include <nova/serial.h>
#include <nova/string.h>

_Static_assert(LIMINE_MEMMAP_FRAMEBUFFER == BOOT_MEM_FRAMEBUFFER &&
               LIMINE_MEMMAP_RESERVED_MAPPED == BOOT_MEM_RESERVED_MAPPED &&
               LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE == BOOT_MEM_BOOTLOADER_RECLAIMABLE,
               "boot_mem_type must mirror Limine memmap types");

/* Base revision 6 is the newest revision specified by the protocol shipped
 * with Limine 11.x. */
#define NOVA_LIMINE_BASE_REVISION 6

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile uint64_t limine_base_revision[] =
    LIMINE_BASE_REVISION(NOVA_LIMINE_BASE_REVISION);

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_bootloader_info_request bootloader_info_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_executable_address_request exec_addr_request = {
    .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_executable_cmdline_request cmdline_request = {
    .id = LIMINE_EXECUTABLE_CMDLINE_REQUEST_ID,
    .revision = 0,
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_mp_request mp_request = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0,
    .flags = 0,             /* keep xAPIC (MMIO) mode */
};

NOVA_USED NOVA_SECTION(".limine_requests")
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
};

/* Delimit the request area so Limine only scans this region. */
NOVA_USED NOVA_SECTION(".limine_requests_start")
static volatile uint64_t limine_requests_start_marker[] =
    LIMINE_REQUESTS_START_MARKER;

NOVA_USED NOVA_SECTION(".limine_requests_end")
static volatile uint64_t limine_requests_end_marker[] =
    LIMINE_REQUESTS_END_MARKER;

static struct boot_info boot_info;

/* Kernel entry point (see ENTRY() in linker.ld). Limine jumps here in 64-bit
 * long mode with paging enabled, interrupts disabled and a valid stack. */
NOVA_NORETURN void kernel_entry(void)
{
    serial_init();
    klog("boot", "entered kernel_entry");

    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)) {
        /* Nothing is guaranteed to work; the framebuffer may not even
         * exist. Report on serial and stop. */
        klog("boot", "FATAL: bootloader does not support Limine base "
                     "revision %d", NOVA_LIMINE_BASE_REVISION);
        cpu_halt_forever();
    }

    boot_info.base_revision = LIMINE_LOADED_BASE_REVISION_VALID(limine_base_revision)
        ? LIMINE_LOADED_BASE_REVISION(limine_base_revision)
        : NOVA_LIMINE_BASE_REVISION;

    struct limine_bootloader_info_response *bl = bootloader_info_request.response;
    if (bl) {
        boot_info.bootloader_name = bl->name;
        boot_info.bootloader_version = bl->version;
    }

    struct limine_framebuffer_response *fbr = framebuffer_request.response;
    if (fbr && fbr->framebuffer_count > 0) {
        struct limine_framebuffer *f = fbr->framebuffers[0];
        boot_info.has_framebuffer = true;
        boot_info.framebuffer = (struct boot_framebuffer){
            .address = f->address,
            .width = f->width,
            .height = f->height,
            .pitch = f->pitch,
            .bpp = f->bpp,
            .red_size = f->red_mask_size,
            .red_shift = f->red_mask_shift,
            .green_size = f->green_mask_size,
            .green_shift = f->green_mask_shift,
            .blue_size = f->blue_mask_size,
            .blue_shift = f->blue_mask_shift,
        };
    }

    /* Memory layout: everything below is mandatory for Phase 2. */
    struct limine_hhdm_response *hhdm = hhdm_request.response;
    struct limine_memmap_response *mm = memmap_request.response;
    struct limine_executable_address_response *ea = exec_addr_request.response;
    if (!hhdm || !mm || !ea) {
        klog("boot", "FATAL: missing HHDM/memmap/executable-address response");
        cpu_halt_forever();
    }
    boot_info.hhdm_offset = hhdm->offset;
    boot_info.cmdline = (cmdline_request.response && cmdline_request.response->cmdline)
        ? cmdline_request.response->cmdline : "";

    /* Base revision >= 4: the RSDP address is already an HHDM pointer. */
    if (rsdp_request.response)
        boot_info.acpi_rsdp = rsdp_request.response->address;
    boot_info.kernel_phys_base = ea->physical_base;
    boot_info.kernel_virt_base = ea->virtual_base;

    size_t n = mm->entry_count;
    if (n > BOOT_MAX_MEM_REGIONS) {
        klog("boot", "warning: %zu memory map entries, keeping first %d",
             n, BOOT_MAX_MEM_REGIONS);
        n = BOOT_MAX_MEM_REGIONS;
    }
    for (size_t i = 0; i < n; i++) {
        /* Limine's type numbers match enum boot_mem_type one-to-one. */
        boot_info.mem_regions[i] = (struct boot_mem_region){
            .base = mm->entries[i]->base,
            .length = mm->entries[i]->length,
            .type = (uint32_t)mm->entries[i]->type,
        };
    }
    boot_info.mem_region_count = n;

    struct limine_module_response *mods = module_request.response;
    if (mods) {
        for (uint64_t i = 0; i < mods->module_count && i < BOOT_MAX_MODULES; i++) {
            struct limine_file *f = mods->modules[i];
            struct boot_module *m = &boot_info.modules[boot_info.module_count++];
            /* "/boot/apps/hello.elf" -> "hello", "/boot/apps/x.exe" -> "x.exe" */
            const char *base = f->path;
            for (const char *p = f->path; *p; p++)
                if (*p == '/')
                    base = p + 1;
            size_t n = 0;
            while (base[n] && n + 1 < sizeof(m->name)) {
                m->name[n] = base[n];
                n++;
            }
            m->name[n] = '\0';
            if (n > 4 && !strcmp(m->name + n - 4, ".elf"))
                m->name[n - 4] = '\0';
            m->data = f->address;
            m->size = f->size;
        }
    }

    struct limine_mp_response *mp = mp_request.response;
    if (mp) {
        boot_info.bsp_lapic_id = mp->bsp_lapic_id;
        uint64_t count = mp->cpu_count;
        if (count > BOOT_MAX_CPUS) {
            klog("boot", "warning: %lu CPUs, using the first %d", count, BOOT_MAX_CPUS);
            count = BOOT_MAX_CPUS;
        }
        for (uint64_t i = 0; i < count; i++) {
            boot_info.cpus[i].lapic_id = mp->cpus[i]->lapic_id;
            boot_info.cpus[i].handle = mp->cpus[i];
        }
        boot_info.cpu_count = (uint32_t)count;
    }

    kmain(&boot_info);
}

/* ---- application processor start-up ---- */

struct ap_start {
    void (*entry)(uint64_t);
    uint64_t arg;
};

static struct ap_start ap_starts[BOOT_MAX_CPUS];

static void limine_ap_trampoline(struct limine_mp_info *info)
{
    struct ap_start *s = (struct ap_start *)info->extra_argument;
    s->entry(s->arg);
    cpu_halt_forever();
}

void boot_start_cpu(const struct boot_cpu *cpu, void (*entry)(uint64_t), uint64_t arg)
{
    struct limine_mp_info *info = cpu->handle;
    size_t slot = (size_t)(cpu - boot_info.cpus);
    ap_starts[slot] = (struct ap_start){ .entry = entry, .arg = arg };
    info->extra_argument = (uint64_t)&ap_starts[slot];
    /* Publish the entry point last, with release semantics (protocol). */
    __atomic_store_n(&info->goto_address, limine_ap_trampoline, __ATOMIC_SEQ_CST);
}
