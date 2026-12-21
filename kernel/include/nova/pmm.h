/* NovaOS — physical memory manager (4 KiB page frames, bitmap). */
#ifndef NOVA_PMM_H
#define NOVA_PMM_H

#include <stdint.h>
#include <stddef.h>
#include <nova/boot.h>

#define PAGE_SIZE  ((uint64_t)4096)
#define PAGE_SHIFT 12

#define ALIGN_DOWN(x, a) ((x) & ~((uint64_t)(a) - 1))
#define ALIGN_UP(x, a)   ALIGN_DOWN((x) + (a) - 1, (a))

void pmm_init(const struct boot_info *info);

/* Returns the physical address of a free page, or 0 when out of memory.
 * Physical page 0 is never handed out, so 0 is a safe error value. */
uint64_t pmm_alloc_page(void);
/* Same, but the page is zero-filled. */
uint64_t pmm_alloc_page_zeroed(void);
/* Physically contiguous run of `count` pages, or 0. */
uint64_t pmm_alloc_pages(size_t count);
void pmm_free_page(uint64_t phys);
void pmm_free_pages(uint64_t phys, size_t count);

size_t pmm_total_pages(void);   /* usable pages managed by the PMM */
size_t pmm_free_count(void);

/* Physical <-> virtual through the higher-half direct map. */
uint64_t hhdm_offset(void);
static inline void *phys_to_virt(uint64_t phys) { return (void *)(phys + hhdm_offset()); }
static inline uint64_t virt_to_phys_hhdm(const void *v) { return (uint64_t)v - hhdm_offset(); }

#endif
