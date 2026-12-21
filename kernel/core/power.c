/* NovaOS — shutdown and reboot with layered fallbacks. */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/acpi.h>
#include <nova/console.h>
#include <nova/kprintf.h>
#include <nova/power.h>

void power_shutdown(void)
{
    kprintf("Shutting down...\n");
    klog("power", "shutdown requested");
    cpu_cli();

    acpi_poweroff();

    /* Still running: try well-known emulator ports. */
    klog("power", "ACPI S5 failed, trying emulator shutdown ports");
    outw(0x604, 0x2000);     /* QEMU (q35 / newer i440fx) */
    outw(0xB004, 0x2000);    /* Bochs, old QEMU */
    outw(0x4004, 0x3400);    /* VirtualBox */

    kprintf("Power-off failed. It is now safe to turn off your computer.\n");
    klog("power", "power-off failed, halting");
    cpu_halt_forever();
}

void power_reboot(void)
{
    kprintf("Rebooting...\n");
    klog("power", "reboot requested");
    cpu_cli();

    acpi_reset();

    /* i8042 controller: pulse the CPU reset line. */
    klog("power", "ACPI reset failed, trying i8042 reset");
    for (int i = 0; i < 100000 && (inb(0x64) & 0x02); i++)
        io_wait();
    outb(0x64, 0xFE);
    for (int i = 0; i < 100000; i++)
        io_wait();

    /* Last resort: triple fault (empty IDT + exception). */
    klog("power", "i8042 reset failed, forcing a triple fault");
    struct __attribute__((packed)) { uint16_t limit; uint64_t base; } idtr = { 0, 0 };
    __asm__ volatile("lidt %0; int3" : : "m"(idtr));
    cpu_halt_forever();
}
