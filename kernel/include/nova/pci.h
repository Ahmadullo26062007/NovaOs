/* NovaOS — PCI / PCI Express bus.
 *
 * Configuration space is accessed through ECAM (ACPI MCFG) when available,
 * otherwise through the legacy 0xCF8/0xCFC I/O ports (first 256 bytes).
 */
#ifndef NOVA_PCI_H
#define NOVA_PCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCI_MAX_DEVICES 128

enum pci_bar_type { PCI_BAR_NONE, PCI_BAR_MMIO, PCI_BAR_IO };

struct pci_bar {
    uint8_t  type;          /* enum pci_bar_type */
    bool     is64;
    bool     prefetchable;
    uint64_t base;          /* physical address or I/O port */
    uint64_t size;
};

struct pci_device {
    uint16_t segment;
    uint8_t  bus, dev, func;
    uint16_t vendor_id, device_id;
    uint8_t  class_code, subclass, prog_if, revision;
    uint8_t  header_type;   /* without the multi-function bit */
    uint8_t  irq_line, irq_pin;
    struct pci_bar bars[6];
};

void pci_init(void);
size_t pci_device_count(void);
struct pci_device *pci_device_at(size_t i);
/* n-th device matching class/subclass (prog_if 0xFF = any), or NULL. */
struct pci_device *pci_find_class(uint8_t cls, uint8_t sub, uint8_t prog_if,
                                  unsigned n);
const char *pci_class_name(uint8_t cls, uint8_t sub, uint8_t prog_if);
bool pci_uses_ecam(void);

uint32_t pci_read32(const struct pci_device *d, uint16_t off);
uint16_t pci_read16(const struct pci_device *d, uint16_t off);
uint8_t  pci_read8(const struct pci_device *d, uint16_t off);
void pci_write32(const struct pci_device *d, uint16_t off, uint32_t v);
void pci_write16(const struct pci_device *d, uint16_t off, uint16_t v);

/* Command register helpers */
void pci_enable_mmio(const struct pci_device *d);
void pci_enable_io(const struct pci_device *d);
void pci_enable_bus_master(const struct pci_device *d);

/* Finds a capability (e.g. 0x05 = MSI); returns its offset or 0. */
uint8_t pci_find_capability(const struct pci_device *d, uint8_t cap_id);
/* Programs MSI to deliver `vector` to the CPU with APIC id `dest` and
 * disables legacy INTx. Returns false if the device has no MSI. */
bool pci_enable_msi(const struct pci_device *d, uint8_t vector, uint8_t dest);

#endif
