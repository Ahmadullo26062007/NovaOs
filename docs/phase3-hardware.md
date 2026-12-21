# Phase 3 — Hardware

## Holat

| Qadam | Holat |
|---|---|
| 3.1 ACPI: RSDP → XSDT/RSDT, FADT, MADT, DSDT `\_S5` | ✅ |
| 3.1 Shutdown / reboot (`exit`, `shutdown`, `reboot`) | ✅ |
| 3.2 I/O APIC + LAPIC timer (PIC/PIT fallback bilan) | ✅ |
| 3.3 PCI enumeration (MCFG / port I/O) | rejada |
| 3.4 Disk: AHCI (SATA), keyin NVMe | rejada |
| 3.5 SMP: qolgan yadrolarni ishga tushirish | rejada |
| 3.6 USB: xHCI + HID klaviatura/sichqoncha | rejada |

## ACPI — `kernel/acpi/acpi.c`

- RSDP Limine'dan olinadi (base revision ≥ 4 da HHDM manzil). Imzo va
  checksum tekshiriladi; ACPI 2.0+ bo'lsa XSDT, aks holda RSDT ishlatiladi.
- Har bir jadvalning checksum'i tekshiriladi; ro'yxat serial logga chiqadi.
- **FADT**: `PM1a/PM1b_CNT` (`X_` GAS maydonlari ustun), `SMI_CMD`,
  `ACPI_ENABLE`, reset registri (`RESET_REG_SUP` bo'lsa), DSDT manzili.
- **DSDT `\_S5`**: to'liq AML interpretatori yo'q; `Name(_S5_, Package(){a, b, ...})`
  bayt naqshi topilib, `SLP_TYPa/b` o'qiladi (Byte/Word/DWord/Zero/One
  prefikslari qo'llab-quvvatlanadi).
- **MADT**: CPU'lar (LAPIC ID), I/O APIC'lar, ISA IRQ override'lari, LAPIC
  manzili. Hozircha faqat saqlanadi va loglanadi — 3.2 va 3.5 qadamlar uchun.

QEMU q35'da natija: 1 I/O APIC (`0xfec00000`), IRQ0 → GSI 2 override,
`PM1a_CNT = 0x604`, `\_S5` = 0, reset registri `0xCF9 ← 0x0F`.

## Interruptlar — I/O APIC (3.2)

Fayllar: `kernel/arch/x86_64/{ioapic,lapic,pic,irq_arch}.c`.

- **Rejim tanlash** (`irq_arch.c`): MADT'da I/O APIC bo'lsa va `irq=pic`
  berilmagan bo'lsa → I/O APIC rejimi; aks holda 8259 PIC + LAPIC virtual wire
  (Phase 2 dagi yo'l). Ikkala rejimda ISA IRQ n → vektor `32 + n`, shuning
  uchun drayverlar farqni sezmaydi.
- **I/O APIC rejimi**: PIC to'liq maskalangan (lekin remap qilingan — adashgan
  IRQ exception vektoriga tushmaydi), LAPIC LINT0 maskalangan, EOI LAPIC'ga.
- **Routing**: MADT override'lari hisobga olinadi — QEMU'da IRQ0 (PIT) → GSI 2;
  IRQ 5/9/10/11 → level-triggered. Barcha liniyalar avval maskalangan,
  `irq_register()` faqat keraklisini ochadi. Manzil — BSP'ning LAPIC ID'si.

## Taymer (3.2)

Fayllar: `kernel/drivers/timer/{timer,pit}.c`, `kernel/arch/x86_64/lapic.c`.

- **LAPIC timer** (asosiy): bo'luvchi 16, periodik rejim, vektor `0x40`.
  Kalibrlash: PIT 2-kanali (port `0x61` orqali, interruptsiz) bilan 10 ms
  oyna, 3 marta o'lchanib eng kichigi olinadi.
- **PIT** (fallback yoki `timer=pit`): 0-kanal, IRQ0.
- **Boot tekshiruvi**: tick'lar kelishi va 50 ms PIT oynasida tick soni
  kutilganning 0.5–2 baravari ichida bo'lishi shart, aks holda panic.
  QEMU KVM'da ham, TCG'da ham natija 49–50 / 50.

## Kernel command line

`limine.conf` da ikkinchi menyu yozuvi: **NovaOS (legacy PIC + PIT)** —
`cmdline: irq=pic timer=pit`. Kernel `cmdline_has("irq", "pic")` bilan tekshiradi.
Test build: `make KTEST=legacy iso` shu parametrlarni majburan qo'shadi.

## Power — `kernel/core/power.c`

`power_shutdown()`:
1. ACPI S5: kerak bo'lsa ACPI rejimini yoqadi (`SMI_CMD ← ACPI_ENABLE`), so'ng
   `PM1x_CNT ← SLP_TYPx << 10 | SLP_EN`;
2. bo'lmasa emulyator portlari: QEMU `0x604`, Bochs `0xB004`, VirtualBox `0x4004`;
3. bo'lmasa "It is now safe to turn off your computer." va `hlt`.

`power_reboot()`: FADT reset registri → i8042 `0xFE` → triple fault.

## QEMU va chiqish

`make run` / `make run-uefi` endi `-no-shutdown`/`-no-reboot` siz ishlaydi:
`exit` QEMU'ni yopadi, `reboot` haqiqatan qayta yuklaydi. Headless testlar
o'z flaglarini ishlatadi (`EXPECT_EXIT=1` rejimida QEMU o'zi yopilishi kerak).

## Testlar

`make test` (6 ta yuklash): BIOS, UEFI + klaviatura, exit, reboot,
legacy PIC/PIT + klaviatura. `NO_KVM=1 tools/qemu-test.sh ...` — KVM'siz
(TCG) sinash.

3.1 dan beri `make test` qo'shimcha tekshiradi: `exit` (BIOS) va `reboot` (UEFI)
terilgandan keyin QEMU jarayoni o'zi tugaydi, fallback yo'llari
ishlatilmagani serial logdan ko'rinadi.
