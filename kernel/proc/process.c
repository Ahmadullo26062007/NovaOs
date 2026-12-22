/* NovaOS — process creation, ELF64 loading and teardown. */
#include <arch/x86_64/cpu.h>
#include <nova/format.h>
#include <nova/conin.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pmm.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/string.h>
#include <nova/vmm.h>
#include <nova/uwin.h>
#include <nova/vfs.h>
#include <nova/spinlock.h>

/* ---- ELF64 ---- */
struct elf64_ehdr {
    uint8_t  ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct elf64_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

#define PT_LOAD 1
#define PF_X 1
#define PF_W 2

#define USER_MIN_ADDR 0x10000ull       /* keep the low 64 KiB unmapped */

extern void user_enter(uint64_t rip, uint64_t rsp, uint64_t arg);

static const struct boot_info *boot;
static void destroy_process(struct process *p);
static void unlink_process(struct process *p);
static struct process *procs;
/* Protects the process list and every process' thread list. Order:
 * proc_lock -> sched_lock -> heap -> vmm -> pmm. */
static spinlock_t proc_lock = SPINLOCK_INIT;
static uint32_t next_pid = 1;

void process_init(const struct boot_info *info)
{
    boot = info;
    klog("proc", "%zu program(s) available", info->module_count);
    for (size_t i = 0; i < info->module_count; i++)
        klog("proc", "  %s (%zu bytes)", info->modules[i].name, info->modules[i].size);
}

size_t program_count(void) { return boot ? boot->module_count : 0; }
const char *program_name(size_t i) { return boot->modules[i].name; }

const struct boot_module *program_find(const char *name)
{
    for (size_t i = 0; i < program_count(); i++)
        if (!strcmp(boot->modules[i].name, name))
            return &boot->modules[i];
    return NULL;
}

/* Maps [vaddr, vaddr+memsz) and copies the file bytes. Pages shared with a
 * previous segment are reused (their permissions come from the first). */
static int load_segment(struct address_space *as, const uint8_t *file,
                        const struct elf64_phdr *ph)
{
    uint32_t flags = 0;
    if (ph->flags & PF_W)
        flags |= VMM_WRITE;
    if (ph->flags & PF_X)
        flags |= VMM_EXEC;
    if ((flags & VMM_WRITE) && (flags & VMM_EXEC))
        return -8;                              /* refuse W+X segments */

    uint64_t start = ALIGN_DOWN(ph->vaddr, PAGE_SIZE);
    uint64_t end = ALIGN_UP(ph->vaddr + ph->memsz, PAGE_SIZE);
    for (uint64_t va = start; va < end; va += PAGE_SIZE) {
        if (vmm_space_translate(as, va) != (uint64_t)-1)
            continue;
        uint64_t frame = pmm_alloc_page_zeroed();
        if (!frame)
            return -12;
        if (!vmm_space_map(as, va, frame, flags)) {
            pmm_free_page(frame);
            return -12;
        }
    }
    /* Copy through the HHDM, page by page (frames are not contiguous). */
    for (uint64_t done = 0; done < ph->filesz;) {
        uint64_t va = ph->vaddr + done;
        uint64_t in_page = PAGE_SIZE - (va & (PAGE_SIZE - 1));
        uint64_t n = ph->filesz - done < in_page ? ph->filesz - done : in_page;
        memcpy(phys_to_virt(vmm_space_translate(as, va)), file + ph->offset + done, n);
        done += n;
    }
    return 0;
}

static int load_elf(struct address_space *as, const uint8_t *file, size_t size,
                    uint64_t *entry)
{
    const struct elf64_ehdr *eh = (const void *)file;
    if (size < sizeof(*eh) || memcmp(eh->ident, "\x7f" "ELF", 4) ||
        eh->ident[4] != 2 || eh->ident[5] != 1 ||       /* 64-bit, little endian */
        eh->type != 2 || eh->machine != 0x3E ||         /* ET_EXEC, x86_64 */
        eh->phentsize != sizeof(struct elf64_phdr) || eh->phnum == 0 ||
        eh->phnum > 16 || eh->phoff > size ||
        (uint64_t)eh->phnum * sizeof(struct elf64_phdr) > size - eh->phoff)
        return -8;

    const struct elf64_phdr *ph = (const void *)(file + eh->phoff);
    bool entry_ok = false;
    for (unsigned i = 0; i < eh->phnum; i++) {
        if (ph[i].type != PT_LOAD || ph[i].memsz == 0)
            continue;
        if (ph[i].filesz > ph[i].memsz || ph[i].offset > size ||
            ph[i].filesz > size - ph[i].offset || ph[i].vaddr < USER_MIN_ADDR ||
            ph[i].memsz > VMM_USER_TOP || ph[i].vaddr > VMM_USER_TOP - ph[i].memsz ||
            ph[i].vaddr + ph[i].memsz > USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE)
            return -8;
        int r = load_segment(as, file, &ph[i]);
        if (r)
            return r;
        if ((ph[i].flags & PF_X) && eh->entry >= ph[i].vaddr &&
            eh->entry < ph[i].vaddr + ph[i].memsz)
            entry_ok = true;
    }
    if (!entry_ok)
        return -8;
    *entry = eh->entry;
    return 0;
}

static int map_stack(struct address_space *as)
{
    for (unsigned i = 1; i <= USER_STACK_PAGES; i++) {
        uint64_t frame = pmm_alloc_page_zeroed();
        if (!frame || !vmm_space_map(as, USER_STACK_TOP - i * PAGE_SIZE, frame, VMM_WRITE)) {
            if (frame)
                pmm_free_page(frame);
            return -12;
        }
    }
    return 0;
}

/* ---- System V ABI initial stack: argc, argv, envp, auxv ----
 * Written through the HHDM (the new process is not running yet). */

#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_PAGESZ 6
#define AT_ENTRY  9
#define AT_RANDOM 25

struct stack_builder {
    struct address_space *as;
    uint64_t sp;
    bool ok;
};

static void sb_write(struct stack_builder *b, uint64_t va, const void *src, size_t n)
{
    const uint8_t *s = src;
    while (n && b->ok) {
        uint64_t phys = vmm_space_translate(b->as, va);
        if (phys == (uint64_t)-1) {
            b->ok = false;
            return;
        }
        size_t chunk = PAGE_SIZE - (va & (PAGE_SIZE - 1));
        if (chunk > n)
            chunk = n;
        memcpy(phys_to_virt(phys), s, chunk);
        va += chunk;
        s += chunk;
        n -= chunk;
    }
}

static uint64_t sb_push(struct stack_builder *b, const void *src, size_t n, size_t align)
{
    b->sp = (b->sp - n) & ~(uint64_t)(align - 1);
    if (b->sp < USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE + 1024)
        b->ok = false;                           /* keep room for the program */
    sb_write(b, b->sp, src, n);
    return b->sp;
}

static uint64_t random64(void)
{
    uint32_t a, bb, c, d;
    cpuid(1, 0, &a, &bb, &c, &d);
    if (c & (1u << 30)) {                        /* RDRAND */
        uint64_t v;
        for (int i = 0; i < 10; i++) {
            uint8_t ok;
            __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok));
            if (ok)
                return v;
        }
    }
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return (((uint64_t)hi << 32) | lo) * 0x9E3779B97F4A7C15ull;
}

/* Builds the stack and returns the initial RSP (pointing at argc). */
static uint64_t build_exec_stack(struct process *p, const uint8_t *image)
{
    struct stack_builder b = { p->as, USER_STACK_TOP, true };
    const struct elf64_ehdr *eh = (const void *)image;

    /* argv strings: program name, then the argument split on spaces */
    uint64_t argv_va[16];
    int argc = 0;
    argv_va[argc++] = sb_push(&b, p->name, strlen(p->name) + 1, 1);
    char arg[sizeof(p->arg)];
    memcpy(arg, p->arg, sizeof(arg));
    for (char *s = arg; *s && argc < 15;) {
        while (*s == ' ')
            *s++ = '\0';
        if (!*s)
            break;
        char *start = s;
        while (*s && *s != ' ')
            s++;
        bool more = *s != '\0';
        *s = '\0';
        argv_va[argc++] = sb_push(&b, start, strlen(start) + 1, 1);
        if (more)
            s++;
    }
    static const char *const env[] = { "PATH=/apps", "HOME=/" };
    uint64_t env_va[2];
    for (int i = 0; i < 2; i++)
        env_va[i] = sb_push(&b, env[i], strlen(env[i]) + 1, 1);
    uint64_t rnd[2] = { random64(), random64() };
    uint64_t rnd_va = sb_push(&b, rnd, sizeof(rnd), 16);
    uint64_t phdr_va = sb_push(&b, image + eh->phoff,
                               (size_t)eh->phnum * eh->phentsize, 16);

    uint64_t aux[] = {
        AT_PHDR, phdr_va, AT_PHENT, eh->phentsize, AT_PHNUM, eh->phnum,
        AT_PAGESZ, PAGE_SIZE, AT_ENTRY, eh->entry, AT_RANDOM, rnd_va,
        AT_NULL, 0,
    };
    /* Final layout from rsp up: argc, argv[], 0, envp[], 0, auxv[];
     * rsp must be 16-byte aligned at the process entry. */
    size_t words = 1 + (size_t)argc + 1 + 2 + 1 + sizeof(aux) / 8;
    b.sp = (b.sp - words * 8) & ~15ull;
    uint64_t at = b.sp;
    uint64_t v = (uint64_t)argc;
    sb_write(&b, at, &v, 8); at += 8;
    sb_write(&b, at, argv_va, (size_t)argc * 8); at += (uint64_t)argc * 8;
    v = 0;
    sb_write(&b, at, &v, 8); at += 8;
    sb_write(&b, at, env_va, sizeof(env_va)); at += sizeof(env_va);
    sb_write(&b, at, &v, 8); at += 8;
    sb_write(&b, at, aux, sizeof(aux));
    return b.ok ? b.sp : 0;
}

static void process_main(void *arg)
{
    struct process *p = arg;
    vmm_space_activate(p->as);                 /* already done by the switch */
    user_enter(p->entry, p->initial_rsp, 0);
}

int process_spawn(const char *name)
{
    return process_spawn_arg(name, "");
}

/* Reads a whole program file through the VFS (paths start with '/'). */
static void *read_program_file(const char *path, size_t *size)
{
    struct vfs_stat st;
    if (vfs_stat(path, &st) || st.is_dir || st.size == 0 || st.size > (16u << 20))
        return NULL;
    struct file *f;
    if (vfs_open(path, O_RDONLY, &f))
        return NULL;
    void *buf = kmalloc(st.size);
    if (buf && vfs_read(f, buf, st.size) != (long)st.size) {
        kfree(buf);
        buf = NULL;
    }
    vfs_close(f);
    *size = st.size;
    return buf;
}

static int spawn(const char *name, const char *arg, bool foreground)
{
    const void *image;
    size_t image_size;
    void *owned = NULL;
    if (name[0] == '/') {
        owned = read_program_file(name, &image_size);
        if (!owned)
            return -2;
        image = owned;
        const char *base = name;
        for (const char *q = name; *q; q++)
            if (*q == '/')
                base = q + 1;
        name = base;
    } else {
        const struct boot_module *m = program_find(name);
        if (!m)
            return -2;
        image = m->data;
        image_size = m->size;
    }
    int ret = -12;
    struct process *p = kcalloc(1, sizeof(*p));
    if (!p)
        goto out;
    p->as = vmm_space_create();
    if (!p->as) {
        kfree(p);
        goto out;
    }
    int r = load_elf(p->as, image, image_size, &p->entry);
    if (!r)
        r = map_stack(p->as);
    if (!r) {
        snprintf(p->name, sizeof(p->name), "%s", name);
        snprintf(p->arg, sizeof(p->arg), "%s", arg);
        p->initial_rsp = build_exec_stack(p, image);
        if (!p->initial_rsp)
            r = -12;
    }
    if (r) {
        vmm_space_destroy(p->as);
        kfree(p);
        ret = r;
        goto out;
    }
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->arg, sizeof(p->arg), "%s", arg);

    size_t pages = vmm_space_pages(p->as);
    uint64_t entry = p->entry;

    /* proc_lock is held until the thread is registered: even if it runs and
     * dies on another CPU at once, its reap waits for the lock. Once the
     * lock is dropped, p may already be gone (the program can run, exit and
     * be reaped before we get the CPU back): use only the copies below. */
    uint64_t f = spin_lock_irqsave(&proc_lock);
    uint32_t pid = p->pid = next_pid++;
    p->next = procs;
    procs = p;
    struct thread *th = thread_create_for(p->name, process_main, p, p);
    p->thread = th;
    if (th) {
        p->threads = th;
        p->nthreads = 1;
        if (foreground)
            conin_attach(pid);                   /* before it can read */
    } else {
        unlink_process(p);                       /* never ran: still ours */
    }
    spin_unlock_irqrestore(&proc_lock, f);
#ifdef NOVA_KTEST
    if (!strcmp(NOVA_KTEST, "spawnrace"))
        sched_sleep_ms(100);                     /* the program runs and exits meanwhile */
#endif
    if (!th) {
        destroy_process(p);
        goto out;
    }
    klog("proc", "started '%s' pid %u (entry %#lx, %zu pages)", name, pid, entry, pages);
    ret = (int)pid;
out:
    kfree(owned);
    return ret;
}

int process_spawn_arg(const char *name, const char *arg)
{
    return spawn(name, arg, false);
}

int process_spawn_fg(const char *name, const char *arg)
{
    return spawn(name, arg, true);
}

struct process *process_current(void)
{
    return sched_current()->proc;
}

/* Ends the whole process: every other thread is asked to exit (they leave
 * at their next return to user mode), then the caller exits. */
void process_exit(int code)
{
    struct process *p = process_current();
    if (p) {
        uint64_t f = spin_lock_irqsave(&proc_lock);
        bool first = !p->exiting;
        p->exiting = true;
        for (struct thread *t = p->threads; t; t = t->proc_next)
            if (t != sched_current())
                thread_kill(t, code);
        spin_unlock_irqrestore(&proc_lock, f);
        if (first)
            klog("proc", "pid %u '%s' exited with code %d", p->pid, p->name, code);
    }
    thread_exit(code);
}

void process_thread_exit(int code)
{
    struct process *p = process_current();
    uint64_t f = spin_lock_irqsave(&proc_lock);
    uint32_t alive = 0;
    for (struct thread *t = p->threads; t; t = t->proc_next)
        if (t->state != T_DEAD && !t->kill_pending)
            alive++;
    spin_unlock_irqrestore(&proc_lock, f);
    if (alive <= 1)
        process_exit(code);                      /* last thread: whole process */
    thread_exit(code);
}

/* proc_lock held. */
static void unlink_process(struct process *p)
{
    struct process **pp = &procs;
    while (*pp && *pp != p)
        pp = &(*pp)->next;
    if (*pp)
        *pp = p->next;
}

/* p is no longer reachable from the process list. */
static void destroy_process(struct process *p)
{
    /* Diagnosis of a rare double teardown (see docs/phase9-win32.md, 9.10). */
    void *caller = __builtin_return_address(0);
    if (p->destroyed_by)
        panic("destroy_process: pid %u '%s' torn down twice (now from %p, first from %p, "
              "reaped tid %u)", p->pid, p->name, caller, p->destroyed_by, p->reaped_tid);
    p->destroyed_by = caller;
    klog("proc", "pid %u '%s' gone, resources freed", p->pid, p->name);
    uwin_process_exit(p);
    conin_process_gone(p->pid);
    for (int i = 0; i < PROCESS_FDS; i++)
        vfs_close(p->fds[i]);                    /* no I/O: write-through */
    vmm_space_destroy(p->as);
    kfree(p);
}

/* Scheduler hook: thread t (of t->proc) has been freed. Runs after the
 * switch away from it, with interrupts disabled. */
void process_reap(struct thread *t)
{
    struct process *p = t->proc;
    uint64_t f = spin_lock_irqsave(&proc_lock);
    if (p->nthreads == 0)
        panic("process_reap: thread %u of pid %u '%s' reaped after the process", t->tid,
              p->pid, p->name);
    struct thread **pp = &p->threads;
    while (*pp && *pp != t)
        pp = &(*pp)->proc_next;
    if (*pp)
        *pp = t->proc_next;
    if (p->thread == t)
        p->thread = p->threads;
    p->reaped_tid = t->tid;
    bool last = --p->nthreads == 0;
    if (last)
        unlink_process(p);
    spin_unlock_irqrestore(&proc_lock, f);
    if (last)
        destroy_process(p);
}

int process_kill(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&proc_lock);
    for (struct process *p = procs; p; p = p->next) {
        if (p->pid == pid && !p->exiting) {
            p->exiting = true;
            for (struct thread *t = p->threads; t; t = t->proc_next)
                thread_kill(t, -9);
            uint32_t n = p->nthreads;
            spin_unlock_irqrestore(&proc_lock, f);
            klog("proc", "killing pid %u (%u thread(s))", pid, n);
            return 0;
        }
    }
    spin_unlock_irqrestore(&proc_lock, f);
    return -3;
}

bool process_info(size_t index, struct process_info *out)
{
    uint64_t f = spin_lock_irqsave(&proc_lock);
    struct process *p = procs;
    while (p && index--)
        p = p->next;
    if (p) {
        out->pid = p->pid;
        out->nthreads = p->nthreads;
        memcpy(out->name, p->name, sizeof(out->name));
    }
    spin_unlock_irqrestore(&proc_lock, f);
    return p != NULL;
}

struct process *process_at(size_t index)
{
    struct process *p = procs;
    while (p && index--)
        p = p->next;
    return p;
}

/* ------------------------------------------------------------ mmap */

static bool region_free(struct process *p, uint64_t start, uint64_t end)
{
    for (uint32_t i = 0; i < p->nregions; i++)
        if (start < p->regions[i].end && p->regions[i].start < end)
            return false;
    return true;
}

static void region_delete(struct process *p, uint32_t i)
{
    for (uint32_t j = i; j + 1 < p->nregions; j++)
        p->regions[j] = p->regions[j + 1];
    p->nregions--;
}

/* Inserts [start, end) (which must not overlap any region), keeping the list
 * sorted. Regions only record which addresses are taken, so a range that
 * touches a neighbour is merged into it: allocators that grow by many small
 * adjacent mmaps (like mlibc's) then use one slot instead of hundreds. */
static bool region_add(struct process *p, uint64_t start, uint64_t end)
{
    uint32_t i = 0;
    while (i < p->nregions && p->regions[i].start < start)
        i++;
    bool prev = i > 0 && p->regions[i - 1].end == start;
    bool next = i < p->nregions && p->regions[i].start == end;
    if (prev && next) {
        p->regions[i - 1].end = p->regions[i].end;
        region_delete(p, i);
        return true;
    }
    if (prev) {
        p->regions[i - 1].end = end;
        return true;
    }
    if (next) {
        p->regions[i].start = start;
        return true;
    }
    if (p->nregions >= PROCESS_REGIONS)
        return false;
    for (uint32_t j = p->nregions; j > i; j--)
        p->regions[j] = p->regions[j - 1];
    p->regions[i].start = start;
    p->regions[i].end = end;
    p->nregions++;
    return true;
}

/* Removes [start, end) from the bookkeeping, splitting regions if needed. */
static bool region_remove(struct process *p, uint64_t start, uint64_t end)
{
    for (uint32_t i = 0; i < p->nregions; i++) {
        uint64_t s0 = p->regions[i].start, e0 = p->regions[i].end;
        if (end <= s0 || start >= e0)
            continue;
        if (start > s0 && end < e0) {               /* hole in the middle */
            if (p->nregions >= PROCESS_REGIONS)
                return false;
            p->regions[i].end = start;
            region_add(p, end, e0);
            return true;
        }
        if (start <= s0 && end >= e0) {             /* whole region */
            region_delete(p, i);
            i--;
        } else if (start <= s0) {
            p->regions[i].start = end;
        } else {
            p->regions[i].end = start;
        }
    }
    return true;
}

int64_t process_munmap(struct process *p, uint64_t addr, uint64_t len)
{
    if ((addr & (PAGE_SIZE - 1)) || len == 0 || addr >= VMM_USER_TOP ||
        len > VMM_USER_TOP - addr)
        return -22;
    len = ALIGN_UP(len, PAGE_SIZE);
    if (!region_remove(p, addr, addr + len))
        return -12;
    size_t pages = vmm_space_unmap(p->as, addr, len);
    uint64_t bytes = (uint64_t)pages * PAGE_SIZE;
    p->mapped_bytes = bytes > p->mapped_bytes ? 0 : p->mapped_bytes - bytes;
    return 0;
}

int64_t process_mmap(struct process *p, uint64_t addr, uint64_t len, uint32_t prot,
                     bool fixed)
{
    if (len == 0 || len > USER_MAP_LIMIT)
        return -22;
    if ((prot & VMM_WRITE) && (prot & VMM_EXEC))
        return -22;                              /* W^X */
    len = ALIGN_UP(len, PAGE_SIZE);
    if (p->mapped_bytes + len > USER_MAP_LIMIT)
        return -12;

    uint64_t base;
    if (fixed) {
        if ((addr & (PAGE_SIZE - 1)) || addr < 0x10000 || addr >= VMM_USER_TOP ||
            len > VMM_USER_TOP - addr)
            return -22;
        base = addr;
        int64_t r = process_munmap(p, base, len);   /* replaces old mappings */
        if (r)
            return r;
    } else {
        /* First fit in the mmap window, starting after the hint if any. */
        base = (addr >= USER_MAP_BASE && addr < USER_MAP_END) ? ALIGN_UP(addr, PAGE_SIZE)
                                                             : USER_MAP_BASE;
        for (uint32_t i = 0; i < p->nregions; i++)
            if (base < p->regions[i].end && p->regions[i].start < base + len)
                base = p->regions[i].end;
        while (!region_free(p, base, base + len))
            for (uint32_t i = 0; i < p->nregions; i++)
                if (base < p->regions[i].end && p->regions[i].start < base + len)
                    base = p->regions[i].end;
        if (base + len > USER_MAP_END)
            return -12;
    }

    for (uint64_t off = 0; off < len; off += PAGE_SIZE) {
        uint64_t frame = pmm_alloc_page_zeroed();
        if (!frame || !vmm_space_map(p->as, base + off,
                                     frame, (prot & VMM_NONE) ? VMM_WRITE : prot)) {
            if (frame)
                pmm_free_page(frame);
            vmm_space_unmap(p->as, base, off);
            return -12;
        }
    }
    if ((prot & VMM_NONE) && !vmm_space_protect(p->as, base, len, VMM_NONE)) {
        vmm_space_unmap(p->as, base, len);
        return -12;
    }
    if (base >= USER_MAP_BASE && base + len <= USER_MAP_END && !region_add(p, base, base + len)) {
        vmm_space_unmap(p->as, base, len);
        return -12;
    }
    p->mapped_bytes += len;
    return (int64_t)base;
}

uint64_t process_map(struct process *p, uint64_t bytes)
{
    int64_t r = process_mmap(p, 0, bytes, VMM_WRITE, false);
    return r < 0 ? 0 : (uint64_t)r;
}

/* ------------------------------------------------------------ threads */

struct thread_start {
    uint64_t entry, stack, arg;
};

static void user_thread_main(void *arg)
{
    struct thread_start st = *(struct thread_start *)arg;
    kfree(arg);
    user_enter(st.entry, st.stack, st.arg);
}

int64_t process_thread_create(struct process *p, uint64_t entry, uint64_t stack,
                              uint64_t arg)
{
    if (entry >= VMM_USER_TOP || stack >= VMM_USER_TOP || stack < 0x10000)
        return -22;
    if (p->exiting || p->nthreads >= PROCESS_THREADS)
        return -11;                              /* EAGAIN */
    struct thread_start *st = kmalloc(sizeof(*st));
    if (!st)
        return -12;
    st->entry = entry;
    st->stack = stack;
    st->arg = arg;
    uint64_t f = spin_lock_irqsave(&proc_lock);
    struct thread *t = thread_create_for(p->name, user_thread_main, st, p);
    int64_t tid = 0;
    if (t) {
        t->proc_next = p->threads;
        p->threads = t;
        p->nthreads++;
        tid = t->tid;                            /* t may be freed once unlocked */
    }
    spin_unlock_irqrestore(&proc_lock, f);
    if (!t) {
        kfree(st);
        return -12;
    }
    return tid;
}
