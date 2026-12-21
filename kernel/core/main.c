/* NovaOS — architecture-independent kernel entry. */
#include <nova/boot.h>
#include <nova/console.h>
#include <nova/framebuffer.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/version.h>
#include <arch/x86_64/cpu.h>

static void show_boot_screen(void)
{
    uint32_t line = 16 * 2;   /* height of a scale-2 text line */
    uint32_t block_h = line * 2 + 16 * 2 + 16 * 2;
    uint32_t top = fb_height() > block_h * 2 ? fb_height() / 2 - block_h : 24;

    console_set_y(top);

    console_set_color(CONSOLE_ACCENT, CONSOLE_BG);
    console_set_scale(4);
    console_write_centered("NOVA OS");

    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_set_scale(2);
    console_write_centered("Version " NOVA_VERSION_STRING);
    console_write_centered("");

    console_set_color(CONSOLE_OK, CONSOLE_BG);
    console_write_centered("Kernel initialized successfully.");

    console_set_color(CONSOLE_FG, CONSOLE_BG);
    console_write_centered("Welcome to NovaOS!");

    console_set_scale(1);
}

void kmain(const struct boot_info *info)
{
    klog("boot", "%s %s kernel starting", NOVA_OS_NAME, NOVA_VERSION_STRING);
    klog("boot", "bootloader: %s %s",
         info->bootloader_name ? info->bootloader_name : "unknown",
         info->bootloader_version ? info->bootloader_version : "");
    klog("boot", "limine base revision: %lu", info->base_revision);

    if (!info->has_framebuffer)
        panic("no framebuffer provided by the bootloader");

    const struct boot_framebuffer *fb = &info->framebuffer;
    klog("fb", "%lux%lu, %u bpp, pitch %lu, addr %p",
         fb->width, fb->height, fb->bpp, fb->pitch, fb->address);

    if (!fb_init(fb))
        panic("framebuffer initialisation failed");
    if (!console_init())
        panic("console initialisation failed");
    klog("fb", "console ready");

    show_boot_screen();

    /* Same text on the serial port, so automated tests can check it. */
    klog("kernel", "NOVA OS");
    klog("kernel", "Version " NOVA_VERSION_STRING);
    klog("kernel", "Kernel initialized successfully.");
    klog("kernel", "Welcome to NovaOS!");

#ifdef NOVA_PANIC_TEST
    panic("panic test requested (built with PANIC_TEST=1)");
#endif

    klog("kernel", "nothing left to do, halting CPU");
    cpu_halt_forever();
}
