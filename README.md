# NovaOS

NovaOS — noldan yozilayotgan, x86_64 uchun mustaqil operatsion tizim.
Kernel C va Assembly'da yozilgan, Limine bootloader orqali yuklanadi.
Bu Linux distributivi emas: hech qanday host kutubxonasi kernelga bog'lanmaydi.

**Joriy holat:** Phase 1 — Bootable Kernel (v0.1)

## Tez boshlash

```bash
make check-tools          # kerakli vositalarni tekshirish
make deps                 # Limine binary + limine.h ni yuklab olish
make iso                  # build/novaos.iso
make run                  # QEMU (BIOS) — serial chiqish terminalda
make run-uefi             # QEMU (UEFI / OVMF)
make test                 # headless test: BIOS + UEFI, screenshot build/test/ da
```

Kerakli paketlar (Linux Mint 22 / Ubuntu 24.04):

```bash
sudo apt install clang lld nasm xorriso qemu-system-x86 ovmf make git python3 socat
```

`clang`/`lld` hali o'rnatilmagan bo'lsa, GNU fallback: `make TOOLCHAIN=gnu ...`

## Tuzilma

```
NovaOS/
├── boot/limine.conf           Limine konfiguratsiyasi
├── kernel/
│   ├── arch/x86_64/           arxitekturaga bog'liq kod
│   │   ├── boot/limine.c      Limine so'rovlari + kernel_entry
│   │   └── linker.ld          higher-half linker script (W^X segmentlar)
│   ├── core/                  kmain, kprintf/klog, panic
│   ├── drivers/serial/        16550 UART (COM1) drayveri
│   ├── graphics/              framebuffer, matn konsoli, Terminus shrifti
│   ├── lib/                   memcpy/memset/..., printf formatlovchi
│   ├── include/nova/          kernelning umumiy headerlari
│   ├── include/arch/x86_64/   port I/O, CPU yordamchilari
│   ├── memory/ interrupts/ filesystem/   (Phase 2+ uchun bo'sh)
├── tools/                     test va generator skriptlar
├── docs/                      hujjatlar
├── userspace/ applications/   (Phase 5+)
└── third_party/               (make deps yuklab oladi, git'ga kirmaydi)
```

Batafsil: [docs/building.md](docs/building.md), [docs/phase1-boot.md](docs/phase1-boot.md),
[docs/third-party.md](docs/third-party.md).

## Yo'l xaritasi

1. **Bootable Kernel** — Limine, serial log, framebuffer matn, panic ✅
2. Core Kernel — GDT, IDT, interrupts, PMM, VMM, heap, timer, klaviatura
3. Hardware — PCI, AHCI/NVMe, USB, ACPI, SMP
4. Graphics — compositor, window manager, sichqoncha, desktop
5. Userspace — syscalls, jarayonlar, scheduler, ELF loader
6. Ilovalar va o'yinlar — SDK, audio, grafik API
7. Windows moslik qatlami — PE loader, Win32 API

## Xavfsizlik

NovaOS hozircha **faqat QEMU'da** sinovdan o'tkaziladi. Build tizimi hech qachon
diskka yozmaydi, bootloader o'rnatmaydi va root talab qilmaydi.
