/* NovaOS — I/O APIC driver.
 *
 * ISA IRQs are routed using the MADT interrupt source overrides (e.g. on
 * QEMU/most PCs the PIT's IRQ0 is wired to GSI 2). ISA defaults are
 * edge-triggered, active-high; overrides can change both.
 */
#include <arch/x86_64/ioapic.h>
#include <nova/acpi.h>
#include <nova/kprintf.h>
#include <nova/vmm.h>

#define IOREGSEL 0x00
#define IOWIN    0x10

#define IOAPIC_REG_ID      0x00
#define IOAPIC_REG_VERSION 0x01
#define IOAPIC_REDIR(n)    (0x10 + 2 * (n))

#define RED_MASKED      (1u << 16)
#define RED_LEVEL       (1u << 15)
#define RED_ACTIVE_LOW  (1u << 13)

struct ioapic {
    volatile uint32_t *regs;
    uint32_t gsi_base;
    uint32_t count;      /* number of redirection entries */
};

static struct ioapic ioapics[ACPI_MAX_IOAPICS];
static unsigned ioapic_count;
static uint32_t isa_gsi[16];

static uint32_t io_read(struct ioapic *io, uint32_t reg)
{
    io->regs[IOREGSEL / 4] = reg;
    return io->regs[IOWIN / 4];
}

static void io_write(struct ioapic *io, uint32_t reg, uint32_t v)
{
    io->regs[IOREGSEL / 4] = reg;
    io->regs[IOWIN / 4] = v;
}

static struct ioapic *for_gsi(uint32_t gsi, uint32_t *pin)
{
    for (unsigned i = 0; i < ioapic_count; i++) {
        struct ioapic *io = &ioapics[i];
        if (gsi >= io->gsi_base && gsi < io->gsi_base + io->count) {
            *pin = gsi - io->gsi_base;
            return io;
        }
    }
    return NULL;
}

bool ioapic_init(void)
{
    const struct acpi_madt_info *m = acpi_madt();
    if (!acpi_available() || m->ioapic_count == 0)
        return false;

    for (uint32_t i = 0; i < m->ioapic_count && i < ACPI_MAX_IOAPICS; i++) {
        struct ioapic *io = &ioapics[ioapic_count++];
        io->regs = vmm_map_mmio(m->ioapics[i].phys_addr, 4096);
        io->gsi_base = m->ioapics[i].gsi_base;
        io->count = ((io_read(io, IOAPIC_REG_VERSION) >> 16) & 0xFF) + 1;
        for (uint32_t pin = 0; pin < io->count; pin++) {
            io_write(io, IOAPIC_REDIR(pin) + 1, 0);
            io_write(io, IOAPIC_REDIR(pin), RED_MASKED);
        }
        klog("ioapic", "id %u at %#x: GSI %u-%u, all masked",
             m->ioapics[i].id, m->ioapics[i].phys_addr, io->gsi_base,
             io->gsi_base + io->count - 1);
    }
    for (unsigned irq = 0; irq < 16; irq++)
        isa_gsi[irq] = irq;
    return ioapic_count > 0;
}

void ioapic_route_isa_irq(unsigned irq, uint8_t vector, uint8_t dest)
{
    const struct acpi_madt_info *m = acpi_madt();
    uint32_t gsi = irq;
    uint16_t flags = 0;
    for (uint32_t i = 0; i < m->override_count; i++) {
        if (m->overrides[i].source_irq == irq) {
            gsi = m->overrides[i].gsi;
            flags = m->overrides[i].flags;
        }
    }
    isa_gsi[irq] = gsi;

    uint32_t pin;
    struct ioapic *io = for_gsi(gsi, &pin);
    if (!io) {
        klog("ioapic", "ISA IRQ %u -> GSI %u: no I/O APIC handles it", irq, gsi);
        return;
    }

    uint32_t low = vector | RED_MASKED;          /* fixed, physical dest */
    if ((flags & 0x3) == 0x3)
        low |= RED_ACTIVE_LOW;                   /* ISA default: high */
    if (((flags >> 2) & 0x3) == 0x3)
        low |= RED_LEVEL;                        /* ISA default: edge */

    io_write(io, IOAPIC_REDIR(pin) + 1, (uint32_t)dest << 24);
    io_write(io, IOAPIC_REDIR(pin), low);
    klog("ioapic", "ISA IRQ %u -> GSI %u (pin %u) -> vector %#x, %s, %s",
         irq, gsi, pin, vector, (low & RED_LEVEL) ? "level" : "edge",
         (low & RED_ACTIVE_LOW) ? "active-low" : "active-high");
}

void ioapic_set_isa_masked(unsigned irq, bool masked)
{
    uint32_t pin;
    struct ioapic *io = for_gsi(isa_gsi[irq], &pin);
    if (!io)
        return;
    uint32_t low = io_read(io, IOAPIC_REDIR(pin));
    low = masked ? (low | RED_MASKED) : (low & ~RED_MASKED);
    io_write(io, IOAPIC_REDIR(pin), low);
}

uint32_t ioapic_isa_gsi(unsigned irq)
{
    return irq < 16 ? isa_gsi[irq] : irq;
}
