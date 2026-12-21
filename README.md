# NovaOS

NovaOS — noldan yozilayotgan, x86_64 uchun mustaqil operatsion tizim.
Kernel C va Assembly'da yozilgan, Limine bootloader orqali yuklanadi.
Bu Linux distributivi emas: hech qanday host kutubxonasi kernelga bog'lanmaydi.

**Joriy holat:** Phase 2 — Core Kernel (v0.2)

## Tez boshlash

```bash
make check-tools          # kerakli vositalarni tekshirish
make deps                 # Limine binary + limine.h ni yuklab olish
make iso                  # build/novaos.iso
make run                  # QEMU (BIOS) — serial chiqish terminalda
make run-uefi             # QEMU (UEFI / OVMF)
make test                 # headless test: BIOS + UEFI + klaviatura, screenshot build/test/ da
make test-faults          # exception/himoya testlari (7 ta alohida kernel)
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
│   │   ├── gdt.c/.asm          GDT + TSS
│   │   ├── idt.c, isr.asm      IDT, 256 interrupt stub
│   │   ├── exceptions.c        CPU exception -> panic + registrlar
│   │   └── pic.c               8259 PIC + LAPIC virtual wire
│   ├── core/                  kmain, kprintf/klog, panic, self-testlar
│   ├── memory/                pmm.c, vmm.c, heap.c
│   ├── interrupts/            umumiy IRQ jadvali
│   ├── drivers/               serial, timer (PIT), input (PS/2 klaviatura)
│   ├── graphics/              framebuffer, matn konsoli, Terminus shrifti
│   ├── lib/                   memcpy/memset/..., printf formatlovchi
│   ├── include/nova/          kernelning umumiy headerlari
│   ├── include/arch/x86_64/   CPU, port I/O, GDT, IDT
│   └── filesystem/            (Phase 3+)
├── tools/                     test va generator skriptlar
├── docs/                      hujjatlar
├── userspace/ applications/   (Phase 5+)
└── third_party/               (make deps yuklab oladi, git'ga kirmaydi)
```

Batafsil: [docs/building.md](docs/building.md), [docs/phase1-boot.md](docs/phase1-boot.md),
[docs/phase2-core.md](docs/phase2-core.md),
[docs/third-party.md](docs/third-party.md).

## Yo'l xaritasi

1. **Bootable Kernel** — Limine, serial log, framebuffer matn, panic ✅
2. **Core Kernel** — GDT, IDT, interrupts, PMM, VMM, heap, timer, klaviatura ✅
3. Hardware — PCI, AHCI/NVMe, USB, ACPI, SMP
4. Graphics — compositor, window manager, sichqoncha, desktop
5. Userspace — syscalls, jarayonlar, scheduler, ELF loader
6. Ilovalar va o'yinlar — SDK, audio, grafik API
7. Windows moslik qatlami — PE loader, Win32 API

## Xavfsizlik

NovaOS hozircha **faqat QEMU'da** sinovdan o'tkaziladi. Build tizimi hech qachon
diskka yozmaydi, bootloader o'rnatmaydi va root talab qilmaydi.
