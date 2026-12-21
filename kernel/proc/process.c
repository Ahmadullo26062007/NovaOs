/* NovaOS — process creation, ELF64 loading and teardown. */
#include <arch/x86_64/cpu.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/pmm.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/string.h>
#include <nova/vmm.h>
#include <nova/uwin.h>
#include <nova/vfs.h>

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

extern void user_enter(uint64_t rip, uint64_t rsp);

static const struct boot_info *boot;
static struct process *procs;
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

static void process_main(void *arg)
{
    struct process *p = arg;
    vmm_space_activate(p->as);                 /* already done by the switch */
    user_enter(p->entry, USER_STACK_TOP - 16);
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

int process_spawn_arg(const char *name, const char *arg)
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
    if (r) {
        vmm_space_destroy(p->as);
        kfree(p);
        ret = r;
        goto out;
    }
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->arg, sizeof(p->arg), "%s", arg);
    p->map_next = USER_MAP_BASE;

    uint64_t f = irq_save();
    p->pid = next_pid++;
    p->next = procs;
    procs = p;
    irq_restore(f);

    p->thread = thread_create_for(p->name, process_main, p, p);
    if (!p->thread) {
        process_reap(p);
        goto out;
    }
    klog("proc", "started '%s' pid %u (entry %#lx, %zu pages)", p->name, p->pid,
         p->entry, vmm_space_pages(p->as));
    ret = (int)p->pid;
out:
    kfree(owned);
    return ret;
}

struct process *process_current(void)
{
    return sched_current()->proc;
}

void process_exit(int code)
{
    struct process *p = process_current();
    if (p)
        klog("proc", "pid %u '%s' exited with code %d", p->pid, p->name, code);
    thread_exit(code);
}

/* Called by the scheduler once the process' thread is off the CPU. */
void process_reap(struct process *p)
{
    uwin_process_exit(p);
    for (int i = 0; i < PROCESS_FDS; i++)
        vfs_close(p->fds[i]);                    /* no I/O: write-through */
    uint64_t f = irq_save();
    struct process **pp = &procs;
    while (*pp && *pp != p)
        pp = &(*pp)->next;
    if (*pp)
        *pp = p->next;
    irq_restore(f);
    vmm_space_destroy(p->as);
    kfree(p);
}

int process_kill(uint32_t pid)
{
    for (struct process *p = procs; p; p = p->next) {
        if (p->pid == pid) {
            klog("proc", "killing pid %u '%s'", pid, p->name);
            return thread_kill(p->thread, -9) ? 0 : -3;
        }
    }
    return -3;
}

struct process *process_at(size_t index)
{
    struct process *p = procs;
    while (p && index--)
        p = p->next;
    return p;
}

uint64_t process_map(struct process *p, uint64_t bytes)
{
    if (bytes == 0 || bytes > USER_MAP_LIMIT)
        return 0;
    uint64_t size = ALIGN_UP(bytes, PAGE_SIZE);
    if (p->map_next + size > USER_MAP_BASE + USER_MAP_LIMIT)
        return 0;
    uint64_t base = p->map_next;
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        uint64_t frame = pmm_alloc_page_zeroed();
        if (!frame || !vmm_space_map(p->as, base + off, frame, VMM_WRITE)) {
            if (frame)
                pmm_free_page(frame);
            return 0;   /* pages mapped so far are freed with the process */
        }
    }
    p->map_next = base + size;
    return base;
}
