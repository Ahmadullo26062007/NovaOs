/* NovaOS — kernel heap (kmalloc/kfree). */
#ifndef NOVA_HEAP_H
#define NOVA_HEAP_H

#include <stddef.h>

void heap_init(void);

/* All returned pointers are 16-byte aligned. kmalloc(0) returns NULL. */
void *kmalloc(size_t size);
void *kcalloc(size_t count, size_t size);
void *krealloc(void *ptr, size_t size);
void kfree(void *ptr);

struct heap_stats {
    size_t mapped_bytes;   /* virtual memory currently backed by frames */
    size_t used_bytes;     /* payload bytes in allocated blocks */
    size_t free_bytes;     /* payload bytes in free blocks */
    size_t block_count;
    size_t free_block_count;
};
void heap_get_stats(struct heap_stats *out);

#endif
