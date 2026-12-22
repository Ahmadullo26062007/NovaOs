# NovaOS

NovaOS — noldan yozilayotgan, x86_64 uchun mustaqil operatsion tizim.
Kernel C va Assembly'da yozilgan, Limine bootloader orqali yuklanadi.
Bu Linux distributivi emas: hech qanday host kutubxonasi kernelga bog'lanmaydi.

**Joriy holat:** v0.8 — Phase 8.1–8.5e, 9.1–9.12: FAT32; `mmap`, thread'lar, futex, TLS; ko'p yadroli scheduler, SMEP/SMAP; mlibc (C kutubxonasi); PE DLL loader + o'z `ntdll.dll`/`kernel32.dll`, TEB/PEB, Windows thread'lari, TLS, SEH; Wine'ning haqiqiy `msvcrt.dll` i shu qatlam ustida ishlaydi; Windows dasturlari diskdagi fayllar bilan ishlaydi; Wine'ning UCRT'i (`ucrtbase.dll`) API set nomlari orqali; o'z `user32`/`gdi32` imiz bilan Win32 GUI dasturlari (EDIT, menyular, resurslardan dialoglar, Ctrl/Alt accelerator'lar va mnemonic'lar, ListBox/ComboBox/ScrollBar; o'z `comctl32.dll` imiz: toolbar, status bar, progress bar, list view, tree view, image list); mingw-w64 GCC bilan yig'ilgan C, C++ (exception'lar) va GUI dasturlari, shuningdek haqiqiy Lua 5.4 va SQLite 3 o'zgarishsiz ishlaydi — terminalda interaktiv ham (`exec`, konsol kiritishi); fayl qulflari bilan ikki jarayon bitta SQLite bazasiga xavfsiz yozadi. Oldingi bosqichlar: 1–7.

## Tez boshlash

```bash
make check-tools          # kerakli vositalarni tekshirish
make deps                 # Limine binary + limine.h ni yuklab olish
make iso                  # build/novaos.iso
make run                  # QEMU (BIOS) — serial chiqish terminalda
make run-uefi             # QEMU (UEFI / OVMF)
make test                 # headless test: BIOS + UEFI + klaviatura, screenshot build/test/ da
make test-faults          # exception/himoya testlari (9 ta alohida kernel)
make mlibc                # C kutubxonasi (mlibc) -> build/sysroot (meson, ninja, gcc 13+ kerak)
```

### NovaOS ichida va QEMU'dan chiqish

NovaOS desktop bilan ochiladi. Oynani sarlavhasidan sudrang, pastdagi **Nova**
tugmasi — start menyu. QEMU oynasida sichqonchani ishlatish uchun oyna ichiga
bosing; sichqonchani qaytarib olish — **Ctrl+Alt+G**.

Shell buyruqlari: `help`, `mem`, `uptime`, `irq`, `acpi`, `cpus`, `lspci`, `lsusb`,
`mouse`, `lsblk`, `ls`, `cat`, `write`, `append`, `mkdir`, `rm`, `ps`, `apps`, `killall <nom>`, `run <nom>` (masalan `run snake`, `run winhello.exe`), `exec <nom>` (foreground: dastur klaviaturadan o'qiydi, Ctrl+C to'xtatadi, masalan `exec lua.exe`), `kill <pid>`, `kbdstat`, `stall <ms>` (diagnostika), `beep`,
`readsec <lba>`, `clear`, `crash`,
`exit` / `shutdown` / `poweroff` (ACPI orqali o'chirish — QEMU oynasi yopiladi),
`reboot`.

Agar tizim osilib qolsa: QEMU oynasini yoping yoki `make run` ishlayotgan
terminalda **Ctrl+C** bosing. Sichqoncha oynaga "ushlanib" qolsa — **Ctrl+Alt+G**.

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
│   │   ├── lapic.c, ioapic.c   LAPIC (EOI, timer), I/O APIC routing
│   │   ├── pic.c               8259 PIC (fallback)
│   │   ├── irq_arch.c          I/O APIC yoki PIC rejimini tanlash
│   │   └── smp.c               AP'larni ishga tushirish, per-CPU ma'lumot
│   ├── acpi/                  RSDP/XSDT, FADT, MADT, \_S5
│   ├── core/                  kmain, kprintf/klog, panic, power, self-testlar
│   ├── memory/                pmm.c, vmm.c (address space'lar), heap.c, dma.c
│   ├── sched/                 thread'lar, preemptive scheduler
│   ├── proc/                  jarayonlar, ELF loader, system call'lar
│   ├── interrupts/            umumiy IRQ jadvali
│   ├── drivers/               serial, timer, input (PS/2 + umumiy bufer), pci,
│   │                          storage (AHCI), block, usb (xHCI + HID)
│   ├── graphics/              gfx, display, compositor, wm, konsol, shrift
│   ├── apps/                  shell, Terminal, System Monitor, About
│   ├── lib/                   memcpy/memset/..., printf formatlovchi
│   ├── include/nova/          kernelning umumiy headerlari
│   ├── include/arch/x86_64/   CPU, port I/O, GDT, IDT
│   └── fs/                    VFS, FAT32, bootfs (/apps), MBR/GPT
├── tools/                     test va generator skriptlar
├── docs/                      hujjatlar
├── userspace/                 SDK (nova.h, crt0, libnova) va dasturlar (apps/),
│                              win32/ — Windows test .exe'lari (clang + lld-link)
└── third_party/               (make deps yuklab oladi, git'ga kirmaydi)
```

Batafsil: [docs/building.md](docs/building.md), [docs/phase1-boot.md](docs/phase1-boot.md),
[docs/phase2-core.md](docs/phase2-core.md), [docs/phase3-hardware.md](docs/phase3-hardware.md), [docs/phase4-graphics.md](docs/phase4-graphics.md), [docs/phase5-userspace.md](docs/phase5-userspace.md), [docs/phase6-apps.md](docs/phase6-apps.md), [docs/phase7-windows.md](docs/phase7-windows.md), [docs/phase8-system.md](docs/phase8-system.md), [docs/phase9-win32.md](docs/phase9-win32.md),
[docs/third-party.md](docs/third-party.md).

## Yo'l xaritasi

1. **Bootable Kernel** — Limine, serial log, framebuffer matn, panic ✅
2. **Core Kernel** — GDT, IDT, interrupts, PMM, VMM, heap, timer, klaviatura ✅
3. **Hardware** — ACPI, I/O APIC, LAPIC timer, PCI, AHCI, SMP, USB (xHCI + HID) ✅ (NVMe, USB hub'lar — keyinroq)
4. **Graphics** — compositor, window manager, sichqoncha, desktop, taskbar ✅
5. **Userspace** — scheduler, jarayonlar, system call'lar, ELF loader, SDK ✅
6. **Ilovalar va o'yinlar** — FPU/SSE, grafik API, SDK, Snake, Mandelbrot, audio ✅
7. **Windows moslik** — PE32+ loader, Win32 subset (konsol, heap, MessageBox) ✅; Wine/DirectX — tadqiqot va yo'l xaritasi

## Xavfsizlik

Disk drayveri faqat QEMU disklariga yozadi (yoki `disk-write=yes` aniq berilsa).

NovaOS hozircha **faqat QEMU'da** sinovdan o'tkaziladi. Build tizimi hech qachon
diskka yozmaydi, bootloader o'rnatmaydi va root talab qilmaydi.
