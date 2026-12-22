/* NovaOS — system call setup and dispatch. */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/fpu.h>
#include <arch/x86_64/gdt.h>
#include <nova/conin.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/smp.h>
#include <nova/syscall.h>
#include <nova/timer.h>
#include <nova/vmm.h>
#include <nova/string.h>
#include <nova/uwin.h>
#include <nova/audio.h>
#include <nova/vfs.h>
#include <nova/uaccess.h>

#define MSR_STAR   0xC0000081u
#define MSR_LSTAR  0xC0000082u
#define MSR_FMASK  0xC0000084u
#define MSR_FS_BASE 0xC0000100u
#define MSR_KERNEL_GS_BASE 0xC0000102u  /* the user GS base while in the kernel */
#define EFER_SCE   (1ull << 0)

/* Matches the push order in usermode.asm (lowest address first). */
struct syscall_frame {
    uint64_t r9, r8, r10, rdx, rsi, rdi, rax;
    uint64_t r11;          /* user RFLAGS */
    uint64_t rcx;          /* user RIP */
    uint64_t user_rsp;
};

extern void syscall_entry(void);

/* SYSCALL MSRs are per CPU: every CPU that may run user code needs them. */
void syscall_init_cpu(void)
{
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | EFER_SCE);
    /* STAR[47:32]: kernel CS (SS = +8). STAR[63:48]: base for SYSRET:
     * user CS = base + 16 (0x20|3), user SS = base + 8 (0x18|3). */
    wrmsr(MSR_STAR, ((uint64_t)0x10 << 48) | ((uint64_t)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    /* Clear IF, DF, TF and AC on entry. */
    wrmsr(MSR_FMASK, (1u << 9) | (1u << 10) | (1u << 8) | (1u << 18));
}

void syscall_init(void)
{
    syscall_init_cpu();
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
        struct cpu *c = this_cpu();
        uint64_t top = (uint64_t)next->kstack + KSTACK_SIZE;
        tss_set_kernel_stack(c->arch, top);    /* interrupts from ring 3 */
        c->kernel_rsp = top;                   /* SYSCALL entry (gs:8) */
    }
    vmm_space_activate(next->proc ? next->proc->as : NULL);
    if (next->proc || prev->fs_base)
        wrmsr(MSR_FS_BASE, next->fs_base);      /* user TLS (kernel ignores FS) */
    /* In the kernel GS points at struct cpu and the user's GS base is
     * parked in KERNEL_GS_BASE; SWAPGS on the way out brings it back. */
    if (next->proc || prev->gs_base)
        wrmsr(MSR_KERNEL_GS_BASE, next->gs_base);
}

/* Copies a NUL-terminated user string (validated byte by byte). */
static bool copy_user_string(struct process *p, uint64_t src, char *dst, size_t size)
{
    (void)p;
    return copy_string_from_user(dst, src, size) == 0;
}

static int64_t sys_file_read(struct process *p, uint64_t name_ptr, uint64_t buf,
                             uint64_t size)
{
    char name[VFS_PATH_MAX];
    if (!copy_user_string(p, name_ptr, name, sizeof(name)))
        return -E_FAULT;
    if (name[0] == '/') {                      /* a path: read through the VFS */
        struct vfs_stat st;
        int r = vfs_stat(name, &st);
        if (r)
            return r;
        if (st.is_dir)
            return -E_ISDIR;
        uint64_t n = size < st.size ? size : st.size;
        if (n && !vmm_space_check(p->as, buf, n, true))
            return -E_FAULT;
        struct file *file;
        if ((r = vfs_open(name, O_RDONLY, &file)))
            return r;
        uint8_t *tmp = kmalloc(4096);
        uint64_t done = 0;
        while (tmp && done < n) {
            size_t chunk = n - done < 4096 ? (size_t)(n - done) : 4096;
            long got = vfs_read(file, tmp, chunk);
            if (got <= 0)
                break;
            if (copy_to_user(buf + done, tmp, (size_t)got))
                break;
            done += (uint64_t)got;
        }
        kfree(tmp);
        vfs_close(file);
        return done == n ? (int64_t)st.size : -E_IO;
    }
    const struct boot_module *m = program_find(name);
    if (!m)
        return -E_NOENT;
    uint64_t n = size < m->size ? size : m->size;
    if (n && !vmm_space_check(p->as, buf, n, true))
        return -E_FAULT;
    if (copy_to_user(buf, m->data, n))
        return -E_FAULT;
    return (int64_t)m->size;
}

static struct file *fd_get(struct process *p, uint64_t fd)
{
    return fd >= 3 && fd < PROCESS_FDS ? p->fds[fd] : NULL;
}

/* Paths are copied into the kernel before use (max VFS_PATH_MAX). */
static int64_t user_path(struct process *p, uint64_t ptr, char *out)
{
    return copy_user_string(p, ptr, out, VFS_PATH_MAX) ? 0 : -E_FAULT;
}

static int64_t sys_open(struct process *p, uint64_t path_ptr, uint64_t flags)
{
    char path[VFS_PATH_MAX];
    int64_t r = user_path(p, path_ptr, path);
    if (r)
        return r;
    int fd = 3;
    while (fd < PROCESS_FDS && p->fds[fd])
        fd++;
    if (fd == PROCESS_FDS)
        return -E_MFILE;
    struct file *f;
    r = vfs_open(path, (int)flags, &f);
    if (r)
        return r;
    p->fds[fd] = f;
    return fd;
}

/* Bounce buffer: the VFS may sleep (disk I/O), and user pages are only
 * accessed after validation, in chunks. */
static int64_t sys_rw(struct process *p, uint64_t fd, uint64_t buf, uint64_t len, bool write)
{
    struct file *f = fd_get(p, fd);
    if (!f)
        return -E_BADF;
    if (!vmm_space_check(p->as, buf, len, !write))
        return -E_FAULT;
    uint8_t *tmp = kmalloc(4096);
    if (!tmp)
        return -E_NOMEM;
    int64_t done = 0;
    while ((uint64_t)done < len) {
        size_t chunk = len - (uint64_t)done < 4096 ? (size_t)(len - (uint64_t)done) : 4096;
        long r;
        if (write) {
            r = copy_from_user(tmp, buf + (uint64_t)done, chunk) ? -E_FAULT
                                                                 : vfs_write(f, tmp, chunk);
        } else {
            r = vfs_read(f, tmp, chunk);
            if (r > 0 && copy_to_user(buf + (uint64_t)done, tmp, (size_t)r))
                r = -E_FAULT;
        }
        if (r < 0) {
            if (!done)
                done = r;
            break;
        }
        done += r;
        if ((size_t)r < chunk)
            break;
    }
    kfree(tmp);
    return done;
}

static uint32_t posix_prot(uint64_t prot, bool *ok)
{
    *ok = (prot & ~7ull) == 0 && !((prot & MPROT_WRITE) && (prot & MPROT_EXEC));
    if (!(prot & (MPROT_READ | MPROT_WRITE | MPROT_EXEC)))
        return VMM_NONE;
    return ((prot & MPROT_WRITE) ? VMM_WRITE : 0) | ((prot & MPROT_EXEC) ? VMM_EXEC : 0);
}

static int64_t sys_futex(struct process *p, uint64_t addr, uint64_t op, uint64_t val,
                         uint64_t timeout_ms)
{
    if ((addr & 3) || !vmm_space_check(p->as, addr, 4, false))
        return -E_FAULT;
    if (op == FUTEX_WAKE)
        return sched_wake((uint64_t)p, addr, val > 0x7FFFFFFF ? 0x7FFFFFFF : (int)val);
    if (op != FUTEX_WAIT)
        return -E_INVAL;
    return sched_futex_wait((uint64_t)p, addr, (uint32_t)val, timeout_ms);
}

/* fd 0: console input (nova/conin.h); end of file unless foreground. */
static int64_t sys_read_console(struct process *p, uint64_t buf, uint64_t len)
{
    if (len > 512)
        len = 512;
    if (!vmm_space_check(p->as, buf, len, true))
        return -E_FAULT;
    char tmp[512];
    int64_t r = conin_read(p->pid, tmp, len);
    if (r > 0 && copy_to_user(buf, tmp, (size_t)r))
        return -E_FAULT;
    return r == -4 ? -E_INTR : r;
}

static int64_t sys_console(struct process *p, uint64_t op, uint64_t arg, uint64_t buf,
                           uint64_t n)
{
    switch (op) {
    case CONSOLE_GETMODE:
        return conin_get_mode(p->pid);
    case CONSOLE_SETMODE:
        return conin_set_mode(p->pid, (uint32_t)arg) ? -E_INVAL : 0;
    case CONSOLE_PENDING:
        return conin_pending(p->pid);
    case CONSOLE_FLUSH:
        conin_flush(p->pid);
        return 0;
    case CONSOLE_READKEYS: {
        uint16_t keys[64];
        if (n > 64)
            n = 64;
        if (!vmm_space_check(p->as, buf, n * 2, true))
            return -E_FAULT;
        int64_t r = conin_read_keys(p->pid, keys, n, arg & CONSOLE_KEYS_WAIT,
                                    arg & CONSOLE_KEYS_PEEK);
        if (r > 0 && copy_to_user(buf, keys, (size_t)r * 2))
            return -E_FAULT;
        return r == -4 ? -E_INTR : r;
    }
    default:
        return -E_INVAL;
    }
}

static int64_t sys_write(struct process *p, uint64_t fd, uint64_t buf, uint64_t len)
{
    if (fd >= 3)
        return sys_rw(p, fd, buf, len, true);
    if (fd != 1 && fd != 2)
        return -E_BADF;
    if (len > 4096)
        len = 4096;
    if (!vmm_space_check(p->as, buf, len, false))
        return -E_FAULT;
    char *tmp = kmalloc(len ? len : 1);
    if (!tmp)
        return -E_NOMEM;
    int64_t r = copy_from_user(tmp, buf, len);
    if (!r)
        kprintf("%.*s", (int)len, tmp);
    kfree(tmp);
    return r ? r : (int64_t)len;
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
        r = copy_string_from_user(title, f->rdx, sizeof(title));
        if (r == -14) {
            r = -E_FAULT;
            break;
        }
        title[sizeof(title) - 1] = '\0';           /* long titles are cut */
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
        if (r == 1 && copy_to_user(f->rsi, &ev, sizeof(ev)))
            r = -E_FAULT;
        break;
    }
    case SYS_AUDIO_PLAY: {
        uint64_t frames = f->rsi > AUDIO_MAX_FRAMES ? AUDIO_MAX_FRAMES : f->rsi;
        if (!vmm_space_check(p->as, f->rdi, frames * 4, false)) {
            r = -E_FAULT;
            break;
        }
        int16_t *tmp = frames ? kmalloc(frames * 4) : NULL;
        if (frames && !tmp) {
            r = -E_NOMEM;
            break;
        }
        r = copy_from_user(tmp, f->rdi, frames * 4) ? -E_FAULT : audio_play(tmp, frames);
        kfree(tmp);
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
            char tmp[sizeof(p->arg)];
            memcpy(tmp, p->arg, n);
            tmp[n] = '\0';
            if (copy_to_user(f->rdi, tmp, n + 1)) {
                r = -E_FAULT;
                break;
            }
        }
        r = (int64_t)len;
        break;
    }
    case SYS_OPEN:
        r = sys_open(p, f->rdi, f->rsi);
        break;
    case SYS_READ:
        r = f->rdi == 0 ? sys_read_console(p, f->rsi, f->rdx)
                        : sys_rw(p, f->rdi, f->rsi, f->rdx, false);
        break;
    case SYS_CLOSE: {
        struct file *file = fd_get(p, f->rdi);
        if (!file) {
            r = -E_BADF;
            break;
        }
        p->fds[f->rdi] = NULL;
        vfs_close(file);
        r = 0;
        break;
    }
    case SYS_SEEK: {
        struct file *file = fd_get(p, f->rdi);
        r = file ? vfs_seek(file, (int64_t)f->rsi, (int)f->rdx) : -E_BADF;
        break;
    }
    case SYS_READDIR:
    case SYS_STAT: {
        char path[VFS_PATH_MAX];
        r = user_path(p, f->rdi, path);
        if (r)
            break;
        if (f->rax == SYS_READDIR) {
            struct vfs_dirent d;
            if (!vmm_space_check(p->as, f->rdx, sizeof(d), true)) {
                r = -E_FAULT;
                break;
            }
            r = vfs_readdir(path, f->rsi, &d);
            if (!r)
                r = copy_to_user(f->rdx, &d, sizeof(d)) ? -E_FAULT : 0;
        } else {
            struct vfs_stat st;
            if (!vmm_space_check(p->as, f->rsi, sizeof(st), true)) {
                r = -E_FAULT;
                break;
            }
            r = vfs_stat(path, &st);
            if (!r)
                r = copy_to_user(f->rsi, &st, sizeof(st)) ? -E_FAULT : 0;
        }
        break;
    }
    case SYS_MKDIR:
    case SYS_UNLINK: {
        char path[VFS_PATH_MAX];
        r = user_path(p, f->rdi, path);
        if (!r)
            r = f->rax == SYS_MKDIR ? vfs_mkdir(path) : vfs_unlink(path);
        break;
    }
    case SYS_MMAP: {
        bool ok;
        uint32_t prot = posix_prot(f->rdx, &ok);
        if (!ok || !(f->r10 & MAP_ANONYMOUS)) {
            r = -E_INVAL;                        /* file mappings: later */
            break;
        }
        r = process_mmap(p, f->rdi, f->rsi, prot, f->r10 & MAP_FIXED);
        break;
    }
    case SYS_MUNMAP:
        r = process_munmap(p, f->rdi, f->rsi);
        break;
    case SYS_MPROTECT: {
        bool ok;
        uint32_t prot = posix_prot(f->rdx, &ok);
        r = ok && !(f->rdi & 0xFFF) && vmm_space_protect(p->as, f->rdi, f->rsi, prot)
            ? 0 : -E_INVAL;
        break;
    }
    case SYS_VMQUERY: {
        uint64_t base = f->rdi & ~0xFFFull;
        struct nova_vmregion out = { .base = base };
        if (base >= VMM_USER_TOP || !vmm_space_check(p->as, f->rsi, sizeof(out), true)) {
            r = -E_FAULT;
            break;
        }
        int first = vmm_space_query(p->as, base);
        uint64_t end = base;
        do
            end += 0x1000;
        while (end < VMM_USER_TOP && end - base < NOVA_VMQUERY_MAX &&
               vmm_space_query(p->as, end) == first);
        out.size = end - base;
        out.mapped = first >= 0;
        if (first >= 0 && !(first & VMM_NONE))
            out.prot = MPROT_READ | ((first & VMM_WRITE) ? MPROT_WRITE : 0) |
                       ((first & VMM_EXEC) ? MPROT_EXEC : 0);
        r = copy_to_user(f->rsi, &out, sizeof(out)) ? -E_FAULT : 0;
        break;
    }
    case SYS_THREAD_CREATE:
        r = process_thread_create(p, f->rdi, f->rsi, f->rdx);
        break;
    case SYS_THREAD_EXIT:
        /* Optional notify word: set to 1 and woken once this thread no
         * longer runs on its user stack, so a joiner may free it. */
        if (f->rsi && !(f->rsi & 3) && f->rsi < VMM_USER_TOP) {
            uint32_t one = 1;
            if (!copy_to_user(f->rsi, &one, sizeof(one)))
                sched_wake((uint64_t)p, f->rsi, 0x7FFFFFFF);
        }
        process_thread_exit((int)f->rdi);
    case SYS_FUTEX:
        r = sys_futex(p, f->rdi, f->rsi, f->rdx, f->r10);
        break;
    case SYS_SET_TLS:
        if (f->rdi >= VMM_USER_TOP) {
            r = -E_INVAL;
            break;
        }
        sched_current()->fs_base = f->rdi;
        wrmsr(MSR_FS_BASE, f->rdi);
        r = 0;
        break;
    case SYS_GETTID:
        r = sched_current()->tid;
        break;
    case SYS_GETCPU:
        r = this_cpu()->index;
        break;
    case SYS_FTRUNCATE: {
        struct file *file = fd_get(p, f->rdi);
        r = file ? vfs_truncate(file, f->rsi) : -E_BADF;
        break;
    }
    case SYS_RENAME: {
        char from[VFS_PATH_MAX], to[VFS_PATH_MAX];
        r = user_path(p, f->rdi, from);
        if (!r)
            r = user_path(p, f->rsi, to);
        if (!r)
            r = vfs_rename(from, to);
        break;
    }
    case SYS_LOCK: {
        struct file *file = fd_get(p, f->rdi);
        if (!file || f->rdi < 3)
            r = -E_BADF;
        else if (f->r10 & LOCK_UNLOCK)
            r = vfs_unlock(file, f->rsi, f->rdx);
        else
            r = vfs_lock(file, f->rsi, f->rdx,
                         (f->r10 & LOCK_EXCLUSIVE ? VFS_LOCK_EXCLUSIVE : 0) |
                         (f->r10 & LOCK_WAIT ? VFS_LOCK_WAIT : 0));
        break;
    }
    case SYS_CONSOLE:
        r = sys_console(p, f->rdi, f->rsi, f->rdx, f->r10);
        break;
    case SYS_CPUCOUNT:
        r = smp_online_count();
        break;
    case SYS_SET_EXC_HANDLER:
        if (f->rdi >= VMM_USER_TOP) {
            r = -E_INVAL;
            break;
        }
        p->exc_handler = f->rdi;
        r = 0;
        break;
    case SYS_SET_GS: {
        if (f->rdi >= VMM_USER_TOP) {
            r = -E_INVAL;
            break;
        }
        /* No switch may run between the two writes (it reloads the MSR). */
        uint64_t fl = irq_save();
        sched_current()->gs_base = f->rdi;
        wrmsr(MSR_KERNEL_GS_BASE, f->rdi);
        irq_restore(fl);
        r = 0;
        break;
    }
    case SYS_WIN_DESTROY:
        r = uwin_destroy(p, (uint32_t)f->rdi);
        break;
    default:
        r = -E_NOSYS;
        break;
    }
    /* Safe point: no kernel locks are held on the way back to user mode. */
    if (sched_current()->kill_pending)
        thread_exit(sched_current()->exit_code);
    return (uint64_t)r;
}
