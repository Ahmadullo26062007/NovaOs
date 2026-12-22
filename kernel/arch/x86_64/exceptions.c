/* NovaOS — CPU exception reporting.
 *
 * Phase 2 has no recoverable faults yet (no demand paging, no user mode),
 * so every exception except #BP is fatal and produces a panic with a full
 * register dump. #BP (int3) is logged and execution continues, which makes
 * it a cheap way to verify the whole interrupt path.
 */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/idt.h>
#include <nova/format.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/process.h>
#include <nova/syscall.h>
#include <nova/uaccess.h>
#include <nova/vmm.h>

static const char *const names[32] = {
    "Divide Error (#DE)",           "Debug (#DB)",
    "Non-Maskable Interrupt (NMI)", "Breakpoint (#BP)",
    "Overflow (#OF)",               "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",         "Device Not Available (#NM)",
    "Double Fault (#DF)",           "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",            "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",    "General Protection (#GP)",
    "Page Fault (#PF)",             "Reserved (15)",
    "x87 Floating-Point (#MF)",     "Alignment Check (#AC)",
    "Machine Check (#MC)",          "SIMD Floating-Point (#XM)",
    "Virtualization (#VE)",         "Control Protection (#CP)",
    "Reserved (22)",                "Reserved (23)",
    "Reserved (24)",                "Reserved (25)",
    "Reserved (26)",                "Reserved (27)",
    "Hypervisor Injection (#HV)",   "VMM Communication (#VC)",
    "Security (#SX)",               "Reserved (31)",
};

const char *exception_name(uint64_t vector)
{
    return vector < 32 ? names[vector] : "Interrupt";
}

/* Decodes the page-fault error code into a short human-readable form. */
static void describe_page_fault(char *buf, size_t size, uint64_t err)
{
    snprintf(buf, size, "%s, %s access, %s mode%s%s",
             (err & 1) ? "protection violation" : "page not present",
             (err & 16) ? "instruction fetch" : (err & 2) ? "write" : "read",
             (err & 4) ? "user" : "kernel",
             (err & 8) ? ", reserved bit set" : "",
             (err & 32) ? ", protection key" : "");
}

/* Exceptions a user program may handle itself (Windows SEH, signals):
 * #DE #DB #BP #OF #BR #UD #NM #GP #PF #MF #AC #XM. Never #DF, #MC, NMI. */
static bool user_deliverable(uint64_t v)
{
    return v == 0 || v == 1 || v == 3 || v == 4 || v == 5 || v == 6 || v == 7 ||
           v == 13 || v == 14 || v == 16 || v == 17 || v == 19;
}

/* Hands a user-mode CPU exception to the process's handler: the register
 * state goes onto the user stack as struct nova_exception and the thread
 * resumes at the handler with rdi pointing at it. The handler restores
 * (or changes) the state itself. Returns false when the process has no
 * handler or the user stack cannot take the record (then it is killed). */
static bool deliver_to_user(struct interrupt_frame *f)
{
    struct process *p = process_current();
    if (!p || !p->exc_handler || !user_deliverable(f->vector))
        return false;
    struct nova_exception e = {
        .vector = f->vector, .error_code = f->error_code,
        .address = f->vector == 14 ? read_cr2() : 0,
        .rax = f->rax, .rbx = f->rbx, .rcx = f->rcx, .rdx = f->rdx,
        .rsi = f->rsi, .rdi = f->rdi, .rbp = f->rbp, .rsp = f->rsp,
        .r8 = f->r8, .r9 = f->r9, .r10 = f->r10, .r11 = f->r11,
        .r12 = f->r12, .r13 = f->r13, .r14 = f->r14, .r15 = f->r15,
        .rip = f->rip, .rflags = f->rflags,
    };
    /* Below the red zone (128 bytes), 64-byte aligned; then a zero return
     * address so the handler starts with rsp % 16 == 8 (System V entry). */
    uint64_t rec = ((f->rsp - 128 - sizeof(e)) & ~63ull);
    uint64_t sp = rec - 8;
    uint64_t zero = 0;
    if (f->rsp < 0x10000 || f->rsp >= VMM_USER_TOP || rec < 0x10000 ||
        copy_to_user(rec, &e, sizeof(e)) || copy_to_user(sp, &zero, 8)) {
        kprintf("\n[pid %u %s] cannot deliver %s to its handler (stack at %#lx)\n",
                p->pid, p->name, exception_name(f->vector), f->rsp);
        return false;
    }
    f->rip = p->exc_handler;
    f->rsp = sp;
    f->rdi = rec;
    f->rflags &= ~((1ull << 8) | (1ull << 10) | (1ull << 18));   /* TF, DF, AC */
    return true;
}

void exception_handle(struct interrupt_frame *f)
{
    if (f->vector == 2 && panic_active()) {
        /* Another CPU panicked and broadcast an NMI: stop here, silently —
         * the panicking CPU owns the output. */
        panic_cpu_stopped();
        cpu_halt_forever();
    }
    if ((f->cs & 3) == 3 && deliver_to_user(f))
        return;
    if (f->vector == 3) {
        klog("int", "breakpoint (#BP) at rip=%p — continuing", (void *)f->rip);
        return;
    }

    /* A fault in user mode only terminates the process. */
    if ((f->cs & 3) == 3) {
        struct process *p = process_current();
        if (p) {
            if (f->vector == 14)
                kprintf("\n[pid %u %s] killed: %s at rip %#lx, address %#lx\n",
                        p->pid, p->name, exception_name(f->vector), f->rip, read_cr2());
            else
                kprintf("\n[pid %u %s] killed: %s at rip %#lx\n", p->pid, p->name,
                        exception_name(f->vector), f->rip);
            process_exit(-(int)f->vector - 128);
        }
    }

    /* Fault inside user_copy(): the user pointer was bad — report EFAULT
     * to the system call instead of crashing. */
    extern char user_copy_insn[], user_copy_fixup[];
    if (f->vector == 14 && (f->cs & 3) == 0 && f->rip == (uint64_t)user_copy_insn &&
        read_cr2() < 0x0000800000000000ull) {
        f->rip = (uint64_t)user_copy_fixup;
        return;
    }

    char detail[1024];
    int n = 0;

    if (f->vector == 14) {
        char pf[128];
        describe_page_fault(pf, sizeof(pf), f->error_code);
        n += snprintf(detail + n, sizeof(detail) - n,
                      "CR2 (fault address) = %p\n%s\n\n",
                      (void *)read_cr2(), pf);
    }

    n += snprintf(detail + n, sizeof(detail) - n,
        "RIP=%016lx  CS=%04lx  RFLAGS=%016lx  ERR=%lx\n"
        "RSP=%016lx  SS=%04lx  CR3=%016lx\n"
        "RAX=%016lx  RBX=%016lx  RCX=%016lx\n"
        "RDX=%016lx  RSI=%016lx  RDI=%016lx\n"
        "RBP=%016lx  R8 =%016lx  R9 =%016lx\n"
        "R10=%016lx  R11=%016lx  R12=%016lx\n"
        "R13=%016lx  R14=%016lx  R15=%016lx",
        f->rip, f->cs, f->rflags, f->error_code,
        f->rsp, f->ss, read_cr3(),
        f->rax, f->rbx, f->rcx,
        f->rdx, f->rsi, f->rdi,
        f->rbp, f->r8, f->r9,
        f->r10, f->r11, f->r12,
        f->r13, f->r14, f->r15);

    panic("CPU exception %lu: %s\n\n%s", f->vector, exception_name(f->vector),
          detail);
}
