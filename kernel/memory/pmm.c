/* NovaOS — bitmap physical memory manager.
 *
 * One bit per 4 KiB frame (1 = used) covering physical memory up to the end
 * of the highest usable region. The bitmap itself lives in the first usable
 * region large enough to hold it and is accessed through the HHDM.
 *
 * Only BOOT_MEM_USABLE memory is handed out. Bootloader-reclaimable memory
 * still holds the boot stack and Limine's responses, so it is kept reserved
 * until a later phase copies everything it needs and reclaims it.
 */
#include <stdbool.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pmm.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <arch/x86_64/cpu.h>


static spinlock_t pmm_lock = SPINLOCK_INIT;
static uint64_t hhdm;
static uint8_t *bitmap;
static size_t bitmap_pages;       /* number of frames the bitmap covers */
static size_t total_usable;
static size_t free_pages;
static size_t next_hint;          /* next-fit search start */

uint64_t hhdm_offset(void) { return hhdm; }

static inline bool test_bit(size_t i) { return bitmap[i / 8] & (1u << (i % 8)); }
static inline void set_bit(size_t i)  { bitmap[i / 8] |= (uint8_t)(1u << (i % 8)); }
static inline void clr_bit(size_t i)  { bitmap[i / 8] &= (uint8_t)~(1u << (i % 8)); }

void pmm_init(const struct boot_info *info)
{
    hhdm = info->hhdm_offset;

    uint64_t top = 0;
    for (size_t i = 0; i < info->mem_region_count; i++) {
        const struct boot_mem_region *r = &info->mem_regions[i];
        if (r->type == BOOT_MEM_USABLE && r->base + r->length > top)
            top = r->base + r->length;
    }
    if (top == 0)
        panic("pmm: no usable memory in the memory map");

    bitmap_pages = top / PAGE_SIZE;
    size_t bitmap_bytes = (bitmap_pages + 7) / 8;
    uint64_t bitmap_size = ALIGN_UP(bitmap_bytes, PAGE_SIZE);

    /* Find a home for the bitmap. */
    uint64_t bitmap_phys = 0;
    for (size_t i = 0; i < info->mem_region_count; i++) {
        const struct boot_mem_region *r = &info->mem_regions[i];
        uint64_t base = ALIGN_UP(r->base, PAGE_SIZE);
        if (base == 0)
            base = PAGE_SIZE;   /* never use physical page 0 */
        uint64_t end = ALIGN_DOWN(r->base + r->length, PAGE_SIZE);
        if (r->type == BOOT_MEM_USABLE && end > base && end - base >= bitmap_size) {
            bitmap_phys = base;
            break;
        }
    }
    if (!bitmap_phys)
        panic("pmm: no region can hold the %lu-byte bitmap", bitmap_size);

    bitmap = (uint8_t *)(bitmap_phys + hhdm);
    memset(bitmap, 0xFF, bitmap_bytes);           /* everything used ... */

    for (size_t i = 0; i < info->mem_region_count; i++) {  /* ... but usable */
        const struct boot_mem_region *r = &info->mem_regions[i];
        if (r->type != BOOT_MEM_USABLE)
            continue;
        uint64_t base = ALIGN_UP(r->base, PAGE_SIZE);
        uint64_t end = ALIGN_DOWN(r->base + r->length, PAGE_SIZE);
        for (uint64_t p = base; p < end; p += PAGE_SIZE) {
            clr_bit(p / PAGE_SIZE);
            total_usable++;
        }
    }

    /* Re-reserve page 0 and the bitmap itself. */
    if (!test_bit(0)) {
        set_bit(0);
        total_usable--;
    }
    for (uint64_t p = bitmap_phys; p < bitmap_phys + bitmap_size; p += PAGE_SIZE)
        set_bit(p / PAGE_SIZE);

    free_pages = 0;
    for (size_t i = 0; i < bitmap_pages; i++)
        if (!test_bit(i))
            free_pages++;

    klog("pmm", "managing %lu MiB (%zu frames up to %#lx), bitmap %lu KiB at %#lx",
         (uint64_t)(total_usable * PAGE_SIZE) >> 20, bitmap_pages, top,
         bitmap_size >> 10, bitmap_phys);
    klog("pmm", "%zu frames free (%lu MiB)", free_pages,
         (uint64_t)(free_pages * PAGE_SIZE) >> 20);
}

uint64_t pmm_alloc_pages(size_t count)
{
    if (count == 0)
        return 0;
    uint64_t flags = spin_lock_irqsave(&pmm_lock);

    for (size_t pass = 0; pass < 2; pass++) {
        size_t start = pass == 0 ? next_hint : 1;
        size_t end = pass == 0 ? bitmap_pages : next_hint + count;
        if (end > bitmap_pages)
            end = bitmap_pages;

        size_t run = 0;
        for (size_t i = start; i < end; i++) {
            if (test_bit(i)) {
                run = 0;
                continue;
            }
            if (++run == count) {
                size_t first = i + 1 - count;
                for (size_t j = first; j <= i; j++)
                    set_bit(j);
                free_pages -= count;
                next_hint = i + 1;
                spin_unlock_irqrestore(&pmm_lock, flags);
                return (uint64_t)first * PAGE_SIZE;
            }
        }
    }
    spin_unlock_irqrestore(&pmm_lock, flags);
    return 0;
}

uint64_t pmm_alloc_page(void)
{
    return pmm_alloc_pages(1);
}

uint64_t pmm_alloc_page_zeroed(void)
{
    uint64_t p = pmm_alloc_page();
    if (p)
        memset(phys_to_virt(p), 0, PAGE_SIZE);
    return p;
}

void pmm_free_pages(uint64_t phys, size_t count)
{
    if (phys % PAGE_SIZE)
        panic("pmm_free: unaligned address %#lx", phys);
    uint64_t flags = spin_lock_irqsave(&pmm_lock);
    for (size_t k = 0; k < count; k++) {
        size_t i = phys / PAGE_SIZE + k;
        if (i == 0 || i >= bitmap_pages)
            panic("pmm_free: address %#lx outside managed memory",
                  (uint64_t)i * PAGE_SIZE);
        if (!test_bit(i))
            panic("pmm_free: double free of frame %#lx", (uint64_t)i * PAGE_SIZE);
        clr_bit(i);
        free_pages++;
        if (i < next_hint)
            next_hint = i;
    }
    spin_unlock_irqrestore(&pmm_lock, flags);
}

void pmm_free_page(uint64_t phys)
{
    pmm_free_pages(phys, 1);
}

size_t pmm_total_pages(void) { return total_usable; }
size_t pmm_free_count(void) { return free_pages; }
