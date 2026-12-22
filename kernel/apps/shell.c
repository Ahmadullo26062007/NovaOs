/* NovaOS — kernel command shell (until userspace exists in Phase 5).
 *
 * Output goes through kprintf, i.e. to whatever the console currently
 * targets: the framebuffer in text mode, the Terminal window on the desktop.
 */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <nova/acpi.h>
#include <nova/audio.h>
#include <nova/blockdev.h>
#include <nova/conin.h>
#include <nova/console.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/irq.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/mouse.h>
#include <nova/panic.h>
#include <nova/pci.h>
#include <nova/pmm.h>
#include <nova/power.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/shell.h>
#include <nova/smp.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/usb.h>
#include <nova/version.h>
#include <nova/vfs.h>

static inline uint64_t rdtsc_now(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static char line[128];
static size_t len;
static bool fg_started;               /* the command gave the console to a program */

void shell_banner(void)
{
    console_set_color(CONSOLE_ACCENT, CONSOLE_BG);
    console_set_scale(3);
    console_write_centered("NOVA OS");
    console_set_scale(1);
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write_centered("Version " NOVA_VERSION_STRING);
    console_write("\n");
}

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

static bool parse_uint(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    if (!*s)
        return false;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return false;
        v = v * 10 + (uint64_t)(*s - '0');
    }
    *out = v;
    return true;
}

/* Diagnosis: the CPU runs with interrupts disabled for <ms> (keyboard
 * bytes are then not read; the controller / QEMU must hold them). */
static void cmd_stall(const char *arg)
{
    uint64_t ms;
    if (!parse_uint(arg, &ms) || ms > 10000) {
        kprintf("usage: stall <ms> (at most 10000)\n");
        return;
    }
    uint64_t t0 = timer_uptime_ms(), c0 = rdtsc_now();
    while (timer_uptime_ms() < t0 + 20)
        cpu_pause();
    uint64_t per_ms = (rdtsc_now() - c0) / 20;
    uint64_t f = irq_save(), end = rdtsc_now() + per_ms * ms;
    while (rdtsc_now() < end)
        cpu_pause();
    irq_restore(f);
    kprintf("stall: %lu ms with interrupts off\n", ms);
}

static void cmd_ps(void)
{
    static const char *const st[] = { "ready", "running", "sleeping", "dead", "blocked" };
    kprintf(" TID  PID  CPU  STATE     TICKS  NAME\n");
    struct thread_info ti;
    for (size_t i = 0; sched_thread_info(i, &ti); i++) {
        if (ti.pid)
            kprintf("%4u %4u  %3u  %-8s %6lu  %s\n", ti.tid, ti.pid, ti.cpu,
                    st[ti.state], ti.ticks, ti.name);
        else
            kprintf("%4u    -  %3u  %-8s %6lu  %s (kernel)\n", ti.tid, ti.cpu,
                    st[ti.state], ti.ticks, ti.name);
    }
}

static const char *errstr(int e)
{
    switch (-e) {
    case 2:  return "no such file or directory";
    case 5:  return "I/O error";
    case 17: return "already exists";
    case 20: return "not a directory";
    case 21: return "is a directory";
    case 22: return "invalid name or argument";
    case 28: return "no space left";
    case 30: return "read-only file system";
    case 36: return "name too long";
    case 39: return "directory not empty";
    default: return "error";
    }
}

static void cmd_ls(const char *path)
{
    struct vfs_dirent d;
    size_t i = 0;
    int r;
    while (!(r = vfs_readdir(path, i, &d))) {
        if (d.is_dir)
            kprintf("  %-28s <dir>\n", d.name);
        else
            kprintf("  %-28s %lu\n", d.name, d.size);
        i++;
    }
    if (r != -2 || i == 0) {
        struct vfs_stat st;
        if (r == -2 && !vfs_stat(path, &st) && st.is_dir)
            kprintf("  (empty)\n");
        else if (r != -2 || vfs_stat(path, &st))
            kprintf("ls: %s: %s\n", path, errstr(r));
    }
}

static void cmd_cat(const char *path)
{
    struct file *f;
    int r = vfs_open(path, O_RDONLY, &f);
    if (r) {
        kprintf("cat: %s: %s\n", path, errstr(r));
        return;
    }
    char buf[256];
    long n;
    uint64_t total = 0;
    while ((n = vfs_read(f, buf, sizeof(buf))) > 0 && total < 64 * 1024) {
        kprintf("%.*s", (int)n, buf);
        total += (uint64_t)n;
    }
    vfs_close(f);
    if (n < 0)
        kprintf("\ncat: %s: %s\n", path, errstr((int)n));
    else if (total && buf[(total - 1) % sizeof(buf)] != '\n')
        kprintf("\n");
}

/* "write <path> <text>" / "append <path> <text>" */
static void cmd_write(const char *args, bool append)
{
    char path[VFS_PATH_MAX];
    size_t n = 0;
    while (*args && *args != ' ' && n + 1 < sizeof(path))
        path[n++] = *args++;
    path[n] = '\0';
    while (*args == ' ')
        args++;
    if (!n) {
        kprintf("usage: %s <path> <text>\n", append ? "append" : "write");
        return;
    }
    struct file *f;
    int r = vfs_open(path, O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), &f);
    if (r) {
        kprintf("%s: %s: %s\n", append ? "append" : "write", path, errstr(r));
        return;
    }
    long w = vfs_write(f, args, strlen(args));
    if (w >= 0)
        w = vfs_write(f, "\n", 1);
    vfs_close(f);
    if (w < 0)
        kprintf("write: %s: %s\n", path, errstr((int)w));
    else
        kprintf("wrote %zu bytes to %s\n", strlen(args) + 1, path);
}

/* "<program> [argument]"; Windows .exe files go through winrun. A
 * foreground program gets the console input until it exits. */
static int start_program(const char *spec, bool foreground)
{
    char prog[VFS_PATH_MAX];
    const char *p = spec, *arg;
    size_t n = 0;
    while (*p && *p != ' ' && n + 1 < sizeof(prog))
        prog[n++] = *p++;
    prog[n] = '\0';
    while (*p == ' ')
        p++;
    arg = p;
    int pid;
    struct vfs_stat st;
    if (n > 4 && !strcmp(prog + n - 4, ".exe")) {
        if (prog[0] == '/' ? vfs_stat(prog, &st) != 0 : !program_find(prog))
            pid = -2;
        else if (foreground)
            pid = process_spawn_fg("winrun", spec);      /* "x.exe args" */
        else
            pid = process_spawn_arg("winrun", spec);
    } else {
        pid = foreground ? process_spawn_fg(prog, arg) : process_spawn_arg(prog, arg);
    }
    if (pid > 0 && !foreground)
        kprintf("started '%s' as pid %d\n", prog, pid);
    else if (pid == -2)
        kprintf("%s: no program '%s' (see 'apps')\n", foreground ? "exec" : "run", prog);
    else if (pid <= 0)
        kprintf("%s: cannot start '%s' (error %d)\n", foreground ? "exec" : "run", prog, pid);
    return pid;
}

static void run_command(const char *cmd)
{
    klog("shell", "command: '%s'", cmd);
    if (cmd[0] == '\0') {
        return;
    } else if (!strcmp(cmd, "help")) {
        kprintf("commands: help, mem, uptime, irq, acpi, cpus, lspci, lsusb,\n"
                "          mouse, lsblk, ps, apps, run <name>, exec <name> (foreground,\n"
                "          reads the keyboard; Ctrl+C stops it), kill <pid>, killall <name>,\n"
                "          beep [hz], ls [path], cat <file>, write|append <file> <text>,\n"
                "          mkdir <dir>, rm <path>,\n"
                "          readsec <lba> (first disk), clear,\n"
                "          shutdown (or exit, poweroff), reboot, crash,\n"
                "          kbdstat, stall <ms> (diagnosis)\n");
    } else if (!strcmp(cmd, "mem")) {
        struct heap_stats hs;
        heap_get_stats(&hs);
        kprintf("physical: %zu / %zu pages free (%zu MiB free)\n",
                pmm_free_count(), pmm_total_pages(),
                (size_t)((pmm_free_count() * PAGE_SIZE) >> 20));
        kprintf("heap: %zu KiB mapped, %zu B used, %zu B free in %zu blocks\n",
                hs.mapped_bytes >> 10, hs.used_bytes, hs.free_bytes,
                hs.block_count);
    } else if (!strncmp_prefix(cmd, "stall ")) {
        cmd_stall(cmd + 6);
    } else if (!strcmp(cmd, "kbdstat")) {
        struct keyboard_stats ks;
        keyboard_get_stats(&ks);
        kprintf("kbd: %lu scancodes, %lu keys queued, %lu dropped (buffer full)\n",
                ks.scancodes, ks.keys, ks.dropped);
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
    } else if (!strcmp(cmd, "ps")) {
        cmd_ps();
    } else if (!strcmp(cmd, "apps")) {
        for (size_t i = 0; i < program_count(); i++)
            kprintf("%s ", program_name(i));
        kprintf(program_count() ? "\n" : "no programs\n");
    } else if (!strncmp_prefix(cmd, "run ")) {
        start_program(cmd + 4, false);
    } else if (!strncmp_prefix(cmd, "exec ")) {
        fg_started = start_program(cmd + 5, true) > 0;
    } else if (!strncmp_prefix(cmd, "killall ")) {
        int n = 0;
        struct process_info pi;
        for (size_t i = 0; process_info(i, &pi); i++)
            if (!strcmp(pi.name, cmd + 8) && process_kill(pi.pid) == 0)
                n++;
        kprintf("killall: %d process(es) named '%s'\n", n, cmd + 8);
    } else if (!strncmp_prefix(cmd, "kill ")) {
        uint64_t pid;
        if (!parse_uint(cmd + 5, &pid))
            kprintf("usage: kill <pid>\n");
        else if (process_kill((uint32_t)pid) == 0)
            kprintf("killed pid %lu\n", pid);
        else
            kprintf("kill: no process %lu\n", pid);
    } else if (!strcmp(cmd, "beep") || !strncmp_prefix(cmd, "beep ")) {
        uint64_t hz = 440;
        if (cmd[4] == ' ' && !parse_uint(cmd + 5, &hz))
            hz = 0;
        long r = audio_beep((uint32_t)hz, 400);
        if (r == -19)
            kprintf("beep: no audio device\n");
        else if (r < 0)
            kprintf("beep: frequency must be 20..20000 Hz\n");
        else
            kprintf("beep: %lu Hz, 400 ms on %s\n", hz, audio_device_name());
    } else if (!strcmp(cmd, "ls") || !strncmp_prefix(cmd, "ls ")) {
        cmd_ls(cmd[2] ? cmd + 3 : "/");
    } else if (!strncmp_prefix(cmd, "cat ")) {
        cmd_cat(cmd + 4);
    } else if (!strncmp_prefix(cmd, "write ")) {
        cmd_write(cmd + 6, false);
    } else if (!strncmp_prefix(cmd, "append ")) {
        cmd_write(cmd + 7, true);
    } else if (!strncmp_prefix(cmd, "mkdir ")) {
        int r = vfs_mkdir(cmd + 6);
        if (r)
            kprintf("mkdir: %s: %s\n", cmd + 6, errstr(r));
    } else if (!strncmp_prefix(cmd, "rm ")) {
        int r = vfs_unlink(cmd + 3);
        if (r)
            kprintf("rm: %s: %s\n", cmd + 3, errstr(r));
    } else if (!strcmp(cmd, "crash")) {
        panic("crash requested from the shell");
    } else if (!strcmp(cmd, "reboot")) {
        power_reboot();
    } else if (!strcmp(cmd, "clear")) {
        console_clear();
        shell_banner();
    } else {
        kprintf("unknown command: %s\n", cmd);
    }
}

/* Prints the prompt again whenever a foreground program has exited. */
static void fg_waiter(void *arg)
{
    (void)arg;
    uint32_t seen = 0;
    for (;;) {
        seen = conin_wait_detached(seen);
        prompt();
    }
}

void shell_start(void)
{
    static bool waiter;
    if (!waiter)
        waiter = thread_create("shellfg", fg_waiter, NULL) != NULL;
    len = 0;
    prompt();
}

void shell_key(uint16_t key)
{
    if (conin_active())
        conin_key(key);
    else if (!(key & (KEYMOD_CTRL | KEYMOD_ALT)))  /* no shell shortcuts yet */
        shell_input((char)(key & 0xFF));
}

void shell_input(char c)
{
    if ((unsigned char)c >= 0x80 || c == 27)
        return;                                  /* arrows, F-keys, Esc: not for the shell */
    if (c == '\n') {
        console_putc('\n');
        line[len] = '\0';
        fg_started = false;
        run_command(line);
        len = 0;
        if (!fg_started)
            prompt();                            /* else fg_waiter prints it */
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
