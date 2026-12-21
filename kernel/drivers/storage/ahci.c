/* NovaOS — AHCI 1.x driver (SATA disks).
 *
 * One command slot per port, synchronous commands with polling and
 * timeouts. Data moves through a per-port 64 KiB DMA bounce buffer, so
 * callers can pass any kernel buffer. ATAPI devices (CD/DVD) are detected
 * and reported but not driven yet.
 *
 * Safety: writes are only enabled for disks whose model says "QEMU", or
 * when the kernel command line contains "disk-write=yes".
 */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <nova/ahci.h>
#include <nova/blockdev.h>
#include <nova/cmdline.h>
#include <nova/dma.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/pci.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/vmm.h>

/* ---- HBA registers ---- */
#define HBA_CAP    0x00
#define HBA_GHC    0x04
#define HBA_IS     0x08
#define HBA_PI     0x0C
#define HBA_VS     0x10
#define HBA_CAP2   0x24
#define HBA_BOHC   0x28

#define CAP_S64A   (1u << 31)
#define CAP_SSS    (1u << 27)
#define GHC_AE     (1u << 31)
#define GHC_IE     (1u << 1)
#define GHC_HR     (1u << 0)
#define CAP2_BOH   (1u << 0)
#define BOHC_BOS   (1u << 0)
#define BOHC_OOS   (1u << 1)
#define BOHC_BB    (1u << 4)

/* ---- port registers (offset from port base) ---- */
#define PX_CLB   0x00
#define PX_CLBU  0x04
#define PX_FB    0x08
#define PX_FBU   0x0C
#define PX_IS    0x10
#define PX_IE    0x14
#define PX_CMD   0x18
#define PX_TFD   0x20
#define PX_SIG   0x24
#define PX_SSTS  0x28
#define PX_SERR  0x30
#define PX_CI    0x38

#define CMD_ST   (1u << 0)
#define CMD_SUD  (1u << 1)
#define CMD_FRE  (1u << 4)
#define CMD_FR   (1u << 14)
#define CMD_CR   (1u << 15)

#define TFD_ERR  (1u << 0)
#define TFD_DRQ  (1u << 3)
#define TFD_BSY  (1u << 7)

#define IS_TFES  (1u << 30)

#define SIG_ATA    0x00000101u
#define SIG_ATAPI  0xEB140101u

/* ---- ATA commands ---- */
#define ATA_IDENTIFY       0xEC
#define ATA_READ_DMA_EXT   0x25
#define ATA_WRITE_DMA_EXT  0x35
#define ATA_FLUSH_EXT      0xEA

#define FIS_TYPE_H2D 0x27

#define BOUNCE_SIZE  (64 * 1024)

struct cmd_header {
    uint16_t flags;        /* CFL[4:0], A, W, P, R, B, C, PMP */
    uint16_t prdtl;
    uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t reserved[4];
} __attribute__((packed));

struct prdt_entry {
    uint32_t dba;
    uint32_t dbau;
    uint32_t reserved;
    uint32_t dbc;          /* byte count - 1, bit 31 = interrupt */
} __attribute__((packed));

struct cmd_table {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t reserved[48];
    struct prdt_entry prdt[1];
} __attribute__((packed));

struct ahci_port {
    struct block_device blk;
    volatile uint8_t *regs;
    unsigned index;
    bool s64a;
    struct dma_buffer mem;      /* command list (1 KiB) + FIS area (256 B) */
    struct dma_buffer table;    /* command table for slot 0 */
    struct dma_buffer bounce;
};

static inline uint32_t rd(volatile uint8_t *base, uint32_t off)
{
    return *(volatile uint32_t *)(base + off);
}

static inline void wr(volatile uint8_t *base, uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)(base + off) = v;
}

/* Waits until (reg & mask) == value, up to `ms` milliseconds. */
static bool wait_reg(volatile uint8_t *base, uint32_t off, uint32_t mask,
                     uint32_t value, uint64_t ms)
{
    uint64_t until = timer_uptime_ms() + ms;
    for (;;) {
        if ((rd(base, off) & mask) == value)
            return true;
        if (timer_uptime_ms() > until)
            return false;
        cpu_pause();
    }
}

static bool port_stop(volatile uint8_t *p)
{
    wr(p, PX_CMD, rd(p, PX_CMD) & ~CMD_ST);
    if (!wait_reg(p, PX_CMD, CMD_CR, 0, 500))
        return false;
    wr(p, PX_CMD, rd(p, PX_CMD) & ~CMD_FRE);
    return wait_reg(p, PX_CMD, CMD_FR, 0, 500);
}

/* Builds and issues one command in slot 0, then polls for completion. */
static int port_command(struct ahci_port *port, uint8_t command, uint64_t lba,
                        uint16_t count, uint32_t bytes, bool write)
{
    volatile uint8_t *p = port->regs;

    if (!wait_reg(p, PX_TFD, TFD_BSY | TFD_DRQ, 0, 1000)) {
        klog("ahci", "port %u: device busy (TFD %#x)", port->index, rd(p, PX_TFD));
        return -1;
    }

    struct cmd_header *hdr = port->mem.virt;
    memset(hdr, 0, sizeof(*hdr));
    hdr->flags = (uint16_t)(5 | (write ? (1u << 6) : 0));   /* CFL = 5 dwords */
    hdr->prdtl = bytes ? 1 : 0;
    hdr->ctba = (uint32_t)port->table.phys;
    hdr->ctbau = (uint32_t)(port->table.phys >> 32);

    struct cmd_table *t = port->table.virt;
    memset(t, 0, sizeof(*t));
    if (bytes) {
        t->prdt[0].dba = (uint32_t)port->bounce.phys;
        t->prdt[0].dbau = (uint32_t)(port->bounce.phys >> 32);
        t->prdt[0].dbc = bytes - 1;
    }

    uint8_t *fis = t->cfis;
    fis[0] = FIS_TYPE_H2D;
    fis[1] = 1u << 7;                 /* C: this is a command */
    fis[2] = command;
    fis[4] = (uint8_t)lba;
    fis[5] = (uint8_t)(lba >> 8);
    fis[6] = (uint8_t)(lba >> 16);
    fis[7] = 1u << 6;                 /* LBA mode */
    fis[8] = (uint8_t)(lba >> 24);
    fis[9] = (uint8_t)(lba >> 32);
    fis[10] = (uint8_t)(lba >> 40);
    fis[12] = (uint8_t)count;
    fis[13] = (uint8_t)(count >> 8);

    wr(p, PX_IS, 0xFFFFFFFFu);        /* clear stale status */
    __asm__ volatile("" ::: "memory");
    wr(p, PX_CI, 1);

    uint64_t until = timer_uptime_ms() + 5000;
    for (;;) {
        if (rd(p, PX_IS) & IS_TFES) {
            klog("ahci", "port %u: task file error, cmd %#x lba %lu (TFD %#x)",
                 port->index, command, lba, rd(p, PX_TFD));
            return -2;
        }
        if (!(rd(p, PX_CI) & 1))
            break;
        if (timer_uptime_ms() > until) {
            klog("ahci", "port %u: command %#x timed out", port->index, command);
            return -3;
        }
        cpu_pause();
    }
    if (rd(p, PX_TFD) & TFD_ERR) {
        klog("ahci", "port %u: device error after cmd %#x (TFD %#x)",
             port->index, command, rd(p, PX_TFD));
        return -2;
    }
    return 0;
}

static int ahci_read(struct block_device *dev, uint64_t lba, uint32_t count,
                     void *buf)
{
    struct ahci_port *port = dev->priv;
    uint32_t per_cmd = BOUNCE_SIZE / dev->sector_size;
    uint8_t *out = buf;
    while (count) {
        uint32_t n = count < per_cmd ? count : per_cmd;
        uint32_t bytes = n * dev->sector_size;
        int r = port_command(port, ATA_READ_DMA_EXT, lba, (uint16_t)n, bytes, false);
        if (r)
            return r;
        memcpy(out, port->bounce.virt, bytes);
        out += bytes;
        lba += n;
        count -= n;
    }
    return 0;
}

static int ahci_write(struct block_device *dev, uint64_t lba, uint32_t count,
                      const void *buf)
{
    struct ahci_port *port = dev->priv;
    uint32_t per_cmd = BOUNCE_SIZE / dev->sector_size;
    const uint8_t *in = buf;
    while (count) {
        uint32_t n = count < per_cmd ? count : per_cmd;
        uint32_t bytes = n * dev->sector_size;
        memcpy(port->bounce.virt, in, bytes);
        int r = port_command(port, ATA_WRITE_DMA_EXT, lba, (uint16_t)n, bytes, true);
        if (r)
            return r;
        in += bytes;
        lba += n;
        count -= n;
    }
    return port_command(port, ATA_FLUSH_EXT, 0, 0, 0, false);
}

static const struct block_ops ahci_ops = { .read = ahci_read, .write = ahci_write };

/* ATA strings are big-endian 16-bit words, padded with spaces. */
static void ata_string(char *out, const uint16_t *words, int nwords)
{
    for (int i = 0; i < nwords; i++) {
        out[2 * i] = (char)(words[i] >> 8);
        out[2 * i + 1] = (char)words[i];
    }
    int len = nwords * 2;
    out[len] = '\0';
    while (len > 0 && out[len - 1] == ' ')
        out[--len] = '\0';
}

static bool port_setup(struct ahci_port *port)
{
    volatile uint8_t *p = port->regs;
    if (!port_stop(p)) {
        klog("ahci", "port %u: cannot stop command engine", port->index);
        return false;
    }
    if (!dma_alloc(&port->mem, 4096, !port->s64a) ||
        !dma_alloc(&port->table, 4096, !port->s64a) ||
        !dma_alloc(&port->bounce, BOUNCE_SIZE, !port->s64a)) {
        klog("ahci", "port %u: out of DMA memory", port->index);
        return false;
    }
    uint64_t clb = port->mem.phys, fb = port->mem.phys + 1024;
    wr(p, PX_CLB, (uint32_t)clb);
    wr(p, PX_CLBU, (uint32_t)(clb >> 32));
    wr(p, PX_FB, (uint32_t)fb);
    wr(p, PX_FBU, (uint32_t)(fb >> 32));
    wr(p, PX_SERR, 0xFFFFFFFFu);
    wr(p, PX_IS, 0xFFFFFFFFu);
    wr(p, PX_IE, 0);                    /* polling for now */

    wr(p, PX_CMD, rd(p, PX_CMD) | CMD_FRE);
    wr(p, PX_CMD, rd(p, PX_CMD) | CMD_ST);
    return true;
}

static void port_release(struct ahci_port *port)
{
    port_stop(port->regs);
    dma_free(&port->bounce);
    dma_free(&port->table);
    dma_free(&port->mem);
    kfree(port);
}

static void hba_take_ownership(volatile uint8_t *hba)
{
    if (!(rd(hba, HBA_CAP2) & CAP2_BOH))
        return;
    wr(hba, HBA_BOHC, rd(hba, HBA_BOHC) | BOHC_OOS);
    wait_reg(hba, HBA_BOHC, BOHC_BOS, 0, 25);
    if (rd(hba, HBA_BOHC) & BOHC_BB)
        wait_reg(hba, HBA_BOHC, BOHC_BB, 0, 2000);
    klog("ahci", "BIOS/OS handoff done");
}

static unsigned disk_counter;

static int init_controller(struct pci_device *pci)
{
    struct pci_bar *abar = &pci->bars[5];
    if (abar->type != PCI_BAR_MMIO) {
        klog("ahci", "%02x:%02x.%u: BAR5 (ABAR) missing", pci->bus, pci->dev, pci->func);
        return 0;
    }
    pci_enable_mmio(pci);
    pci_enable_bus_master(pci);
    volatile uint8_t *hba = vmm_map_mmio(abar->base, abar->size);

    hba_take_ownership(hba);

    /* Reset the HBA for a clean state (firmware may have used it to boot). */
    wr(hba, HBA_GHC, rd(hba, HBA_GHC) | GHC_AE);
    wr(hba, HBA_GHC, rd(hba, HBA_GHC) | GHC_HR);
    if (!wait_reg(hba, HBA_GHC, GHC_HR, 0, 1000)) {
        klog("ahci", "HBA reset timed out");
        return 0;
    }
    wr(hba, HBA_GHC, (rd(hba, HBA_GHC) | GHC_AE) & ~GHC_IE);

    uint32_t cap = rd(hba, HBA_CAP), pi = rd(hba, HBA_PI), vs = rd(hba, HBA_VS);
    klog("ahci", "%02x:%02x.%u: AHCI %u.%u, %u ports (PI %#x), 64-bit DMA: %s",
         pci->bus, pci->dev, pci->func, vs >> 16, (vs >> 8) & 0xFF,
         (cap & 0x1F) + 1, pi, (cap & CAP_S64A) ? "yes" : "no");

    int found = 0;
    for (unsigned i = 0; i < 32; i++) {
        if (!(pi & (1u << i)))
            continue;
        volatile uint8_t *p = hba + 0x100 + i * 0x80;
        if (cap & CAP_SSS)
            wr(p, PX_CMD, rd(p, PX_CMD) | CMD_SUD);   /* spin up */

        /* After the reset the link needs a moment to come up. */
        wait_reg(p, PX_SSTS, 0xF, 3, 200);
        uint32_t ssts = rd(p, PX_SSTS);
        if ((ssts & 0xF) != 3 || ((ssts >> 8) & 0xF) != 1)
            continue;                         /* nothing attached / not active */

        struct ahci_port *port = kcalloc(1, sizeof(*port));
        if (!port)
            break;
        port->regs = p;
        port->index = i;
        port->s64a = cap & CAP_S64A;
        if (!port_setup(port)) {
            port_release(port);
            continue;
        }

        /* PxSIG is only valid after the device's first D2H register FIS,
         * which the HBA accepts once FIS receive (FRE) is enabled. */
        wait_reg(p, PX_TFD, TFD_BSY, 0, 1000);
        uint32_t sig = rd(p, PX_SIG);
        if (sig != SIG_ATA) {
            if (sig == SIG_ATAPI)
                klog("ahci", "port %u: ATAPI device (CD/DVD) — not supported yet", i);
            else
                klog("ahci", "port %u: unknown signature %#x", i, sig);
            port_release(port);
            continue;
        }

        if (port_command(port, ATA_IDENTIFY, 0, 0, 512, false) != 0) {
            klog("ahci", "port %u: IDENTIFY failed", i);
            port_release(port);
            continue;
        }
        const uint16_t *id = port->bounce.virt;
        struct block_device *b = &port->blk;
        ata_string(b->model, id + 27, 20);
        if (!(id[83] & (1u << 10))) {
            klog("ahci", "port %u: '%s' has no LBA48 support — skipped", i, b->model);
            port_release(port);
            continue;
        }
        b->sector_count = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                          ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
        b->sector_size = 512;
        if ((id[106] & 0xC000) == 0x4000 && (id[106] & (1u << 12)))
            b->sector_size = 2u * ((uint32_t)id[117] | ((uint32_t)id[118] << 16));
        if (b->sector_size < 512 || b->sector_size > BOUNCE_SIZE) {
            klog("ahci", "port %u: unsupported sector size %u", i, b->sector_size);
            port_release(port);
            continue;
        }
        snprintf(b->name, sizeof(b->name), "sata%u", disk_counter++);
        b->ops = &ahci_ops;
        b->priv = port;
        b->writable = !memcmp(b->model, "QEMU", 4) || cmdline_has("disk-write", "yes");
        klog("ahci", "port %u: SATA disk '%s'", i, b->model);
        if (blockdev_register(b))
            found++;
    }
    return found;
}

int ahci_init(void)
{
    int disks = 0;
    struct pci_device *pci;
    for (unsigned n = 0; (pci = pci_find_class(0x01, 0x06, 0x01, n)); n++)
        disks += init_controller(pci);
    if (!disks)
        klog("ahci", "no SATA disks");
    return disks;
}
