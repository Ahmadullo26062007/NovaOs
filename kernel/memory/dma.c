/* NovaOS — DMA buffer allocation on top of the PMM. */
#include <nova/dma.h>
#include <nova/kprintf.h>
#include <nova/pmm.h>
#include <nova/string.h>

bool dma_alloc(struct dma_buffer *buf, size_t size, bool below_4g)
{
    size_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    uint64_t phys = pmm_alloc_pages(pages);
    if (!phys)
        return false;
    if (below_4g && phys + pages * PAGE_SIZE > (1ull << 32)) {
        /* The PMM has no zone support yet; report instead of corrupting. */
        klog("dma", "allocation at %#lx is above 4 GiB", phys);
        pmm_free_pages(phys, pages);
        return false;
    }
    buf->phys = phys;
    buf->virt = phys_to_virt(phys);
    buf->size = pages * PAGE_SIZE;
    memset(buf->virt, 0, buf->size);
    return true;
}

void dma_free(struct dma_buffer *buf)
{
    if (buf->phys)
        pmm_free_pages(buf->phys, buf->size / PAGE_SIZE);
    buf->phys = 0;
    buf->virt = NULL;
    buf->size = 0;
}
