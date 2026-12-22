/* NovaOS — virtual memory manager (x86_64 4-level paging).
 *
 * Kernel address space layout:
 *   0x0000000000000000  user space (per process) up to VMM_USER_TOP
 *   0xffff800000000000  HHDM: direct map of physical memory (Limine offset)
 *   0xffffc00000000000  kernel heap        (grows up, see heap.c)
 *   0xffffd00000000000  MMIO mappings      (bump-allocated, uncached)
 *   0xffffffff80000000  kernel image       (W^X per segment)
 */
#ifndef NOVA_VMM_H
#define NOVA_VMM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <nova/boot.h>

#define VMM_HEAP_BASE ((uint64_t)0xffffc00000000000)
#define VMM_HEAP_MAX  ((uint64_t)1 << 30)           /* 1 GiB heap window */
#define VMM_MMIO_BASE ((uint64_t)0xffffd00000000000)
#define VMM_MMIO_MAX  ((uint64_t)1 << 32)

#define VMM_USER_TOP  ((uint64_t)0x0000800000000000)

/* Mapping flags */
#define VMM_WRITE  (1u << 0)
#define VMM_EXEC   (1u << 1)
#define VMM_USER   (1u << 2)
#define VMM_WC     (1u << 3)   /* write-combining (framebuffers) */
#define VMM_UC     (1u << 4)   /* strong uncached (MMIO registers) */
#define VMM_NONE   (1u << 5)   /* vmm_space_protect: no access (PROT_NONE) */

void vmm_init(const struct boot_info *info);
/* Switches an application processor to the kernel page tables + PAT. */
void vmm_init_cpu(void);

/* Maps one 4 KiB page. Allocates page tables as needed.
 * Returns false if a page table could not be allocated. */
bool vmm_map_page(uint64_t virt, uint64_t phys, uint32_t flags);
/* Unmaps one 4 KiB page; returns its physical address (0 if unmapped). */
uint64_t vmm_unmap_page(uint64_t virt);
/* Physical address backing `virt`, or (uint64_t)-1 if unmapped. */
uint64_t vmm_translate(uint64_t virt);
/* Maps a device register range uncached and returns its virtual address. */
void *vmm_map_mmio(uint64_t phys, size_t size);

/* ---- per-process address spaces (user half; kernel half is shared) ---- */
struct address_space;

struct address_space *vmm_space_create(void);
/* Destroys the space and frees every page mapped into its user half. */
void vmm_space_destroy(struct address_space *as);
/* Maps one user page (VMM_USER is implied). The frame is owned by the
 * space and freed by vmm_space_destroy(). */
bool vmm_space_map(struct address_space *as, uint64_t virt, uint64_t phys,
                   uint32_t flags);
/* True if [virt, virt+len) is mapped user-accessible (and writable if asked). */
bool vmm_space_check(struct address_space *as, uint64_t virt, size_t len, bool write);
uint64_t vmm_space_translate(struct address_space *as, uint64_t virt);
/* Loads the space into CR3 (NULL = kernel-only page tables). */
void vmm_space_activate(struct address_space *as);
size_t vmm_space_pages(const struct address_space *as);
/* Frees the frames of every mapped page in the range; returns the count. */
size_t vmm_space_unmap(struct address_space *as, uint64_t virt, size_t len);
/* True if the page holds a frame (accessible or PROT_NONE). */
bool vmm_space_mapped(struct address_space *as, uint64_t virt);
/* New permissions (VMM_WRITE / VMM_EXEC, never both; VMM_NONE = no access). */
bool vmm_space_protect(struct address_space *as, uint64_t virt, size_t len,
                       uint32_t flags);
/* Permissions of one user page: -1 = no frame, else VMM_NONE or
 * VMM_WRITE / VMM_EXEC / 0 (read-only). */
int vmm_space_query(struct address_space *as, uint64_t virt);

#endif
