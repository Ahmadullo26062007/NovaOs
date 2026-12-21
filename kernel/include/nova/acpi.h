/* NovaOS — ACPI table discovery and power management.
 *
 * Phase 3 step 1: tables are located and validated, the FADT is used for
 * power-off/reset and the MADT is parsed (CPUs, I/O APICs, interrupt source
 * overrides) for the upcoming I/O APIC and SMP work. There is no AML
 * interpreter: the \_S5 sleep type is extracted from the DSDT byte code
 * with a small pattern parser, which is how most hobby kernels do it.
 */
#ifndef NOVA_ACPI_H
#define NOVA_ACPI_H

#include <stdbool.h>
#include <stdint.h>


struct acpi_sdt_header {
    char     signature[4];
    uint32_t length;
    uint8_t  revision;
    uint8_t  checksum;
    char     oem_id[6];
    char     oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} __attribute__((packed));

#define ACPI_MAX_CPUS     64
#define ACPI_MAX_IOAPICS  8
#define ACPI_MAX_OVERRIDES 16

struct acpi_ioapic {
    uint8_t  id;
    uint32_t phys_addr;
    uint32_t gsi_base;
};

struct acpi_irq_override {
    uint8_t  source_irq;   /* ISA IRQ */
    uint32_t gsi;
    uint16_t flags;        /* MPS INTI polarity/trigger */
};

struct acpi_madt_info {
    uint32_t lapic_phys;
    uint32_t cpu_count;
    uint8_t  cpu_apic_ids[ACPI_MAX_CPUS];
    uint32_t ioapic_count;
    struct acpi_ioapic ioapics[ACPI_MAX_IOAPICS];
    uint32_t override_count;
    struct acpi_irq_override overrides[ACPI_MAX_OVERRIDES];
    bool     has_legacy_pics;
};

/* Returns false if no valid RSDP/RSDT was found (power management then
 * falls back to emulator-specific ports). */
bool acpi_init(void *rsdp);
bool acpi_available(void);
/* Finds the n-th table with the given 4-character signature, or NULL. */
const struct acpi_sdt_header *acpi_find_table(const char *sig, unsigned n);
const struct acpi_madt_info *acpi_madt(void);

/* Power off the machine (ACPI S5). Returns only on failure. */
void acpi_poweroff(void);
/* Reset the machine (FADT reset register). Returns only on failure. */
void acpi_reset(void);

#endif
