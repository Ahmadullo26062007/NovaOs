/* NovaOS — MBR and GPT partition tables. */
#include <nova/blockdev.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/string.h>

struct mbr_part {
    uint8_t  status, chs_first[3], type, chs_last[3];
    uint32_t lba, sectors;
} __attribute__((packed));

struct gpt_header {
    char     sig[8];
    uint32_t revision, header_size, crc, reserved;
    uint64_t my_lba, alt_lba, first_usable, last_usable;
    uint8_t  disk_guid[16];
    uint64_t entries_lba;
    uint32_t entry_count, entry_size, entries_crc;
} __attribute__((packed));

struct gpt_entry {
    uint8_t  type_guid[16], part_guid[16];
    uint64_t first_lba, last_lba, attrs;
    uint16_t name[36];
} __attribute__((packed));

static const struct block_ops part_ops;   /* never called: blockdev forwards */

static bool add_partition(struct block_device *disk, unsigned index, uint64_t first,
                          uint64_t count, const char *kind)
{
    if (!count || first >= disk->sector_count || count > disk->sector_count - first)
        return false;
    struct block_device *p = kcalloc(1, sizeof(*p));
    if (!p)
        return false;
    snprintf(p->name, sizeof(p->name), "%sp%u", disk->name, index);
    snprintf(p->model, sizeof(p->model), "%s partition", kind);
    p->sector_size = disk->sector_size;
    p->sector_count = count;
    p->writable = disk->writable;
    p->ops = &part_ops;
    p->parent = disk;
    p->lba_offset = first;
    return blockdev_register(p);
}

int partition_scan(struct block_device *disk)
{
    if (disk->parent || disk->sector_size != 512)
        return 0;
    uint8_t *s = kmalloc(512 * 2);
    if (!s)
        return 0;
    int found = 0;
    if (blockdev_read(disk, 0, 1, s) != 0 || s[510] != 0x55 || s[511] != 0xAA)
        goto out;

    struct mbr_part *mp = (struct mbr_part *)(s + 446);
    bool gpt = false;
    for (int i = 0; i < 4; i++)
        if (mp[i].type == 0xEE)
            gpt = true;

    if (!gpt) {
        for (int i = 0; i < 4; i++)
            if (mp[i].type && add_partition(disk, (unsigned)i + 1, mp[i].lba,
                                            mp[i].sectors, "MBR"))
                found++;
        goto out;
    }

    /* GPT: header at LBA 1, entries usually at LBA 2. */
    if (blockdev_read(disk, 1, 1, s) != 0)
        goto out;
    struct gpt_header h;
    memcpy(&h, s, sizeof(h));
    if (memcmp(h.sig, "EFI PART", 8) || h.entry_size < sizeof(struct gpt_entry) ||
        h.entry_size > 512 || h.entry_count > 256)
        goto out;
    unsigned per_sector = 512 / h.entry_size;
    for (uint32_t i = 0; i < h.entry_count; i++) {
        if (i % per_sector == 0 &&
            blockdev_read(disk, h.entries_lba + i / per_sector, 1, s) != 0)
            break;
        struct gpt_entry e;
        memcpy(&e, s + (i % per_sector) * h.entry_size, sizeof(e));
        static const uint8_t zero[16];
        if (!memcmp(e.type_guid, zero, 16) || e.last_lba < e.first_lba)
            continue;
        if (add_partition(disk, i + 1, e.first_lba, e.last_lba - e.first_lba + 1, "GPT"))
            found++;
    }
out:
    kfree(s);
    if (found)
        klog("part", "%s: %d partition(s)", disk->name, found);
    return found;
}
