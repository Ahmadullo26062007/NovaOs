# Phase 3 — Hardware (v0.3, yakunlandi)

## Holat

| Qadam | Holat |
|---|---|
| 3.1 ACPI: RSDP → XSDT/RSDT, FADT, MADT, DSDT `\_S5` | ✅ |
| 3.1 Shutdown / reboot (`exit`, `shutdown`, `reboot`) | ✅ |
| 3.2 I/O APIC + LAPIC timer (PIC/PIT fallback bilan) | ✅ |
| 3.3 PCI enumeration (ECAM / port I/O), BAR'lar, MSI | ✅ |
| 3.4 Disk: AHCI (SATA) o'qish/yozish, block device qatlami | ✅ (NVMe — keyinroq) |
| 3.5 SMP: AP'lar, per-CPU GDT/TSS va timer, spinlock'lar, panic NMI | ✅ |
| 3.6 USB: xHCI + HID klaviatura/sichqoncha, hot-plug | ✅ |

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

## PCI (3.3) — `kernel/drivers/pci/pci.c`

- **Config access**: ACPI MCFG bo'lsa ECAM (har bir bus uchun 1 MiB, faqat
  kerak bo'lganda UC map qilinadi), aks holda `0xCF8/0xCFC` (256 bayt).
  Hozircha faqat segment group 0.
- **Enumeration**: bus 0 dan, multi-function qurilmalar va PCI-to-PCI
  bridge'larning secondary bus'i bo'yicha rekursiv (chuqurlik ≤ 16). Host
  bridge multi-function bo'lsa — har bir funksiya alohida host controller.
- **BAR'lar**: decoding vaqtincha o'chirilib, all-ones yozish orqali o'lcham
  aniqlanadi; I/O, 32/64-bit MMIO, prefetchable.
- **API**: `pci_find_class`, `pci_read/write*`, `pci_enable_mmio/io/bus_master`,
  `pci_find_capability`, `pci_enable_msi` (INTx o'chiriladi).
  PCI INTx → GSI marshrutlash ACPI `_PRT` (AML) ni talab qiladi, shuning uchun
  drayverlar MSI'dan foydalanadi.
- Shell: `lspci`.

QEMU q35 natijasi: host bridge, VGA, e1000e, ISA bridge (ICH9), AHCI
(`00:1f.2`), SMBus; `make test` qo'shimcha ravishda root port ortidagi xHCI'ni
(`01:00.0`) va MCFG'siz i440fx mashinasini sinaydi.

## Disk: AHCI (3.4) — `kernel/drivers/storage/ahci.c`

- PCI class `01:06:01` qidiriladi, ABAR (BAR5) UC map qilinadi, MMIO va bus
  master yoqiladi. BIOS/OS handoff (`CAP2.BOH` bo'lsa), so'ng HBA reset —
  firmware boot vaqtida kontrollerni ishlatgan bo'lishi mumkin.
- Har bir implement qilingan port: link (`SSTS.DET = 3`, `IPM = 1`) →
  command list / FIS / command table / 64 KiB bounce buffer (DMA, kerak
  bo'lsa < 4 GiB) → `FRE`, `ST` → signature. **Muhim:** `PxSIG` faqat FIS
  receive yoqilgandan keyin keladigan birinchi D2H FIS bilan yangilanadi —
  shuning uchun signature port sozlangandan keyin o'qiladi.
- `IDENTIFY`: model, LBA48 sektorlar soni, logical sector size.
  `READ/WRITE DMA EXT` (LBA48), yozishdan keyin `FLUSH CACHE EXT`.
- Bitta slot, sinxron, polling; har bir buyruqqa 5 s timeout, `PxIS.TFES` va
  `TFD.ERR` tekshiriladi. ATAPI (CD/DVD) aniqlanadi, lekin hozircha
  ishlatilmaydi. Interrupt (MSI) va NCQ — keyinroq.

### Yozish xavfsizligi

Disk faqat **model nomi "QEMU" bilan boshlansa** yoki cmdline'da
`disk-write=yes` bo'lsa yoziladigan bo'ladi. Aks holda block qatlami har
qanday yozishni rad etadi (`-2`). Shu tufayli haqiqiy kompyuterda NovaOS
tasodifan diskka yoza olmaydi.

### Block qatlami — `kernel/drivers/block/blockdev.c`

`struct block_device` (nom, model, sektor o'lchami/soni, `writable`, ops).
`blockdev_read/write` chegaralarni va yozish siyosatini tekshiradi.
DMA: `kernel/memory/dma.c` (`dma_alloc/dma_free`).
Shell: `lsblk`, `readsec <lba>`.

### Disk testi

`tools/test-disk.py create` 16 MiB image yaratadi (sektor 0 da imzo
`NOVAOS-TESTDISK`, qolganlarida ma'lum naqsh). Kernel imzoni ko'rsa
`selftest_disk()` ishlaydi: 300 sektorni (bir nechta buyruq) o'qib
tekshiradi, 1000–1002 sektorlarga yozadi va qayta o'qib solishtiradi,
diapazondan tashqari o'qish rad etilishini tekshiradi. QEMU yopilgach host
tomonda `test-disk.py verify` ma'lumot haqiqatan faylga yozilganini va
qo'shni sektorlar o'zgarmaganini tekshiradi. Ikkinchi testda disk modeli
`ACME-REAL-DISK` — yozish rad etilishi va image o'zgarmasligi
(`test-disk.py untouched`) tekshiriladi.

## SMP (3.5) — `kernel/arch/x86_64/smp.c`

- Limine MP so'rovi AP'larni long mode'da "park" qiladi. BSP har bir AP uchun
  `struct cpu` va GDT/TSS/IST steklarini (heap'dan) tayyorlaydi, so'ng
  `goto_address` ga atomik yozish bilan uni `ap_main()` ga yuboradi.
- `ap_main`: avval `vmm_init_cpu()` (PAT + bizning CR3 — undan oldin heap
  manzillari AP uchun ko'rinmaydi), keyin o'z GDT/TSS, umumiy IDT, LAPIC
  (TPR, SVR, LINT0 mask), BSP kalibrlagan qiymat bilan periodik LAPIC timer,
  `online`, va `sti; hlt` idle sikli (scheduler — Phase 5).
- Har bir CPU o'z `local_ticks` ini sanaydi; global vaqtni faqat BSP yuritadi.
  Boot'da har bir yadroning timeri 100 ms ichida ≥ 50 tick berishi tekshiriladi.
- **Spinlock'lar** (`nova/spinlock.h`): PMM, heap, VMM (MMIO oynasi ham) va
  barcha log chiqishi (`kprintf`/`klog`) endi SMP-xavfsiz. Lock tartibi:
  heap → vmm → pmm.
- **Panic**: birinchi CPU atomik bayroqni oladi, qolganlariga NMI IPI
  ("all excluding self") yuboradi. Ular NMI handlerida jim to'xtaydi va
  hisoblagichni oshiradi; panic qilgan CPU ularni kutadi, keyin lock'siz
  rejimda yozadi ("3 of 3 other CPU(s) stopped"). Birinchi variantda AP'lar
  o'zlari yozardi — chiqish aralashib ketdi, shuning uchun o'zgartirildi.
- Shell: `cpus`. `make run` endi standart `-smp 4` (`QEMU_SMP=N` bilan o'zgartiriladi).

## USB (3.6) — `kernel/drivers/usb/xhci.c`

- **Kontroller**: PCI `0c:03:30`. BIOS → OS handoff (USB Legacy Support
  extended capability, SMI'lar o'chiriladi), halt + `HCRST`, `MaxSlotsEn`,
  DCBAA, scratchpad buferlari (kerak bo'lsa), command ring (`CRCR`),
  bitta segmentli event ring (`ERST`, `ERDP`), so'ng `RS`.
- **Ring'lar**: 256 TRB, oxirida toggle-cycle'li Link TRB; TRB'ning cycle
  biti eng oxirida yoziladi. Event ring'dan o'qilgach `ERDP | EHB` yangilanadi.
- **Enumeratsiya** (root hub portlari): USB2 port → `PR` reset (`PED` ga
  hech qachon 1 yozilmaydi — bu portni o'chiradi), USB3 port link training
  bilan o'zi yoqiladi. Enable Slot → Address Device (slot + EP0 konteksti,
  32/64 baytli kontekstlar) → device descriptor'ning 8 bayti → kerak bo'lsa
  Evaluate Context bilan EP0 max packet tuzatiladi → to'liq descriptor →
  configuration descriptor → `SET_CONFIGURATION`.
- **HID boot protocol**: interfeys `03/01/01` (klaviatura) yoki `03/01/02`
  (sichqoncha) → `SET_PROTOCOL(boot)`, `SET_IDLE(0)` → Configure Endpoint
  (Interrupt IN, interval tezlikka qarab: FS/LS uchun `log2(bInterval·8)`)
  → Normal TRB'lar bilan endpoint "qurollanadi", har bir hisobotdan keyin
  qayta qo'yiladi.
- **Klaviatura**: 8 baytli hisobot, faqat yangi bosilgan tugmalar, US
  layout, Shift/Ctrl/Caps Lock → umumiy klaviatura buferi (PS/2 bilan
  bir xil, `drivers/input/input.c`).
- **Sichqoncha**: dx/dy/tugmalar → ekran chegarasidagi koordinatalar
  (`nova/mouse.h`); kursor chizish — Phase 4.
- **Hot-plug**: Port Status Change event'lari bo'yicha yangi qurilma
  enumeratsiya qilinadi, uzilgani belgilab qo'yiladi.
- **Rejim**: polling — `usb_poll()` shell siklida (1 kHz timer uyg'otadi).
  MSI interrupt va tashqi hub'lar — keyinroq.
- Shell: `lsusb`, `mouse`. `make run` endi USB klaviatura + sichqoncha bilan
  (`QEMU_DEVICES=` bilan o'chiriladi).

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

`make test` (14 ta yuklash): BIOS, UEFI + klaviatura, exit, reboot,
PCI (bridge + xHCI), PCI legacy (i440fx), AHCI read/write (+ host
tekshiruvi), read-only disk himoyasi, SMP 4 CPU + `cpus`, SMP panic,
USB klaviatura+sichqoncha, USB sichqoncha harakati + klaviatura hot-plug,
full-speed USB, legacy PIC/PIT + klaviatura. Tugmalar va monitor
buyruqlari (`MON_CMDS`) shell tayyor bo'lgach yuboriladi. `NO_KVM=1 tools/qemu-test.sh ...` — KVM'siz
(TCG) sinash.

3.1 dan beri `make test` qo'shimcha tekshiradi: `exit` (BIOS) va `reboot` (UEFI)
terilgandan keyin QEMU jarayoni o'zi tugaydi, fallback yo'llari
ishlatilmagani serial logdan ko'rinadi.
