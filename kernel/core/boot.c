/* NovaOS — helpers for struct boot_info. */
#include <nova/boot.h>

const char *boot_mem_type_name(uint32_t type)
{
    static const char *const names[] = {
        "usable", "reserved", "ACPI reclaimable", "ACPI NVS", "bad",
        "bootloader reclaimable", "kernel+modules", "framebuffer",
        "reserved (mapped)",
    };
    return type < sizeof(names) / sizeof(names[0]) ? names[type] : "unknown";
}
