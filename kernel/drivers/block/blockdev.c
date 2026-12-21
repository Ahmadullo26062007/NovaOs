/* NovaOS — block device registry with bounds and write-policy checks. */
#include <nova/blockdev.h>
#include <nova/kprintf.h>
#include <nova/heap.h>
#include <nova/mutex.h>
#include <nova/string.h>

static struct block_device *devs[BLOCKDEV_MAX];
static size_t count;

bool blockdev_register(struct block_device *dev)
{
    if (count >= BLOCKDEV_MAX)
        return false;
    if (!dev->lock)
        dev->lock = dev->parent ? dev->parent->lock : kcalloc(1, sizeof(mutex_t));
    devs[count++] = dev;
    uint64_t mib = dev->sector_count * dev->sector_size >> 20;
    klog("block", "%s: '%s', %lu sectors x %u B (%lu MiB), %s", dev->name,
         dev->model, dev->sector_count, dev->sector_size, mib,
         dev->writable ? "read-write" : "read-only");
    return true;
}

size_t blockdev_count(void) { return count; }
struct block_device *blockdev_get(size_t i) { return i < count ? devs[i] : NULL; }

struct block_device *blockdev_find(const char *name)
{
    for (size_t i = 0; i < count; i++)
        if (!strcmp(devs[i]->name, name))
            return devs[i];
    return NULL;
}

static bool in_range(struct block_device *dev, uint64_t lba, uint32_t n)
{
    return n > 0 && lba < dev->sector_count && n <= dev->sector_count - lba;
}

/* Partitions forward to the whole disk; one mutex per physical disk
 * serialises access to the controller port. */
static struct block_device *disk_of(struct block_device *dev, uint64_t *lba)
{
    *lba += dev->lba_offset;
    return dev->parent ? dev->parent : dev;
}

int blockdev_read(struct block_device *dev, uint64_t lba, uint32_t n, void *buf)
{
    if (!in_range(dev, lba, n))
        return -1;
    struct block_device *d = disk_of(dev, &lba);
    mutex_lock(dev->lock);
    int r = d->ops->read(d, lba, n, buf);
    mutex_unlock(dev->lock);
    return r;
}

int blockdev_write(struct block_device *dev, uint64_t lba, uint32_t n,
                   const void *buf)
{
    if (!in_range(dev, lba, n))
        return -1;
    uint64_t rel = lba;
    struct block_device *d = disk_of(dev, &lba);    /* partitions -> disk */
    if (!dev->writable || !d->writable || !d->ops->write) {
        klog("block", "%s: write to LBA %lu refused (read-only)", dev->name, rel);
        return -2;
    }
    mutex_lock(dev->lock);
    int r = d->ops->write(d, lba, n, buf);
    mutex_unlock(dev->lock);
    return r;
}
