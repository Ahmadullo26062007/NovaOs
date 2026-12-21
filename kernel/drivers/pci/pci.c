/* NovaOS — PCI bus enumeration and configuration space access. */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/acpi.h>
#include <nova/kprintf.h>
#include <nova/pci.h>
#include <nova/string.h>
#include <nova/vmm.h>

/* Config space offsets */
#define PCI_VENDOR      0x00
#define PCI_DEVICE      0x02
#define PCI_COMMAND     0x04
#define PCI_STATUS      0x06
#define PCI_REVISION    0x08
#define PCI_PROG_IF     0x09
#define PCI_SUBCLASS    0x0A
#define PCI_CLASS       0x0B
#define PCI_HEADER_TYPE 0x0E
#define PCI_BAR0        0x10
#define PCI_SECONDARY_BUS 0x19
#define PCI_CAP_PTR     0x34
#define PCI_IRQ_LINE    0x3C
#define PCI_IRQ_PIN     0x3D

#define CMD_IO          (1u << 0)
#define CMD_MEMORY      (1u << 1)
#define CMD_BUS_MASTER  (1u << 2)
#define CMD_INTX_DISABLE (1u << 10)
#define STATUS_CAP_LIST (1u << 4)

/* ECAM (single segment group supported for now) */
static uint64_t ecam_phys;
static uint8_t ecam_start, ecam_end;
static uint8_t *ecam_bus_virt[256];     /* lazily mapped, 1 MiB per bus */

static struct pci_device devices[PCI_MAX_DEVICES];
static size_t device_count;

/* ------------------------------------------------------ raw access */

static volatile void *ecam_addr(uint8_t bus, uint8_t dev, uint8_t func,
                                uint16_t off)
{
    if (!ecam_phys || bus < ecam_start || bus > ecam_end)
        return NULL;
    if (!ecam_bus_virt[bus])
        ecam_bus_virt[bus] = vmm_map_mmio(
            ecam_phys + ((uint64_t)(bus - ecam_start) << 20), 1u << 20);
    return ecam_bus_virt[bus] + ((uint32_t)dev << 15) + ((uint32_t)func << 12) + off;
}

static uint32_t legacy_addr(uint8_t bus, uint8_t dev, uint8_t func, uint16_t off)
{
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
           ((uint32_t)func << 8) | (off & 0xFC);
}

static uint32_t cfg_read32(uint8_t bus, uint8_t dev, uint8_t func, uint16_t off)
{
    volatile void *p = ecam_addr(bus, dev, func, off & ~3u);
    if (p)
        return *(volatile uint32_t *)p;
    if (off >= 256)
        return 0xFFFFFFFFu;
    uint64_t f = irq_save();
    outl(0xCF8, legacy_addr(bus, dev, func, off));
    uint32_t v = inl(0xCFC);
    irq_restore(f);
    return v;
}

static void cfg_write32(uint8_t bus, uint8_t dev, uint8_t func, uint16_t off,
                        uint32_t v)
{
    volatile void *p = ecam_addr(bus, dev, func, off & ~3u);
    if (p) {
        *(volatile uint32_t *)p = v;
        return;
    }
    if (off >= 256)
        return;
    uint64_t f = irq_save();
    outl(0xCF8, legacy_addr(bus, dev, func, off));
    outl(0xCFC, v);
    irq_restore(f);
}

uint32_t pci_read32(const struct pci_device *d, uint16_t off)
{
    return cfg_read32(d->bus, d->dev, d->func, off);
}

uint16_t pci_read16(const struct pci_device *d, uint16_t off)
{
    return (uint16_t)(pci_read32(d, off & ~3u) >> ((off & 2) * 8));
}

uint8_t pci_read8(const struct pci_device *d, uint16_t off)
{
    return (uint8_t)(pci_read32(d, off & ~3u) >> ((off & 3) * 8));
}

void pci_write32(const struct pci_device *d, uint16_t off, uint32_t v)
{
    cfg_write32(d->bus, d->dev, d->func, off, v);
}

void pci_write16(const struct pci_device *d, uint16_t off, uint16_t v)
{
    uint32_t old = pci_read32(d, off & ~3u);
    unsigned shift = (off & 2) * 8;
    old = (old & ~(0xFFFFu << shift)) | ((uint32_t)v << shift);
    pci_write32(d, off & ~3u, old);
}

static void set_command_bits(const struct pci_device *d, uint16_t bits)
{
    pci_write16(d, PCI_COMMAND, pci_read16(d, PCI_COMMAND) | bits);
}

void pci_enable_mmio(const struct pci_device *d) { set_command_bits(d, CMD_MEMORY); }
void pci_enable_io(const struct pci_device *d) { set_command_bits(d, CMD_IO); }
void pci_enable_bus_master(const struct pci_device *d) { set_command_bits(d, CMD_BUS_MASTER); }

/* ------------------------------------------------------ capabilities */

uint8_t pci_find_capability(const struct pci_device *d, uint8_t cap_id)
{
    if (!(pci_read16(d, PCI_STATUS) & STATUS_CAP_LIST))
        return 0;
    uint8_t ptr = pci_read8(d, PCI_CAP_PTR) & 0xFC;
    for (int guard = 0; ptr && guard < 48; guard++) {
        if (pci_read8(d, ptr) == cap_id)
            return ptr;
        ptr = pci_read8(d, ptr + 1) & 0xFC;
    }
    return 0;
}

bool pci_enable_msi(const struct pci_device *d, uint8_t vector, uint8_t dest)
{
    uint8_t cap = pci_find_capability(d, 0x05);
    if (!cap)
        return false;
    uint16_t ctrl = pci_read16(d, cap + 2);
    bool is64 = ctrl & (1u << 7);

    pci_write32(d, cap + 4, 0xFEE00000u | ((uint32_t)dest << 12));
    if (is64) {
        pci_write32(d, cap + 8, 0);
        pci_write16(d, cap + 12, vector);    /* fixed, edge */
    } else {
        pci_write16(d, cap + 8, vector);
    }
    ctrl &= (uint16_t)~(7u << 4);            /* one vector (MME = 0) */
    ctrl |= 1u;                              /* MSI enable */
    pci_write16(d, cap + 2, ctrl);
    set_command_bits(d, CMD_INTX_DISABLE);
    klog("pci", "%02x:%02x.%u: MSI -> vector %#x, APIC %u", d->bus, d->dev,
         d->func, vector, dest);
    return true;
}

/* ------------------------------------------------------ enumeration */

static void probe_bars(struct pci_device *d)
{
    unsigned count = d->header_type == 0 ? 6 : d->header_type == 1 ? 2 : 0;
    uint16_t cmd = pci_read16(d, PCI_COMMAND);
    /* Disable decoding while the BARs hold all-ones. */
    pci_write16(d, PCI_COMMAND, cmd & (uint16_t)~(CMD_IO | CMD_MEMORY));

    for (unsigned i = 0; i < count; i++) {
        uint16_t off = PCI_BAR0 + i * 4;
        uint32_t orig = pci_read32(d, off);
        pci_write32(d, off, 0xFFFFFFFFu);
        uint32_t mask = pci_read32(d, off);
        pci_write32(d, off, orig);
        struct pci_bar *b = &d->bars[i];

        if (orig & 1) {                       /* I/O BAR */
            uint32_t m = mask & ~3u;
            if (!m)
                continue;
            b->type = PCI_BAR_IO;
            b->base = orig & ~3u;
            b->size = (uint32_t)(~m + 1) & 0xFFFF;
            continue;
        }

        b->prefetchable = orig & 8;
        b->is64 = ((orig >> 1) & 3) == 2;
        uint64_t base = orig & ~0xFull;
        uint64_t m = mask & ~0xFull;
        if (b->is64 && i + 1 < count) {
            uint32_t orig_hi = pci_read32(d, off + 4);
            pci_write32(d, off + 4, 0xFFFFFFFFu);
            uint32_t mask_hi = pci_read32(d, off + 4);
            pci_write32(d, off + 4, orig_hi);
            base |= (uint64_t)orig_hi << 32;
            m |= (uint64_t)mask_hi << 32;
        } else {
            m |= 0xFFFFFFFF00000000ull;
        }
        if (m && (m & 0xFFFFFFFFull)) {
            b->type = PCI_BAR_MMIO;
            b->base = base;
            b->size = ~m + 1;
        }
        if (b->is64)
            i++;                              /* upper half consumed */
    }
    pci_write16(d, PCI_COMMAND, cmd);
}

static void scan_bus(uint8_t bus, int depth);

static void scan_function(uint8_t bus, uint8_t dev, uint8_t func, int depth)
{
    uint32_t id = cfg_read32(bus, dev, func, PCI_VENDOR);
    if ((id & 0xFFFF) == 0xFFFF)
        return;
    if (device_count >= PCI_MAX_DEVICES) {
        klog("pci", "device table full, ignoring %02x:%02x.%u", bus, dev, func);
        return;
    }
    struct pci_device *d = &devices[device_count++];
    memset(d, 0, sizeof(*d));
    d->bus = bus;
    d->dev = dev;
    d->func = func;
    d->vendor_id = id & 0xFFFF;
    d->device_id = id >> 16;
    uint32_t cls = cfg_read32(bus, dev, func, PCI_REVISION);
    d->revision = cls & 0xFF;
    d->prog_if = (cls >> 8) & 0xFF;
    d->subclass = (cls >> 16) & 0xFF;
    d->class_code = cls >> 24;
    d->header_type = pci_read8(d, PCI_HEADER_TYPE) & 0x7F;
    d->irq_line = pci_read8(d, PCI_IRQ_LINE);
    d->irq_pin = pci_read8(d, PCI_IRQ_PIN);
    probe_bars(d);

    /* PCI-to-PCI bridge: walk the secondary bus. */
    if (d->class_code == 0x06 && d->subclass == 0x04 && d->header_type == 1) {
        uint8_t secondary = pci_read8(d, PCI_SECONDARY_BUS);
        if (secondary > bus && depth < 16)
            scan_bus(secondary, depth + 1);
    }
}

static void scan_bus(uint8_t bus, int depth)
{
    for (uint8_t dev = 0; dev < 32; dev++) {
        uint32_t id = cfg_read32(bus, dev, 0, PCI_VENDOR);
        if ((id & 0xFFFF) == 0xFFFF)
            continue;
        uint8_t ht = (uint8_t)(cfg_read32(bus, dev, 0, 0x0C) >> 16);
        unsigned funcs = (ht & 0x80) ? 8 : 1;
        for (uint8_t f = 0; f < funcs; f++)
            scan_function(bus, dev, f, depth);
    }
}

void pci_init(void)
{
    const struct acpi_sdt_header *mcfg = acpi_find_table("MCFG", 0);
    if (mcfg && mcfg->length >= 44 + 16) {
        const uint8_t *e = (const uint8_t *)mcfg + 44;
        uint16_t seg;
        memcpy(&ecam_phys, e, 8);
        memcpy(&seg, e + 8, 2);
        ecam_start = e[10];
        ecam_end = e[11];
        if (seg != 0)
            ecam_phys = 0;    /* only segment group 0 for now */
        klog("pci", "ECAM at %#lx, buses %u-%u (MCFG)", ecam_phys, ecam_start,
             ecam_end);
    } else {
        klog("pci", "no MCFG: using legacy 0xCF8/0xCFC config access");
    }

    /* A multi-function host bridge means several host controllers. */
    uint8_t ht = (uint8_t)(cfg_read32(0, 0, 0, 0x0C) >> 16);
    if (ht & 0x80) {
        for (uint8_t f = 0; f < 8; f++)
            if ((cfg_read32(0, 0, f, PCI_VENDOR) & 0xFFFF) != 0xFFFF)
                scan_bus(f, 0);
    } else {
        scan_bus(0, 0);
    }

    for (size_t i = 0; i < device_count; i++) {
        struct pci_device *d = &devices[i];
        klog("pci", "%02x:%02x.%u %04x:%04x class %02x:%02x:%02x %s", d->bus,
             d->dev, d->func, d->vendor_id, d->device_id, d->class_code,
             d->subclass, d->prog_if,
             pci_class_name(d->class_code, d->subclass, d->prog_if));
        for (int b = 0; b < 6; b++) {
            struct pci_bar *bar = &d->bars[b];
            if (bar->type != PCI_BAR_NONE)
                klog("pci", "    BAR%d %s %#lx size %#lx%s%s", b,
                     bar->type == PCI_BAR_IO ? "I/O " : "MMIO", bar->base,
                     bar->size, bar->is64 ? " 64-bit" : "",
                     bar->prefetchable ? " prefetch" : "");
        }
    }
    klog("pci", "%zu device(s) found", device_count);
}

bool pci_uses_ecam(void) { return ecam_phys != 0; }
size_t pci_device_count(void) { return device_count; }
struct pci_device *pci_device_at(size_t i) { return i < device_count ? &devices[i] : NULL; }

struct pci_device *pci_find_class(uint8_t cls, uint8_t sub, uint8_t prog_if,
                                  unsigned n)
{
    for (size_t i = 0; i < device_count; i++) {
        struct pci_device *d = &devices[i];
        if (d->class_code == cls && d->subclass == sub &&
            (prog_if == 0xFF || d->prog_if == prog_if) && n-- == 0)
            return d;
    }
    return NULL;
}

const char *pci_class_name(uint8_t cls, uint8_t sub, uint8_t prog_if)
{
    switch (cls) {
    case 0x01:
        switch (sub) {
        case 0x01: return "IDE controller";
        case 0x06: return prog_if == 0x01 ? "SATA controller (AHCI)" : "SATA controller";
        case 0x08: return prog_if == 0x02 ? "NVMe controller" : "NVM controller";
        default:   return "storage controller";
        }
    case 0x02: return sub == 0x00 ? "Ethernet controller" : "network controller";
    case 0x03: return sub == 0x00 ? "VGA compatible controller" : "display controller";
    case 0x04: return sub == 0x03 ? "audio device (HD Audio)" : "multimedia controller";
    case 0x05: return "memory controller";
    case 0x06:
        switch (sub) {
        case 0x00: return "host bridge";
        case 0x01: return "ISA bridge";
        case 0x04: return "PCI-to-PCI bridge";
        default:   return "bridge";
        }
    case 0x07: return "communication controller";
    case 0x08: return "system peripheral";
    case 0x09: return "input device controller";
    case 0x0C:
        if (sub == 0x03) {
            switch (prog_if) {
            case 0x00: return "USB controller (UHCI)";
            case 0x10: return "USB controller (OHCI)";
            case 0x20: return "USB controller (EHCI)";
            case 0x30: return "USB controller (xHCI)";
            default:   return "USB controller";
            }
        }
        return sub == 0x05 ? "SMBus controller" : "serial bus controller";
    case 0x0D: return "wireless controller";
    default:   return "unknown device";
    }
}
