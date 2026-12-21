/* NovaOS — block device layer (disks, partitions later). */
#ifndef NOVA_BLOCKDEV_H
#define NOVA_BLOCKDEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLOCKDEV_MAX 16

struct block_device;

struct block_ops {
    /* `buf` is any kernel virtual buffer of count * sector_size bytes.
     * Return 0 on success, negative on error. */
    int (*read)(struct block_device *dev, uint64_t lba, uint32_t count, void *buf);
    int (*write)(struct block_device *dev, uint64_t lba, uint32_t count, const void *buf);
};

struct block_device {
    char     name[16];         /* "sata0", ... */
    char     model[41];
    uint32_t sector_size;
    uint64_t sector_count;
    bool     writable;         /* false = writes refused (safety policy) */
    const struct block_ops *ops;
    void    *priv;
    uint64_t lba_offset;        /* partitions: start on the parent device */
    struct block_device *parent; /* partitions: the whole disk */
    void    *lock;              /* per-disk mutex (shared by its partitions) */
};

bool blockdev_register(struct block_device *dev);
size_t blockdev_count(void);
struct block_device *blockdev_get(size_t i);
struct block_device *blockdev_find(const char *name);

int blockdev_read(struct block_device *dev, uint64_t lba, uint32_t count, void *buf);
int blockdev_write(struct block_device *dev, uint64_t lba, uint32_t count, const void *buf);

/* Scans the MBR/GPT of a whole disk and registers "<disk>p<N>" devices.
 * Returns the number of partitions found. */
int partition_scan(struct block_device *disk);

#endif
