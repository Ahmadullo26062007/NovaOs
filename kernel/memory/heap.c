/* NovaOS — kernel heap.
 *
 * A first-fit allocator over one contiguous virtual window
 * (VMM_HEAP_BASE .. +VMM_HEAP_MAX). The window is backed lazily: when no
 * free block fits, more pages are taken from the PMM and mapped at the end.
 *
 * Every block starts with a 32-byte header; blocks form a doubly linked list
 * in address order, which makes splitting and coalescing of neighbours O(1).
 * A magic value in each header catches double frees and heap corruption.
 */
#include <stdbool.h>
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/pmm.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/vmm.h>

#define HEAP_ALIGN   16
#define MAGIC_USED   0xA110CA7EDB10C000ull
#define MAGIC_FREE   0xF4EEB10CF4EEB100ull
#define MIN_SPLIT    64            /* don't leave free fragments smaller */
#define GROW_MIN     (64 * 1024)   /* grow the heap in >= 64 KiB steps */

struct block {
    uint64_t magic;
    size_t size;                   /* payload size in bytes */
    struct block *prev, *next;     /* address-ordered list */
};
_Static_assert(sizeof(struct block) % HEAP_ALIGN == 0, "header alignment");


static spinlock_t heap_lock = SPINLOCK_INIT;
static struct block *head, *tail;
static uint64_t heap_end = VMM_HEAP_BASE;   /* end of mapped window */

static inline void *payload(struct block *b) { return (void *)(b + 1); }
static inline struct block *header(void *p) { return (struct block *)p - 1; }
static inline uint64_t block_end(struct block *b)
{
    return (uint64_t)payload(b) + b->size;
}

/* Maps at least `bytes` more memory and returns it as a free block. */
static struct block *grow(size_t bytes)
{
    size_t len = ALIGN_UP(bytes + sizeof(struct block), PAGE_SIZE);
    if (len < GROW_MIN)
        len = GROW_MIN;
    if (heap_end + len > VMM_HEAP_BASE + VMM_HEAP_MAX)
        return NULL;

    for (uint64_t off = 0; off < len; off += PAGE_SIZE) {
        uint64_t phys = pmm_alloc_page();
        if (!phys || !vmm_map_page(heap_end + off, phys, VMM_WRITE)) {
            if (phys)
                pmm_free_page(phys);
            /* Roll back what was mapped in this attempt. */
            for (uint64_t r = 0; r < off; r += PAGE_SIZE)
                pmm_free_page(vmm_unmap_page(heap_end + r));
            return NULL;
        }
    }

    uint64_t start = heap_end;
    heap_end += len;

    /* Extend the last block if it is free and touches the new memory. */
    if (tail && tail->magic == MAGIC_FREE && block_end(tail) == start) {
        tail->size += len;
        return tail;
    }

    struct block *b = (struct block *)start;
    b->magic = MAGIC_FREE;
    b->size = len - sizeof(struct block);
    b->prev = tail;
    b->next = NULL;
    if (tail)
        tail->next = b;
    else
        head = b;
    tail = b;
    return b;
}

static void split(struct block *b, size_t size)
{
    if (b->size < size + sizeof(struct block) + MIN_SPLIT)
        return;
    struct block *rest = (struct block *)((uint8_t *)payload(b) + size);
    rest->magic = MAGIC_FREE;
    rest->size = b->size - size - sizeof(struct block);
    rest->prev = b;
    rest->next = b->next;
    if (b->next)
        b->next->prev = rest;
    else
        tail = rest;
    b->next = rest;
    b->size = size;
}

/* Merges b with its successor if both are free and adjacent. */
static void merge_next(struct block *b)
{
    struct block *n = b->next;
    if (!n || n->magic != MAGIC_FREE || block_end(b) != (uint64_t)n)
        return;
    b->size += sizeof(struct block) + n->size;
    b->next = n->next;
    if (n->next)
        n->next->prev = b;
    else
        tail = b;
    n->magic = 0;
}

void heap_init(void)
{
    if (!grow(GROW_MIN))
        panic("heap: cannot map initial heap");
    klog("heap", "ready at %#lx (window %lu MiB)", VMM_HEAP_BASE,
         VMM_HEAP_MAX >> 20);
}

void *kmalloc(size_t size)
{
    if (size == 0 || size > VMM_HEAP_MAX)
        return NULL;
    size = ALIGN_UP(size, HEAP_ALIGN);

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block *b = head;
    for (; b; b = b->next)
        if (b->magic == MAGIC_FREE && b->size >= size)
            break;
    if (!b)
        b = grow(size);
    if (!b || b->size < size) {
        spin_unlock_irqrestore(&heap_lock, flags);
        return NULL;
    }
    split(b, size);
    b->magic = MAGIC_USED;
    spin_unlock_irqrestore(&heap_lock, flags);
    return payload(b);
}

void *kcalloc(size_t count, size_t size)
{
    if (size && count > (size_t)-1 / size)
        return NULL;
    void *p = kmalloc(count * size);
    if (p)
        memset(p, 0, count * size);
    return p;
}

void kfree(void *ptr)
{
    if (!ptr)
        return;
    if ((uint64_t)ptr < VMM_HEAP_BASE || (uint64_t)ptr >= heap_end ||
        ((uint64_t)ptr & (HEAP_ALIGN - 1)))
        panic("kfree: %p is not a heap pointer", ptr);

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block *b = header(ptr);
    if (b->magic == MAGIC_FREE)
        panic("kfree: double free of %p", ptr);
    if (b->magic != MAGIC_USED)
        panic("kfree: heap corruption at %p (magic %#lx)", ptr, b->magic);

    b->magic = MAGIC_FREE;
    merge_next(b);
    if (b->prev && b->prev->magic == MAGIC_FREE)
        merge_next(b->prev);
    spin_unlock_irqrestore(&heap_lock, flags);
}

void *krealloc(void *ptr, size_t size)
{
    if (!ptr)
        return kmalloc(size);
    if (size == 0) {
        kfree(ptr);
        return NULL;
    }
    struct block *b = header(ptr);
    if (b->magic != MAGIC_USED)
        panic("krealloc: invalid pointer %p", ptr);
    if (b->size >= size)
        return ptr;

    void *n = kmalloc(size);
    if (!n)
        return NULL;
    memcpy(n, ptr, b->size);
    kfree(ptr);
    return n;
}

void heap_get_stats(struct heap_stats *out)
{
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    memset(out, 0, sizeof(*out));
    out->mapped_bytes = heap_end - VMM_HEAP_BASE;
    for (struct block *b = head; b; b = b->next) {
        out->block_count++;
        if (b->magic == MAGIC_FREE) {
            out->free_bytes += b->size;
            out->free_block_count++;
        } else {
            out->used_bytes += b->size;
        }
    }
    spin_unlock_irqrestore(&heap_lock, flags);
}
