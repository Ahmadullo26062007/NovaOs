/* NovaOS — architecture-independent kernel entry. */
#include <stdarg.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/pit.h>
#include <nova/acpi.h>
#include <nova/ahci.h>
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
#include <nova/selftest.h>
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

static void show_header(void)
{
    console_set_color(CONSOLE_ACCENT, CONSOLE_BG);
    console_set_scale(3);
    console_write_centered("NOVA OS");
    console_set_scale(1);
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write_centered("Version " NOVA_VERSION_STRING);
    console_write("\n");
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

/* ---------------------------------------------------------- mini shell */

static void prompt(void)
{
    console_set_color(CONSOLE_ACCENT, CONSOLE_BG);
    console_write("nova> ");
    console_set_color(CONSOLE_FG, CONSOLE_BG);
}

/* Returns 0 if `s` starts with `prefix` (strncmp-like convention). */
static int strncmp_prefix(const char *s, const char *prefix)
{
    while (*prefix)
        if (*s++ != *prefix++)
            return 1;
    return 0;
}

static void cmd_readsec(const char *arg)
{
    uint64_t lba = 0;
    if (!*arg) {
        kprintf("usage: readsec <lba>\n");
        return;
    }
    for (; *arg; arg++) {
        if (*arg < '0' || *arg > '9') {
            kprintf("readsec: '%s' is not a number\n", arg);
            return;
        }
        lba = lba * 10 + (uint64_t)(*arg - '0');
    }
    struct block_device *b = blockdev_get(0);
    if (!b) {
        kprintf("no disk\n");
        return;
    }
    uint8_t *buf = kmalloc(b->sector_size);
    if (!buf)
        return;
    if (blockdev_read(b, lba, 1, buf) != 0) {
        kprintf("%s: read of LBA %lu failed\n", b->name, lba);
    } else {
        kprintf("%s LBA %lu:\n", b->name, lba);
        for (int row = 0; row < 4; row++) {
            kprintf("%04x ", row * 16);
            for (int i = 0; i < 16; i++)
                kprintf(" %02x", buf[row * 16 + i]);
            kprintf("  ");
            for (int i = 0; i < 16; i++) {
                char c = (char)buf[row * 16 + i];
                kprintf("%c", (c >= 32 && c < 127) ? c : '.');
            }
            kprintf("\n");
        }
    }
    kfree(buf);
}

static void run_command(const char *cmd)
{
    klog("shell", "command: '%s'", cmd);
    if (cmd[0] == '\0') {
        return;
    } else if (!strcmp(cmd, "help")) {
        kprintf("commands: help, mem, uptime, irq, acpi, cpus, lspci, lsusb,\n"
                "          mouse, lsblk,\n"
                "          readsec <lba> (first disk), clear,\n"
                "          shutdown (or exit, poweroff), reboot\n");
    } else if (!strcmp(cmd, "mem")) {
        struct heap_stats hs;
        heap_get_stats(&hs);
        kprintf("physical: %zu / %zu pages free (%zu MiB free)\n",
                pmm_free_count(), pmm_total_pages(),
                (size_t)((pmm_free_count() * PAGE_SIZE) >> 20));
        kprintf("heap: %zu KiB mapped, %zu B used, %zu B free in %zu blocks\n",
                hs.mapped_bytes >> 10, hs.used_bytes, hs.free_bytes,
                hs.block_count);
    } else if (!strcmp(cmd, "uptime")) {
        uint64_t ms = timer_uptime_ms();
        kprintf("uptime: %lu.%03lu s (%lu ticks, %s at %u Hz)\n", ms / 1000,
                ms % 1000, timer_ticks(), timer_source(), timer_frequency());
    } else if (!strcmp(cmd, "irq")) {
        kprintf("mode: %s; timer ticks: %lu (%s); IRQ0: %lu, IRQ1 keyboard: %lu\n",
                arch_irq_uses_ioapic() ? "I/O APIC" : "8259 PIC",
                timer_ticks(), timer_source(), irq_count(IRQ_TIMER),
                irq_count(IRQ_KEYBOARD));
    } else if (!strcmp(cmd, "acpi")) {
        if (!acpi_available()) {
            kprintf("ACPI not available\n");
            return;
        }
        const struct acpi_madt_info *m = acpi_madt();
        kprintf("CPUs: %u (APIC ids:", m->cpu_count);
        for (uint32_t i = 0; i < m->cpu_count; i++)
            kprintf(" %u", m->cpu_apic_ids[i]);
        kprintf("), LAPIC at %#x\n", m->lapic_phys);
        for (uint32_t i = 0; i < m->ioapic_count; i++)
            kprintf("I/O APIC %u at %#x, GSI base %u\n", m->ioapics[i].id,
                    m->ioapics[i].phys_addr, m->ioapics[i].gsi_base);
        for (uint32_t i = 0; i < m->override_count; i++)
            kprintf("ISA IRQ %u -> GSI %u\n", m->overrides[i].source_irq,
                    m->overrides[i].gsi);
    } else if (!strcmp(cmd, "lspci")) {
        for (size_t i = 0; i < pci_device_count(); i++) {
            struct pci_device *d = pci_device_at(i);
            kprintf("%02x:%02x.%u %04x:%04x %s\n", d->bus, d->dev, d->func,
                    d->vendor_id, d->device_id,
                    pci_class_name(d->class_code, d->subclass, d->prog_if));
        }
    } else if (!strcmp(cmd, "cpus")) {
        for (uint32_t i = 0; i < smp_cpu_count(); i++) {
            struct cpu *c = smp_cpu(i);
            kprintf("CPU %u: APIC id %u, %s, %lu local ticks%s\n", c->index,
                    c->lapic_id, c->online ? "online" : "OFFLINE",
                    c->local_ticks, i == 0 ? " (BSP)" : "");
        }
    } else if (!strcmp(cmd, "lsusb")) {
        usb_list();
    } else if (!strcmp(cmd, "mouse")) {
        struct mouse_state m;
        mouse_get(&m);
        kprintf("mouse: x=%d y=%d buttons=%#x (%lu events)\n", m.x, m.y,
                m.buttons, m.events);
    } else if (!strcmp(cmd, "lsblk")) {
        if (!blockdev_count())
            kprintf("no block devices\n");
        for (size_t i = 0; i < blockdev_count(); i++) {
            struct block_device *b = blockdev_get(i);
            kprintf("%s  %lu MiB  %u B/sector  %s  %s\n", b->name,
                    (b->sector_count * b->sector_size) >> 20, b->sector_size,
                    b->writable ? "rw" : "ro", b->model);
        }
    } else if (!strncmp_prefix(cmd, "readsec ")) {
        cmd_readsec(cmd + 8);
    } else if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "exit") ||
               !strcmp(cmd, "poweroff")) {
        power_shutdown();
    } else if (!strcmp(cmd, "reboot")) {
        power_reboot();
    } else if (!strcmp(cmd, "clear")) {
        console_clear();
        show_header();
    } else {
        kprintf("unknown command: %s\n", cmd);
    }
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

NOVA_NORETURN static void shell_loop(void)
{
    char line[128];
    size_t len = 0;
    uint64_t last_sec = (uint64_t)-1;

    prompt();
    for (;;) {
        char c;
        while (keyboard_getchar(&c)) {
            klog("kbd", "key '%c' (%u)", c >= ' ' ? c : '?', (unsigned)c);
            if (c == '\n') {
                console_putc('\n');
                line[len] = '\0';
                run_command(line);
                len = 0;
                prompt();
            } else if (c == '\b') {
                if (len) {
                    len--;
                    console_putc('\b');
                }
            } else if (len + 1 < sizeof(line) && c >= ' ') {
                line[len++] = c;
                console_putc(c);
            }
        }

        uint64_t sec = timer_uptime_ms() / 1000;
        if (sec != last_sec) {
            last_sec = sec;
            draw_uptime();
        }
        usb_poll();      /* xHCI runs in polling mode for now */
        cpu_sti_hlt();   /* sleep until the next interrupt */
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

    show_header();
    status_ok("Framebuffer %lux%lu, %u bpp", fb->width, fb->height, fb->bpp);

    smp_init_bsp(info);
    gdt_init();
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
    shell_loop();
}
