/* NovaOS — memory for device DMA.
 *
 * Buffers are physically contiguous, page aligned, zeroed and reachable
 * through the HHDM. x86 DMA is cache coherent, so normal write-back memory
 * is fine.
 */
#ifndef NOVA_DMA_H
#define NOVA_DMA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct dma_buffer {
    void    *virt;
    uint64_t phys;
    size_t   size;     /* bytes, multiple of PAGE_SIZE */
};

/* below_4g: required by devices without 64-bit addressing. */
bool dma_alloc(struct dma_buffer *buf, size_t size, bool below_4g);
void dma_free(struct dma_buffer *buf);

#endif
