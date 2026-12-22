/* NovaOS — architecture-independent kernel entry. */
#include <stdarg.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/pit.h>
#include <arch/x86_64/fpu.h>
#include <nova/acpi.h>
#include <nova/ahci.h>
#include <nova/vfs.h>
#include <nova/audio.h>
#include <nova/blockdev.h>
#include <nova/boot.h>
#include <nova/cmdline.h>
#include <nova/console.h>
#include <nova/format.h>
#include <nova/framebuffer.h>
#include <nova/heap.h>
#include <nova/irq.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pci.h>
#include <nova/pmm.h>
#include <nova/power.h>
#include <nova/apps.h>
#include <nova/selftest.h>
#include <nova/wm.h>
#include <nova/shell.h>
#include <nova/sched.h>
#include <nova/process.h>
#include <nova/syscall.h>
#include <nova/uaccess.h>
#include <nova/smp.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/usb.h>
#include <nova/mouse.h>
#include <nova/version.h>
#include <nova/vmm.h>

#define TIMER_HZ 1000

/* Prints "[ OK ] message" on screen and the message on serial. */
static void status_ok(const char *fmt, ...) NOVA_PRINTF(1, 2);
static void status_ok(const char *fmt, ...)
{
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write("[ ");
    console_set_color(CONSOLE_OK, CONSOLE_BG);
    console_write("OK");
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write(" ] ");
    console_set_color(CONSOLE_FG, CONSOLE_BG);
    console_write(msg);
    console_write("\n");
    klog("ok", "%s", msg);
}


static void show_welcome(void)
{
    console_write("\n");
    console_set_scale(2);
    console_set_color(CONSOLE_OK, CONSOLE_BG);
    console_write_centered("Kernel initialized successfully.");
    console_set_color(CONSOLE_FG, CONSOLE_BG);
    console_write_centered("Welcome to NovaOS!");
    console_set_scale(1);
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write_centered("Type 'help' and press Enter.");
    console_write("\n");

    klog("kernel", "NOVA OS");
    klog("kernel", "Version " NOVA_VERSION_STRING);
    klog("kernel", "Kernel initialized successfully.");
    klog("kernel", "Welcome to NovaOS!");
}


static void draw_uptime(void)
{
    char s[32];
    uint64_t sec = timer_uptime_ms() / 1000;
    snprintf(s, sizeof(s), "up %02lu:%02lu:%02lu", sec / 3600, (sec / 60) % 60,
             sec % 60);
    uint32_t x = fb_width() - 24 - (uint32_t)strlen(s) * console_glyph_width();
    console_draw_at(x, 8, s, CONSOLE_DIM, CONSOLE_BG);
}

static void status_ok_serial_only(const char *msg)
{
    klog("ok", "%s", msg);
}

/* Text mode ("gui=off", or no memory for a back buffer). */
NOVA_NORETURN static void text_mode_loop(void)
{
    uint64_t last_sec = (uint64_t)-1;
    shell_start();
    for (;;) {
        uint16_t key;
        while (keyboard_getkey(&key))
            shell_key(key);

        uint64_t sec = timer_uptime_ms() / 1000;
        if (sec != last_sec) {
            last_sec = sec;
            draw_uptime();
        }
        usb_poll();         /* xHCI runs in polling mode for now */
        sched_sleep_ms(1);  /* give the CPU to other threads / idle */
    }
}

/* Verifies that ticks arrive and that their rate matches the PIT, which is
 * an independent reference (catches a badly calibrated LAPIC timer). */
static void check_timer(void)
{
    uint64_t t0 = timer_ticks();
    for (volatile uint64_t spin = 0; spin < 2000000000ull && timer_ticks() < t0 + 10; spin++)
        cpu_hlt();
    if (timer_ticks() < t0 + 10)
        panic("timer interrupts are not arriving (%s)", timer_source());

    /* 5 x 10 ms PIT windows = 50 ms; ticks keep counting via interrupts. */
    uint64_t start = timer_ticks();
    for (int i = 0; i < 5; i++)
        if (!pit_delay_us(10000))
            panic("PIT channel 2 does not respond");
    uint64_t got = timer_ticks() - start;
    uint64_t expect = (uint64_t)timer_frequency() * 50 / 1000;
    klog("timer", "check: %lu ticks in 50 ms PIT window (expected ~%lu)", got, expect);
    if (got < expect / 2 || got > expect * 2)
        panic("timer rate is wrong: %lu ticks in 50 ms, expected ~%lu", got, expect);
}

/* Every online CPU's own LAPIC timer must be ticking. */
static void check_cpu_timers(void)
{
    if (smp_online_count() <= 1 || strcmp(timer_source(), "LAPIC timer"))
        return;
    uint64_t before[SMP_MAX_CPUS];
    for (uint32_t i = 0; i < smp_cpu_count(); i++)
        before[i] = smp_cpu(i)->local_ticks;
    timer_sleep_ms(100);
    for (uint32_t i = 0; i < smp_cpu_count(); i++) {
        struct cpu *c = smp_cpu(i);
        uint64_t d = c->local_ticks - before[i];
        klog("smp", "CPU %u: %lu local timer ticks in 100 ms", i, d);
        if (c->online && d < 50)
            panic("CPU %u timer is not running (%lu ticks in 100 ms)", i, d);
    }
}

/* ---------------------------------------------------------------- kmain */

void kmain(const struct boot_info *info)
{
    cmdline_init(info->cmdline);
#ifdef NOVA_KTEST
    /* Test build that exercises the fallback interrupt hardware. */
    if (!strcmp(NOVA_KTEST, "legacy"))
        cmdline_append("irq=pic timer=pit");
    if (!strcmp(NOVA_KTEST, "textmode"))
        cmdline_append("gui=off");
#endif
    klog("boot", "%s %s kernel starting", NOVA_OS_NAME, NOVA_VERSION_STRING);
    klog("boot", "command line: '%s'", cmdline_get());
    klog("boot", "bootloader: %s %s",
         info->bootloader_name ? info->bootloader_name : "unknown",
         info->bootloader_version ? info->bootloader_version : "");
    klog("boot", "limine base revision: %lu, HHDM offset %#lx, kernel at %#lx (phys %#lx)",
         info->base_revision, info->hhdm_offset, info->kernel_virt_base,
         info->kernel_phys_base);
    for (size_t i = 0; i < info->mem_region_count; i++) {
        const struct boot_mem_region *r = &info->mem_regions[i];
        klog("mem", "%016lx-%016lx %s", r->base, r->base + r->length,
             boot_mem_type_name(r->type));
    }

    if (!info->has_framebuffer)
        panic("no framebuffer provided by the bootloader");
    const struct boot_framebuffer *fb = &info->framebuffer;
    klog("fb", "%lux%lu, %u bpp, pitch %lu, addr %p",
         fb->width, fb->height, fb->bpp, fb->pitch, fb->address);
    if (!fb_init(fb))
        panic("framebuffer initialisation failed");
    if (!console_init())
        panic("console initialisation failed");

    shell_banner();
    status_ok("Framebuffer %lux%lu, %u bpp", fb->width, fb->height, fb->bpp);

    gdt_init();
    smp_init_bsp(info);   /* after the GDT: reloading GS clears its base */
    status_ok("GDT + TSS loaded (IST stacks for #DF, NMI, #MC)");

    idt_init();
    status_ok("IDT: 256 interrupt vectors, CPU exception handlers");

    pmm_init(info);
    if (!selftest_pmm())
        panic("PMM self test failed (see serial log)");
    status_ok("Physical memory: %zu MiB usable, %zu MiB free",
              (size_t)((pmm_total_pages() * PAGE_SIZE) >> 20),
              (size_t)((pmm_free_count() * PAGE_SIZE) >> 20));

    vmm_init(info);
    if (!selftest_vmm())
        panic("VMM self test failed (see serial log)");
    status_ok("Paging: own page tables, kernel W^X, NX, WC framebuffer");

    if (acpi_init(info->acpi_rsdp)) {
        const struct acpi_madt_info *m = acpi_madt();
        status_ok("ACPI: %u CPU(s), %u I/O APIC(s), power management ready",
                  m->cpu_count, m->ioapic_count);
    } else {
        kprintf("[WARN] ACPI not available: shutdown uses emulator fallbacks\n");
    }

    heap_init();
    if (!selftest_heap())
        panic("heap self test failed (see serial log)");
    status_ok("Kernel heap: kmalloc/kfree self test passed");
    if (!selftest_address_space())
        panic("address space self test failed (see serial log)");
    if (!selftest_gfx())
        panic("graphics self test failed (see serial log)");

    irq_init();
    timer_init(TIMER_HZ);
    cpu_sti();
    check_timer();
    status_ok("Interrupts: %s; timer: %s at %u Hz",
              arch_irq_uses_ioapic() ? "I/O APIC" : "8259 PIC",
              timer_source(), timer_frequency());

    uint32_t up = smp_start_aps(info);
    check_cpu_timers();
    status_ok("SMP: %u of %u CPU(s) online", up, smp_cpu_count());

    fpu_init_cpu(true);
    sched_init();
    if (!selftest_sched())
        panic("scheduler self test failed (see serial log)");
    status_ok("Scheduler: preemptive round-robin, %d ms slice", SCHED_SLICE_MS);

    cpu_security_init();
    syscall_init();
    process_init(info);
    if (program_count() && selftest_processes() != 1)
        panic("process self test failed (see serial log)");
    status_ok("Userspace: SYSCALL ready, %zu program(s) in /boot/apps; SMEP %s, SMAP %s",
              program_count(), cpu_smep_enabled() ? "on" : "off",
              cpu_smap_enabled() ? "on" : "off");

    pci_init();
    {
        struct pci_device *ahci = pci_find_class(0x01, 0x06, 0x01, 0);
        status_ok("PCI: %zu devices (%s)%s", pci_device_count(),
                  pci_uses_ecam() ? "ECAM" : "legacy I/O",
                  ahci ? ", AHCI controller present" : "");
    }

    int disks = ahci_init();
    status_ok("Storage: AHCI, %d SATA disk(s)", disks);
    selftest_disk();
    for (size_t i = 0, n = blockdev_count(); i < n; i++)
        partition_scan(blockdev_get(i));
    bootfs_mount();
    int volumes = fat32_mount_all();
    status_ok("Files: VFS, /apps (boot programs), %d FAT32 volume(s)", volumes);

    if (audio_init())
        status_ok("Audio: %s, %d Hz 16-bit stereo", audio_device_name(), AUDIO_RATE);

    if (usb_init()) {
        struct usb_info ui;
        usb_get_info(&ui);
        status_ok("USB: xHCI, %u port(s), %u device(s): %u keyboard(s), %u mouse/mice",
                  ui.ports, ui.devices, ui.keyboards, ui.mice);
    }

    if (keyboard_init())
        status_ok("PS/2 keyboard");
    else
        kprintf("[FAIL] PS/2 keyboard not found\n");

    show_welcome();
    ktest_run();
    /* Graphical desktop unless disabled with "gui=off". */
    if (!cmdline_has("gui", "off") && desktop_init()) {
        app_sysmon_open();
        app_terminal_open();       /* last: gets the keyboard focus */
        status_ok_serial_only("desktop started");
        desktop_run();
    }
    text_mode_loop();
}
