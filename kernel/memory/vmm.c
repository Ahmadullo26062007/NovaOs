/* NovaOS — virtual memory manager.
 *
 * vmm_init() builds a fresh set of page tables instead of keeping Limine's:
 *  - kernel image mapped per segment with exact permissions (W^X),
 *  - HHDM recreated at the same offset Limine used (so every pointer the
 *    bootloader gave us stays valid), with 2 MiB pages where possible,
 *    always non-executable; the kernel image alias in the HHDM is read-only,
 *  - framebuffer mapped write-combining through a reprogrammed PAT.
 */
#include <arch/x86_64/cpu.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pmm.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/heap.h>
#include <nova/smp.h>
#include <nova/vmm.h>

/* Page table entry bits */
#define PTE_P     (1ull << 0)
#define PTE_W     (1ull << 1)
#define PTE_U     (1ull << 2)
#define PTE_PWT   (1ull << 3)
#define PTE_PCD   (1ull << 4)
#define PTE_PS    (1ull << 7)
#define PTE_NONE  (1ull << 9)   /* software: PROT_NONE page, frame kept, P=0 */
#define PTE_NX    (1ull << 63)
#define PTE_ADDR  0x000ffffffffff000ull

#define SIZE_2M   (2ull << 20)

/* PAT layout we program (index = PAT:PCD:PWT):
 *   0 WB   1 WC   2 UC-  3 UC   4 WB   5 WT   6 UC-  7 UC
 * Index 0 (no bits) stays write-back, index 1 (PWT) becomes write-combining,
 * index 3 (PCD|PWT) is strong uncached. */
#define PAT_VALUE 0x0007040600070106ull

extern char __kernel_start[], __text_start[], __rodata_start[],
            __data_start[], __kernel_end[];


static spinlock_t vmm_lock = SPINLOCK_INIT;
static uint64_t *pml4;            /* virtual (HHDM) pointer */
static uint64_t pml4_phys;
static bool nx_enabled;
static uint64_t mmio_next = VMM_MMIO_BASE;
static size_t pages_4k, pages_2m;

static uint64_t leaf_flags(uint32_t flags)
{
    uint64_t f = PTE_P;
    if (flags & VMM_WRITE) f |= PTE_W;
    if (flags & VMM_USER)  f |= PTE_U;
    if (flags & VMM_WC)    f |= PTE_PWT;
    if (flags & VMM_UC)    f |= PTE_PWT | PTE_PCD;
    if (!(flags & VMM_EXEC) && nx_enabled) f |= PTE_NX;
    return f;
}

/* Returns the next-level table for `entry`, creating it if `create`. */
static uint64_t *next_table(uint64_t *table, size_t index, bool create, bool user)
{
    uint64_t e = table[index];
    if (e & PTE_P) {
        if (e & PTE_PS)
            return NULL;           /* covered by a huge page */
        if (user && !(e & PTE_U))
            table[index] = e | PTE_U;
        return phys_to_virt(e & PTE_ADDR);
    }
    if (!create)
        return NULL;
    uint64_t p = pmm_alloc_page_zeroed();
    if (!p)
        return NULL;
    table[index] = p | PTE_P | PTE_W | (user ? PTE_U : 0);
    return phys_to_virt(p);
}

static inline size_t idx(uint64_t virt, int level)
{
    return (virt >> (12 + 9 * level)) & 0x1FF;
}

/* Walks to the PT/PD entry for `virt`; level 0 = 4K PTE, level 1 = 2M PDE. */
static uint64_t *walk_in(uint64_t *root, uint64_t virt, int level, bool create,
                         bool user)
{
    uint64_t *t = root;
    for (int l = 3; l > level; l--) {
        t = next_table(t, idx(virt, l), create, user);
        if (!t)
            return NULL;
    }
    return &t[idx(virt, level)];
}

static uint64_t *walk(uint64_t virt, int level, bool create, bool user)
{
    return walk_in(pml4, virt, level, create, user);
}

static bool map_4k_in(uint64_t *root, uint64_t virt, uint64_t phys, uint32_t flags)
{
    uint64_t *pte = walk_in(root, virt, 0, true, flags & VMM_USER);
    if (!pte) {
        /* Either out of memory or already inside a 2 MiB mapping. */
        uint64_t *pde = walk_in(root, virt, 1, false, false);
        return pde && (*pde & PTE_P) && (*pde & PTE_PS);
    }
    *pte = (phys & PTE_ADDR) | leaf_flags(flags);
    pages_4k++;
    return true;
}

static bool map_4k(uint64_t virt, uint64_t phys, uint32_t flags)
{
    return map_4k_in(pml4, virt, phys, flags);
}

static bool map_2m(uint64_t virt, uint64_t phys, uint32_t flags)
{
    uint64_t *pde = walk(virt, 1, true, flags & VMM_USER);
    if (!pde)
        return false;
    if ((*pde & PTE_P) && !(*pde & PTE_PS))
        return false;   /* a 4 KiB table already lives here */
    /* In a 2 MiB entry the PAT bit is bit 12; we only use PWT/PCD. */
    *pde = (phys & ~(SIZE_2M - 1) & PTE_ADDR) | leaf_flags(flags) | PTE_PS;
    pages_2m++;
    return true;
}

static void map_range(uint64_t virt, uint64_t phys, uint64_t len, uint32_t flags,
                      bool allow_huge)
{
    uint64_t end = phys + len;
    while (phys < end) {
        if (allow_huge && !(virt & (SIZE_2M - 1)) && !(phys & (SIZE_2M - 1)) &&
            end - phys >= SIZE_2M && map_2m(virt, phys, flags)) {
            virt += SIZE_2M;
            phys += SIZE_2M;
            continue;
        }
        if (!map_4k(virt, phys, flags))
            panic("vmm: out of memory mapping %#lx", virt);
        virt += PAGE_SIZE;
        phys += PAGE_SIZE;
    }
}

static void map_kernel_segment(const struct boot_info *info, char *start,
                               char *end, uint32_t flags)
{
    uint64_t vs = ALIGN_DOWN((uint64_t)start, PAGE_SIZE);
    uint64_t ve = ALIGN_UP((uint64_t)end, PAGE_SIZE);
    uint64_t ps = vs - info->kernel_virt_base + info->kernel_phys_base;
    map_range(vs, ps, ve - vs, flags, false);
}

void vmm_init(const struct boot_info *info)
{
    nx_enabled = rdmsr(MSR_EFER) & EFER_NXE;

    pml4_phys = pmm_alloc_page_zeroed();
    if (!pml4_phys)
        panic("vmm: cannot allocate PML4");
    pml4 = phys_to_virt(pml4_phys);

    /* Pre-create all 256 kernel-half PML4 entries, so later address spaces
     * (Phase 5) can share them by copying the upper half of the PML4. */
    for (size_t i = 256; i < 512; i++)
        if (!next_table(pml4, i, true, false))
            panic("vmm: cannot allocate kernel PDPTs");

    /* 1. Kernel image, W^X. */
    map_kernel_segment(info, __kernel_start, __text_start, VMM_WRITE);
    map_kernel_segment(info, __text_start, __rodata_start, VMM_EXEC);
    map_kernel_segment(info, __rodata_start, __data_start, 0);
    map_kernel_segment(info, __data_start, __kernel_end, VMM_WRITE);

    /* 2. HHDM. */
    uint64_t hhdm = info->hhdm_offset;
    for (size_t i = 0; i < info->mem_region_count; i++) {
        const struct boot_mem_region *r = &info->mem_regions[i];
        uint32_t flags;
        switch (r->type) {
        case BOOT_MEM_USABLE:
        case BOOT_MEM_BOOTLOADER_RECLAIMABLE:
        case BOOT_MEM_ACPI_RECLAIMABLE:
        case BOOT_MEM_ACPI_NVS:
        case BOOT_MEM_RESERVED_MAPPED:
            flags = VMM_WRITE;
            break;
        case BOOT_MEM_KERNEL_AND_MODULES:
            flags = 0;          /* read-only alias of the kernel image */
            break;
        default:
            continue;           /* reserved, bad, framebuffer (below) */
        }
        uint64_t base = ALIGN_DOWN(r->base, PAGE_SIZE);
        uint64_t end = ALIGN_UP(r->base + r->length, PAGE_SIZE);
        map_range(base + hhdm, base, end - base, flags, true);
    }

    /* 3. Framebuffer, write-combining. */
    if (info->has_framebuffer) {
        const struct boot_framebuffer *fb = &info->framebuffer;
        uint64_t phys = (uint64_t)fb->address - hhdm;
        uint64_t base = ALIGN_DOWN(phys, PAGE_SIZE);
        uint64_t end = ALIGN_UP(phys + fb->pitch * fb->height, PAGE_SIZE);
        map_range(base + hhdm, base, end - base, VMM_WRITE | VMM_WC, true);
    }

    /* 4. Program the PAT, then switch. Interrupts are still disabled. */
    wrmsr(MSR_PAT, PAT_VALUE);
    __asm__ volatile("wbinvd" ::: "memory");
    write_cr3(pml4_phys);

    klog("vmm", "new page tables active: PML4 at %#lx, %zu x 4K + %zu x 2M pages, NX %s",
         pml4_phys, pages_4k, pages_2m, nx_enabled ? "on" : "unsupported");
    klog("vmm", "kernel: text %p-%p RX, rodata %p-%p R, data %p-%p RW",
         (void *)__text_start, (void *)__rodata_start, (void *)__rodata_start,
         (void *)__data_start, (void *)__data_start, (void *)__kernel_end);
}

void vmm_init_cpu(void)
{
    /* Every CPU needs the same PAT layout, or WC/UC mappings break. */
    wrmsr(MSR_PAT, PAT_VALUE);
    __asm__ volatile("wbinvd" ::: "memory");
    write_cr3(pml4_phys);
}

bool vmm_map_page(uint64_t virt, uint64_t phys, uint32_t flags)
{
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    bool ok = map_4k(ALIGN_DOWN(virt, PAGE_SIZE), phys, flags);
    invlpg(virt);
    spin_unlock_irqrestore(&vmm_lock, f);
    return ok;
}

uint64_t vmm_unmap_page(uint64_t virt)
{
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    uint64_t *pte = walk(virt, 0, false, false);
    uint64_t phys = 0;
    if (pte && (*pte & PTE_P)) {
        phys = *pte & PTE_ADDR;
        *pte = 0;
        invlpg(virt);
    }
    spin_unlock_irqrestore(&vmm_lock, f);
    return phys;
}

uint64_t vmm_translate(uint64_t virt)
{
    uint64_t *pde = walk(virt, 1, false, false);
    if (!pde || !(*pde & PTE_P))
        return (uint64_t)-1;
    if (*pde & PTE_PS)
        return (*pde & PTE_ADDR & ~(SIZE_2M - 1)) + (virt & (SIZE_2M - 1));
    uint64_t *pte = walk(virt, 0, false, false);
    if (!pte || !(*pte & PTE_P))
        return (uint64_t)-1;
    return (*pte & PTE_ADDR) + (virt & (PAGE_SIZE - 1));
}

void *vmm_map_mmio(uint64_t phys, size_t size)
{
    uint64_t base = ALIGN_DOWN(phys, PAGE_SIZE);
    uint64_t end = ALIGN_UP(phys + size, PAGE_SIZE);
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    if (mmio_next + (end - base) > VMM_MMIO_BASE + VMM_MMIO_MAX)
        panic("vmm: MMIO window exhausted");
    uint64_t virt = mmio_next;          /* reserve the range atomically */
    mmio_next += end - base;
    spin_unlock_irqrestore(&vmm_lock, f);
    for (uint64_t p = base; p < end; p += PAGE_SIZE)
        if (!vmm_map_page(virt + (p - base), p, VMM_WRITE | VMM_UC))
            panic("vmm: cannot map MMIO %#lx", p);
    return (void *)(virt + (phys - base));
}

/* ------------------------------------------------------------ address spaces */

struct address_space {
    uint64_t pml4_phys;
    uint64_t *pml4;
    size_t user_pages;
};

struct address_space *vmm_space_create(void)
{
    struct address_space *as = kcalloc(1, sizeof(*as));
    if (!as)
        return NULL;
    as->pml4_phys = pmm_alloc_page_zeroed();
    if (!as->pml4_phys) {
        kfree(as);
        return NULL;
    }
    as->pml4 = phys_to_virt(as->pml4_phys);
    /* Share the kernel half: all 256 kernel PDPTs already exist, so later
     * kernel mappings show up in every address space automatically. */
    for (size_t i = 256; i < 512; i++)
        as->pml4[i] = pml4[i];
    return as;
}

bool vmm_space_map(struct address_space *as, uint64_t virt, uint64_t phys,
                   uint32_t flags)
{
    if (virt >= VMM_USER_TOP)
        return false;
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    /* Never silently replace a page that holds a frame (it would leak). */
    uint64_t *old = walk_in(as->pml4, ALIGN_DOWN(virt, PAGE_SIZE), 0, false, false);
    if (old && (*old & (PTE_P | PTE_NONE))) {
        spin_unlock_irqrestore(&vmm_lock, f);
        return false;
    }
    bool ok = map_4k_in(as->pml4, ALIGN_DOWN(virt, PAGE_SIZE), phys, flags | VMM_USER);
    if (ok)
        as->user_pages++;
    spin_unlock_irqrestore(&vmm_lock, f);
    return ok;
}

/* Leaf PTE for a user address, only if every level allows user access. */
static uint64_t user_pte(struct address_space *as, uint64_t virt)
{
    uint64_t *t = as->pml4;
    for (int l = 3; l >= 0; l--) {
        uint64_t e = t[idx(virt, l)];
        if (!(e & PTE_P) || !(e & PTE_U) || (e & PTE_PS))
            return 0;
        if (l == 0)
            return e;
        t = phys_to_virt(e & PTE_ADDR);
    }
    return 0;
}

bool vmm_space_check(struct address_space *as, uint64_t virt, size_t len,
                     bool write)
{
    if (len == 0)
        return true;
    if (virt >= VMM_USER_TOP || len > VMM_USER_TOP - virt)
        return false;
    for (uint64_t p = ALIGN_DOWN(virt, PAGE_SIZE); p < virt + len; p += PAGE_SIZE) {
        uint64_t e = user_pte(as, p);
        if (!e || (write && !(e & PTE_W)))
            return false;
    }
    return true;
}

uint64_t vmm_space_translate(struct address_space *as, uint64_t virt)
{
    uint64_t e = user_pte(as, virt);
    return e ? (e & PTE_ADDR) + (virt & (PAGE_SIZE - 1)) : (uint64_t)-1;
}

void vmm_space_activate(struct address_space *as)
{
    uint64_t want = as ? as->pml4_phys : pml4_phys;
    if (read_cr3() != want)
        write_cr3(want);
}

/* Frees every user page and page table (the kernel half is shared). */
void vmm_space_destroy(struct address_space *as)
{
    if (read_cr3() == as->pml4_phys)
        write_cr3(pml4_phys);
    for (size_t i4 = 0; i4 < 256; i4++) {
        uint64_t e4 = as->pml4[i4];
        if (!(e4 & PTE_P))
            continue;
        uint64_t *pdpt = phys_to_virt(e4 & PTE_ADDR);
        for (size_t i3 = 0; i3 < 512; i3++) {
            uint64_t e3 = pdpt[i3];
            if (!(e3 & PTE_P) || (e3 & PTE_PS))
                continue;
            uint64_t *pd = phys_to_virt(e3 & PTE_ADDR);
            for (size_t i2 = 0; i2 < 512; i2++) {
                uint64_t e2 = pd[i2];
                if (!(e2 & PTE_P) || (e2 & PTE_PS))
                    continue;
                uint64_t *pt = phys_to_virt(e2 & PTE_ADDR);
                for (size_t i1 = 0; i1 < 512; i1++)
                    if (pt[i1] & (PTE_P | PTE_NONE))
                        pmm_free_page(pt[i1] & PTE_ADDR);
                pmm_free_page(e2 & PTE_ADDR);
            }
            pmm_free_page(e3 & PTE_ADDR);
        }
        pmm_free_page(e4 & PTE_ADDR);
    }
    pmm_free_page(as->pml4_phys);
    kfree(as);
}

size_t vmm_space_pages(const struct address_space *as)
{
    return as->user_pages;
}

/* User leaf PTE that holds a frame (present or PROT_NONE), or NULL. */
static uint64_t *user_leaf(struct address_space *as, uint64_t virt)
{
    if (virt >= VMM_USER_TOP)
        return NULL;
    uint64_t *pte = walk_in(as->pml4, virt, 0, false, false);
    return (pte && (*pte & (PTE_P | PTE_NONE))) ? pte : NULL;
}

/* Changes the permissions of mapped user pages (frames are kept).
 * VMM_NONE makes them inaccessible (any access faults) without freeing. */
bool vmm_space_protect(struct address_space *as, uint64_t virt, size_t len,
                       uint32_t flags)
{
    if ((flags & VMM_WRITE) && (flags & VMM_EXEC))
        return false;                            /* W^X */
    if (len == 0 || virt >= VMM_USER_TOP || len > VMM_USER_TOP - virt)
        return false;
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    uint64_t start = ALIGN_DOWN(virt, PAGE_SIZE), end = virt + len;
    for (uint64_t p = start; p < end; p += PAGE_SIZE)
        if (!user_leaf(as, p)) {
            spin_unlock_irqrestore(&vmm_lock, f);
            return false;
        }
    for (uint64_t p = start; p < end; p += PAGE_SIZE) {
        uint64_t *pte = user_leaf(as, p);
        uint64_t frame = *pte & PTE_ADDR;
        *pte = (flags & VMM_NONE) ? (frame | PTE_NONE)
                                  : (frame | leaf_flags(flags | VMM_USER));
        if (read_cr3() == as->pml4_phys)
            invlpg(p);
    }
    spin_unlock_irqrestore(&vmm_lock, f);
    smp_tlb_shootdown();                 /* other threads may run elsewhere */
    return true;
}

/* Unmaps and frees every page in the range that holds a frame.
 * Frames are only freed after every other CPU has flushed its TLB, in
 * batches (no allocation under vmm_lock: the heap itself maps pages). */
size_t vmm_space_unmap(struct address_space *as, uint64_t virt, size_t len)
{
    if (len == 0 || virt >= VMM_USER_TOP || len > VMM_USER_TOP - virt)
        return 0;
    size_t freed = 0;
    uint64_t p = ALIGN_DOWN(virt, PAGE_SIZE), end = virt + len;
    while (p < end) {
        uint64_t batch[64];
        unsigned n = 0;
        uint64_t f = spin_lock_irqsave(&vmm_lock);
        for (; p < end && n < 64; p += PAGE_SIZE) {
            uint64_t *pte = user_leaf(as, p);
            if (!pte)
                continue;
            batch[n++] = *pte & PTE_ADDR;
            *pte = 0;
            if (read_cr3() == as->pml4_phys)
                invlpg(p);
            if (as->user_pages)
                as->user_pages--;
        }
        spin_unlock_irqrestore(&vmm_lock, f);
        if (!n)
            continue;
        smp_tlb_shootdown();             /* nobody can still reach the frames */
        for (unsigned i = 0; i < n; i++)
            pmm_free_page(batch[i]);
        freed += n;
    }
    return freed;
}

bool vmm_space_mapped(struct address_space *as, uint64_t virt)
{
    return user_leaf(as, virt) != NULL;
}

/* Permissions of one user page: -1 if it holds no frame, else VMM_NONE,
 * or VMM_WRITE / VMM_EXEC / 0 (read-only) as set by vmm_space_map/protect. */
int vmm_space_query(struct address_space *as, uint64_t virt)
{
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    uint64_t *pte = user_leaf(as, ALIGN_DOWN(virt, PAGE_SIZE));
    int r = -1;
    if (pte) {
        uint64_t e = *pte;
        if (!(e & PTE_P))
            r = VMM_NONE;
        else
            r = ((e & PTE_W) ? VMM_WRITE : 0) | ((nx_enabled && !(e & PTE_NX)) ? VMM_EXEC : 0);
    }
    spin_unlock_irqrestore(&vmm_lock, f);
    return r;
}
