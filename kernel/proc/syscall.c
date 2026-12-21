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
#include <nova/string.h>
#include <nova/uwin.h>
#include <nova/audio.h>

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

/* Copies a NUL-terminated user string (validated byte by byte). */
static bool copy_user_string(struct process *p, uint64_t src, char *dst, size_t size)
{
    for (size_t n = 0; n < size; n++) {
        if (!vmm_space_check(p->as, src + n, 1, false))
            return false;
        dst[n] = ((const char *)src)[n];
        if (!dst[n])
            return true;
    }
    return false;                    /* too long */
}

static int64_t sys_file_read(struct process *p, uint64_t name_ptr, uint64_t buf,
                             uint64_t size)
{
    char name[32];
    if (!copy_user_string(p, name_ptr, name, sizeof(name)))
        return -E_FAULT;
    const struct boot_module *m = program_find(name);
    if (!m)
        return -E_NOENT;
    uint64_t n = size < m->size ? size : m->size;
    if (n && !vmm_space_check(p->as, buf, n, true))
        return -E_FAULT;
    memcpy((void *)buf, m->data, n);
    return (int64_t)m->size;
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
    case SYS_MAP: {
        uint64_t a = process_map(p, f->rdi);
        r = a ? (int64_t)a : -E_NOMEM;
        break;
    }
    case SYS_WIN_CREATE: {
        char title[40];
        uint64_t t = f->rdx;
        size_t n = 0;
        /* Copy the NUL-terminated title, validating every byte's page. */
        while (n < sizeof(title) - 1 && vmm_space_check(p->as, t + n, 1, false)) {
            title[n] = ((const char *)t)[n];
            if (!title[n])
                break;
            n++;
        }
        if (n < sizeof(title) - 1 && !vmm_space_check(p->as, t + n, 1, false)) {
            r = -E_FAULT;
            break;
        }
        title[n] = '\0';
        r = uwin_create(p, (int32_t)f->rdi, (int32_t)f->rsi, title);
        break;
    }
    case SYS_WIN_PRESENT: {
        /* Size check needs the window's dimensions: passed by the caller as
         * (handle, pixels, w*h) and verified against the window. */
        uint64_t bytes = f->rdx * 4;
        if (f->rdx > (uint64_t)UWIN_MAX_W * UWIN_MAX_H ||
            !vmm_space_check(p->as, f->rsi, bytes, false)) {
            r = -E_FAULT;
            break;
        }
        r = uwin_present(p, (uint32_t)f->rdi, (const uint32_t *)f->rsi, f->rdx);
        break;
    }
    case SYS_WIN_EVENT: {
        struct nova_event ev;
        if (!vmm_space_check(p->as, f->rsi, sizeof(ev), true)) {
            r = -E_FAULT;
            break;
        }
        r = uwin_poll_event(p, (uint32_t)f->rdi, &ev);
        if (r == 1)
            *(struct nova_event *)f->rsi = ev;
        break;
    }
    case SYS_AUDIO_PLAY: {
        uint64_t frames = f->rsi > AUDIO_MAX_FRAMES ? AUDIO_MAX_FRAMES : f->rsi;
        if (!vmm_space_check(p->as, f->rdi, frames * 4, false)) {
            r = -E_FAULT;
            break;
        }
        r = audio_play((const int16_t *)f->rdi, frames);
        break;
    }
    case SYS_FILE_READ:
        r = sys_file_read(p, f->rdi, f->rsi, f->rdx);
        break;
    case SYS_PROTECT: {
        uint32_t fl = ((f->rdx & PROT_WRITE) ? VMM_WRITE : 0) |
                      ((f->rdx & PROT_EXEC) ? VMM_EXEC : 0);
        r = vmm_space_protect(p->as, f->rdi, f->rsi, fl) ? 0 : -E_INVAL;
        break;
    }
    case SYS_GETARG: {
        size_t len = strlen(p->arg);
        if (f->rsi && !vmm_space_check(p->as, f->rdi, f->rsi, true)) {
            r = -E_FAULT;
            break;
        }
        if (f->rsi) {
            size_t n = len < f->rsi - 1 ? len : f->rsi - 1;
            memcpy((void *)f->rdi, p->arg, n);
            ((char *)f->rdi)[n] = '\0';
        }
        r = (int64_t)len;
        break;
    }
    case SYS_WIN_DESTROY:
        r = uwin_destroy(p, (uint32_t)f->rdi);
        break;
    default:
        r = -E_NOSYS;
        break;
    }
    return (uint64_t)r;
}
