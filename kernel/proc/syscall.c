/* NovaOS — system call setup and dispatch. */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <arch/x86_64/gdt.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/syscall.h>
#include <nova/timer.h>
#include <nova/vmm.h>

#define MSR_STAR   0xC0000081u
#define MSR_LSTAR  0xC0000082u
#define MSR_FMASK  0xC0000084u
#define EFER_SCE   (1ull << 0)

/* Matches the push order in usermode.asm (lowest address first). */
struct syscall_frame {
    uint64_t r9, r8, r10, rdx, rsi, rdi, rax;
    uint64_t r11;          /* user RFLAGS */
    uint64_t rcx;          /* user RIP */
    uint64_t user_rsp;
};

extern void syscall_entry(void);
extern uint64_t syscall_kernel_rsp;

void syscall_init(void)
{
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | EFER_SCE);
    /* STAR[47:32]: kernel CS (SS = +8). STAR[63:48]: base for SYSRET:
     * user CS = base + 16 (0x20|3), user SS = base + 8 (0x18|3). */
    wrmsr(MSR_STAR, ((uint64_t)0x10 << 48) | ((uint64_t)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    /* Clear IF, DF, TF and AC on entry. */
    wrmsr(MSR_FMASK, (1u << 9) | (1u << 10) | (1u << 8) | (1u << 18));
    klog("syscall", "SYSCALL/SYSRET enabled, %d calls", SYS_COUNT);
}

/* Scheduler hook: next thread's kernel stack and address space. */
void arch_thread_switch(struct thread *prev, struct thread *next)
{
    /* The kernel never touches x87/SSE, so the registers still hold prev's
     * user state here. */
    if (prev->fpu && prev->state != T_DEAD)
        fpu_save(prev->fpu);
    if (next->fpu)
        fpu_restore(next->fpu);
    if (next->kstack) {
        uint64_t top = (uint64_t)next->kstack + KSTACK_SIZE;
        tss_set_rsp0(top);
        syscall_kernel_rsp = top;
    }
    vmm_space_activate(next->proc ? next->proc->as : NULL);
}

static int64_t sys_write(struct process *p, uint64_t fd, uint64_t buf, uint64_t len)
{
    if (fd != 1 && fd != 2)
        return -E_BADF;
    if (len > 4096)
        len = 4096;
    if (!vmm_space_check(p->as, buf, len, false))
        return -E_FAULT;
    /* No SMAP yet: the kernel reads the (validated) user buffer directly. */
    kprintf("%.*s", (int)len, (const char *)buf);
    return (int64_t)len;
}

uint64_t syscall_dispatch(struct syscall_frame *f);
uint64_t syscall_dispatch(struct syscall_frame *f)
{
    struct process *p = process_current();
    if (!p)
        return (uint64_t)-E_INVAL;

    /* SYSRET to a non-canonical RIP would fault in ring 0. */
    if (f->rcx >= VMM_USER_TOP)
        process_exit(-11);
    /* Never let user code return with IOPL/NT/etc. changed. */
    f->r11 = (f->r11 & 0xCD5u) | 0x202u;

    int64_t r;
    switch (f->rax) {
    case SYS_EXIT:
        process_exit((int)f->rdi);
    case SYS_WRITE:
        r = sys_write(p, f->rdi, f->rsi, f->rdx);
        break;
    case SYS_GETPID:
        r = p->pid;
        break;
    case SYS_YIELD:
        sched_yield();
        r = 0;
        break;
    case SYS_SLEEP:
        sched_sleep_ms(f->rdi > 600000 ? 600000 : f->rdi);
        r = 0;
        break;
    case SYS_UPTIME:
        r = (int64_t)timer_uptime_ms();
        break;
    default:
        r = -E_NOSYS;
        break;
    }
    return (uint64_t)r;
}
