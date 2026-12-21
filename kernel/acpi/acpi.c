/* NovaOS — ACPI tables: RSDP -> XSDT/RSDT -> FADT, MADT, DSDT (\_S5).
 *
 * With Limine base revision >= 4 every ACPI table is guaranteed to lie in
 * memory that the HHDM maps (our VMM recreates those mappings), so physical
 * table addresses are simply converted with phys_to_virt().
 */
#include <stddef.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/acpi.h>
#include <nova/kprintf.h>
#include <nova/pmm.h>
#include <nova/string.h>
#include <nova/vmm.h>

struct rsdp {
    char     signature[8];      /* "RSD PTR " */
    uint8_t  checksum;
    char     oem_id[6];
    uint8_t  revision;          /* 0 = ACPI 1.0, 2 = ACPI 2.0+ */
    uint32_t rsdt_address;
    /* ACPI 2.0+ */
    uint32_t length;
    uint64_t xsdt_address;
    uint8_t  ext_checksum;
    uint8_t  reserved[3];
} __attribute__((packed));

/* Generic Address Structure */
struct gas {
    uint8_t  space;             /* 0 = memory, 1 = system I/O */
    uint8_t  bit_width;
    uint8_t  bit_offset;
    uint8_t  access_size;
    uint64_t address;
} __attribute__((packed));

#define GAS_MEMORY 0
#define GAS_IO     1

/* FADT field offsets (ACPI 6.x, table 5.9) */
#define FADT_DSDT          40
#define FADT_SMI_CMD       48
#define FADT_ACPI_ENABLE   52
#define FADT_PM1A_CNT      64
#define FADT_PM1B_CNT      68
#define FADT_BOOT_ARCH     109
#define FADT_FLAGS         112
#define FADT_RESET_REG     116
#define FADT_RESET_VALUE   128
#define FADT_X_DSDT        140
#define FADT_X_PM1A_CNT    172
#define FADT_X_PM1B_CNT    184

#define FADT_F_RESET_REG_SUP (1u << 10)

#define PM1_SCI_EN  (1u << 0)
#define PM1_SLP_EN  (1u << 13)

static bool ok;
static const struct acpi_sdt_header *root;   /* XSDT or RSDT */
static bool root_is_xsdt;
static unsigned root_entries;

static struct {
    bool     present;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint16_t pm1a_cnt, pm1b_cnt;
    bool     s5_valid;
    uint8_t  slp_typ_a, slp_typ_b;
    bool     reset_supported;
    struct gas reset_reg;
    uint8_t  reset_value;
} fadt;

static struct acpi_madt_info madt;

/* ------------------------------------------------------------ helpers */

static bool checksum_ok(const void *p, size_t len)
{
    const uint8_t *b = p;
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++)
        sum += b[i];
    return sum == 0;
}

/* Reads `size` bytes at `off` from a table if the table is long enough. */
static bool field(const struct acpi_sdt_header *t, size_t off, void *out,
                  size_t size)
{
    if (off + size > t->length)
        return false;
    memcpy(out, (const uint8_t *)t + off, size);
    return true;
}

static const struct acpi_sdt_header *table_at(uint64_t phys)
{
    if (!phys)
        return NULL;
    const struct acpi_sdt_header *t = phys_to_virt(phys);
    if (t->length < sizeof(*t) || !checksum_ok(t, t->length))
        return NULL;
    return t;
}

static uint64_t root_entry(unsigned i)
{
    const uint8_t *base = (const uint8_t *)root + sizeof(*root);
    if (root_is_xsdt) {
        uint64_t v;
        memcpy(&v, base + i * 8, 8);
        return v;
    }
    uint32_t v;
    memcpy(&v, base + i * 4, 4);
    return v;
}

const struct acpi_sdt_header *acpi_find_table(const char *sig, unsigned n)
{
    if (!ok)
        return NULL;
    for (unsigned i = 0; i < root_entries; i++) {
        const struct acpi_sdt_header *t = phys_to_virt(root_entry(i));
        if (memcmp(t->signature, sig, 4) == 0 && n-- == 0)
            return checksum_ok(t, t->length) ? t : NULL;
    }
    return NULL;
}

bool acpi_available(void) { return ok; }
const struct acpi_madt_info *acpi_madt(void) { return &madt; }

/* --------------------------------------------------------- \_S5 parser */

/* Parses one AML integer (ZeroOp/OneOp/OnesOp/Byte/Word/DWordPrefix). */
static bool aml_int(const uint8_t **pp, const uint8_t *end, uint32_t *out)
{
    const uint8_t *p = *pp;
    if (p >= end)
        return false;
    switch (*p) {
    case 0x00: *out = 0; *pp = p + 1; return true;
    case 0x01: *out = 1; *pp = p + 1; return true;
    case 0xFF: *out = 0xFF; *pp = p + 1; return true;
    case 0x0A:
        if (p + 2 > end) return false;
        *out = p[1]; *pp = p + 2; return true;
    case 0x0B:
        if (p + 3 > end) return false;
        *out = p[1] | (p[2] << 8); *pp = p + 3; return true;
    case 0x0C:
        if (p + 5 > end) return false;
        *out = p[1] | (p[2] << 8) | (p[3] << 16) | ((uint32_t)p[4] << 24);
        *pp = p + 5; return true;
    default:
        return false;
    }
}

/* Looks for  Name(_S5_, Package() { SLP_TYPa, SLP_TYPb, ... })  in the DSDT. */
static void find_s5(const struct acpi_sdt_header *dsdt)
{
    const uint8_t *p = (const uint8_t *)dsdt + sizeof(*dsdt);
    const uint8_t *end = (const uint8_t *)dsdt + dsdt->length;

    for (; p + 4 < end; p++) {
        if (memcmp(p, "_S5_", 4) != 0)
            continue;
        /* Must be the NameString of a NameOp (0x08), optionally rooted '\'. */
        bool name_op = (p[-1] == 0x08) || (p[-1] == '\\' && p[-2] == 0x08);
        if (!name_op || p[4] != 0x12)       /* PackageOp */
            continue;

        const uint8_t *q = p + 5;
        unsigned pkg_len_bytes = (*q >> 6) & 3;
        q += 1 + pkg_len_bytes;             /* skip PkgLength */
        q += 1;                             /* skip NumElements */

        uint32_t a, b;
        if (aml_int(&q, end, &a) && aml_int(&q, end, &b)) {
            fadt.slp_typ_a = a & 7;
            fadt.slp_typ_b = b & 7;
            fadt.s5_valid = true;
            return;
        }
    }
}

/* -------------------------------------------------------------- FADT */

static uint16_t io_port_from(const struct acpi_sdt_header *t, size_t x_off,
                             size_t legacy_off)
{
    struct gas g;
    if (field(t, x_off, &g, sizeof(g)) && g.address && g.space == GAS_IO)
        return (uint16_t)g.address;
    uint32_t legacy = 0;
    field(t, legacy_off, &legacy, 4);
    return (uint16_t)legacy;
}

static void parse_fadt(void)
{
    const struct acpi_sdt_header *t = acpi_find_table("FACP", 0);
    if (!t) {
        klog("acpi", "no FADT: ACPI power management unavailable");
        return;
    }
    fadt.present = true;
    field(t, FADT_SMI_CMD, &fadt.smi_cmd, 4);
    field(t, FADT_ACPI_ENABLE, &fadt.acpi_enable, 1);
    fadt.pm1a_cnt = io_port_from(t, FADT_X_PM1A_CNT, FADT_PM1A_CNT);
    fadt.pm1b_cnt = io_port_from(t, FADT_X_PM1B_CNT, FADT_PM1B_CNT);

    uint32_t flags = 0;
    field(t, FADT_FLAGS, &flags, 4);
    if ((flags & FADT_F_RESET_REG_SUP) &&
        field(t, FADT_RESET_REG, &fadt.reset_reg, sizeof(fadt.reset_reg)) &&
        field(t, FADT_RESET_VALUE, &fadt.reset_value, 1) &&
        fadt.reset_reg.address)
        fadt.reset_supported = true;

    uint16_t boot_arch = 0;
    field(t, FADT_BOOT_ARCH, &boot_arch, 2);

    uint64_t dsdt_phys = 0;
    uint32_t dsdt32 = 0;
    if (!field(t, FADT_X_DSDT, &dsdt_phys, 8) || !dsdt_phys) {
        field(t, FADT_DSDT, &dsdt32, 4);
        dsdt_phys = dsdt32;
    }
    const struct acpi_sdt_header *dsdt = table_at(dsdt_phys);
    if (dsdt)
        find_s5(dsdt);

    klog("acpi", "FADT: PM1a_CNT=%#x PM1b_CNT=%#x SMI_CMD=%#x boot_arch=%#x",
         fadt.pm1a_cnt, fadt.pm1b_cnt, fadt.smi_cmd, boot_arch);
    klog("acpi", "DSDT at %#lx (%u bytes), \\_S5: %s (SLP_TYPa=%u SLP_TYPb=%u)",
         dsdt_phys, dsdt ? dsdt->length : 0,
         fadt.s5_valid ? "found" : "NOT found", fadt.slp_typ_a, fadt.slp_typ_b);
    if (fadt.reset_supported)
        klog("acpi", "reset register: space %u addr %#lx value %#x",
             fadt.reset_reg.space, fadt.reset_reg.address, fadt.reset_value);
}

/* -------------------------------------------------------------- MADT */

static void parse_madt(void)
{
    const struct acpi_sdt_header *t = acpi_find_table("APIC", 0);
    if (!t) {
        klog("acpi", "no MADT");
        return;
    }
    uint32_t flags = 0;
    field(t, 36, &madt.lapic_phys, 4);
    field(t, 40, &flags, 4);
    madt.has_legacy_pics = flags & 1;

    const uint8_t *p = (const uint8_t *)t + 44;
    const uint8_t *end = (const uint8_t *)t + t->length;
    while (p + 2 <= end && p[1] >= 2 && p + p[1] <= end) {
        uint8_t type = p[0], len = p[1];
        switch (type) {
        case 0: {   /* Processor Local APIC */
            uint32_t lflags;
            memcpy(&lflags, p + 4, 4);
            if ((lflags & 3) && madt.cpu_count < ACPI_MAX_CPUS)
                madt.cpu_apic_ids[madt.cpu_count++] = p[3];
            break;
        }
        case 1:     /* I/O APIC */
            if (madt.ioapic_count < ACPI_MAX_IOAPICS) {
                struct acpi_ioapic *io = &madt.ioapics[madt.ioapic_count++];
                io->id = p[2];
                memcpy(&io->phys_addr, p + 4, 4);
                memcpy(&io->gsi_base, p + 8, 4);
            }
            break;
        case 2:     /* Interrupt Source Override */
            if (madt.override_count < ACPI_MAX_OVERRIDES) {
                struct acpi_irq_override *o = &madt.overrides[madt.override_count++];
                o->source_irq = p[3];
                memcpy(&o->gsi, p + 4, 4);
                memcpy(&o->flags, p + 8, 2);
            }
            break;
        case 5: {   /* Local APIC address override */
            uint64_t a;
            memcpy(&a, p + 4, 8);
            madt.lapic_phys = (uint32_t)a;
            break;
        }
        default:
            break;
        }
        p += len;
    }

    klog("acpi", "MADT: LAPIC %#x, %u CPU(s), %u I/O APIC(s), %u override(s), legacy PICs: %s",
         madt.lapic_phys, madt.cpu_count, madt.ioapic_count,
         madt.override_count, madt.has_legacy_pics ? "yes" : "no");
    for (uint32_t i = 0; i < madt.ioapic_count; i++)
        klog("acpi", "  I/O APIC id %u at %#x, GSI base %u", madt.ioapics[i].id,
             madt.ioapics[i].phys_addr, madt.ioapics[i].gsi_base);
    for (uint32_t i = 0; i < madt.override_count; i++)
        klog("acpi", "  ISA IRQ %u -> GSI %u (flags %#x)", madt.overrides[i].source_irq,
             madt.overrides[i].gsi, madt.overrides[i].flags);
}

/* -------------------------------------------------------------- init */

bool acpi_init(void *rsdp_ptr)
{
    const struct rsdp *rsdp = rsdp_ptr;
    if (!rsdp || memcmp(rsdp->signature, "RSD PTR ", 8) != 0 ||
        !checksum_ok(rsdp, 20)) {
        klog("acpi", "no valid RSDP");
        return false;
    }

    if (rsdp->revision >= 2 && rsdp->xsdt_address &&
        checksum_ok(rsdp, rsdp->length)) {
        root = table_at(rsdp->xsdt_address);
        root_is_xsdt = root != NULL;
    }
    if (!root)
        root = table_at(rsdp->rsdt_address);
    if (!root) {
        klog("acpi", "RSDT/XSDT missing or corrupt");
        return false;
    }
    root_entries = (root->length - sizeof(*root)) / (root_is_xsdt ? 8 : 4);
    ok = true;

    char oem[7] = { 0 };
    memcpy(oem, rsdp->oem_id, 6);
    klog("acpi", "ACPI %s, OEM '%s', %s with %u tables:",
         rsdp->revision >= 2 ? "2.0+" : "1.0", oem,
         root_is_xsdt ? "XSDT" : "RSDT", root_entries);
    for (unsigned i = 0; i < root_entries; i++) {
        const struct acpi_sdt_header *t = phys_to_virt(root_entry(i));
        klog("acpi", "  %.4s rev %u, %u bytes%s", t->signature, t->revision,
             t->length, checksum_ok(t, t->length) ? "" : " (BAD CHECKSUM)");
    }

    parse_fadt();
    parse_madt();
    return true;
}

/* ------------------------------------------------------- power control */

void acpi_poweroff(void)
{
    if (!fadt.present || !fadt.s5_valid || !fadt.pm1a_cnt)
        return;

    /* Switch from legacy to ACPI mode if firmware has not done it yet. */
    if (!(inw(fadt.pm1a_cnt) & PM1_SCI_EN) && fadt.smi_cmd && fadt.acpi_enable) {
        outb((uint16_t)fadt.smi_cmd, fadt.acpi_enable);
        for (int i = 0; i < 300000 && !(inw(fadt.pm1a_cnt) & PM1_SCI_EN); i++)
            io_wait();
    }

    outw(fadt.pm1a_cnt, (uint16_t)((fadt.slp_typ_a << 10) | PM1_SLP_EN));
    if (fadt.pm1b_cnt)
        outw(fadt.pm1b_cnt, (uint16_t)((fadt.slp_typ_b << 10) | PM1_SLP_EN));

    for (int i = 0; i < 100000; i++)     /* give the chipset a moment */
        io_wait();
}

void acpi_reset(void)
{
    if (!fadt.reset_supported)
        return;
    if (fadt.reset_reg.space == GAS_IO) {
        outb((uint16_t)fadt.reset_reg.address, fadt.reset_value);
    } else if (fadt.reset_reg.space == GAS_MEMORY) {
        volatile uint8_t *r = vmm_map_mmio(fadt.reset_reg.address, 1);
        *r = fadt.reset_value;
    } else {
        return;     /* PCI config space reset register: not supported yet */
    }
    for (int i = 0; i < 100000; i++)
        io_wait();
}
