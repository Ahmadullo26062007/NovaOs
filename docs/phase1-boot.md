# Phase 1 — Bootable Kernel

## Boot oqimi

```
BIOS/UEFI firmware
  └─ Limine 11.x  (boot/limine/limine.conf)
       ├─ kernel ELF'ni yuqori yarim manzilga yuklaydi
       ├─ 64-bit long mode, paging, stek, framebuffer tayyorlaydi
       └─ kernel_entry()                 kernel/arch/x86_64/boot/limine.c
            ├─ serial_init()             COM1, 115200 8N1, loopback self-test
            ├─ base revision tekshiruvi  (6-revision talab qilinadi)
            ├─ Limine javoblarini struct boot_info ga o'girish
            └─ kmain(&boot_info)          kernel/core/main.c
                 ├─ fb_init() + console_init()
                 ├─ boot ekrani (NOVA OS / Version 0.1 / ...)
                 └─ cpu_halt_forever()
```

## Modullar

### Limine glue — `kernel/arch/x86_64/boot/limine.c`
`limine.h` ni faqat shu fayl ishlatadi. So'rovlar (`base revision`,
`framebuffer`, `bootloader info`) `.limine_requests` bo'limida, start/end
markerlar bilan chegaralangan. Kernelning qolgan qismi faqat bootloader'dan
mustaqil `struct boot_info` ni ko'radi (`nova/boot.h`) — kelajakda boshqa
bootloader qo'shish oson bo'ladi.

### Linker script — `kernel/arch/x86_64/linker.ld`
Kernel `0xffffffff80000000` da. To'rtta alohida `PT_LOAD` segment:
requests (RW), `.text` (RX), `.rodata` (R), `.data`+`.bss` (RW) — W^X.

### Serial — `kernel/drivers/serial/serial.c`
COM1 16550 UART, polling rejimi. Loopback self-test o'tmasa, drayver
o'chiriladi (yozish no-op bo'ladi). Kutish chegaralangan — buzilgan UART
kernelni osib qo'ymaydi. `\n` avtomatik `\r\n` ga aylanadi.

### Framebuffer — `kernel/graphics/framebuffer.c`
32 bpp to'g'ridan-to'g'ri rangli framebuffer. Ranglar `0xRRGGBB` shaklida
beriladi va bootloader bergan mask/shift bo'yicha native formatga o'giriladi.
Boshqa bpp qiymatlari aniq rad etiladi (Phase 1 cheklovi).

### Konsol — `kernel/graphics/console.c`
Terminus 8x16 bitmap shrifti, butun sonli masshtab (1x, 2x, 4x...), rang,
qator o'rash, scroll, markazlashtirilgan matn. Shrift
`tools/psf2c.py` orqali PSF fayldan generatsiya qilingan
(`kernel/graphics/font_terminus16.c`).

### Chiqish — `kernel/core/kprintf.c`
- `kprintf()` — serial + ekran
- `klog(tag, ...)` — faqat serial, `[tag   ] xabar` formatida
- Formatlovchi (`kernel/lib/format.c`): `%c %s %d %i %u %x %X %p %%`,
  `-`/`0` flaglar, kenglik, `l`/`ll`/`z`

### Panic — `kernel/core/panic.c`
`panic(fmt, ...)` / `kassert(cond)`: interruptlarni o'chiradi, xabar va
fayl:qatorni serial va qizil ekranga chiqaradi, CPU'ni to'xtatadi.
Panic ichida panic bo'lsa — darhol to'xtaydi.

## Ma'lum cheklovlar (Phase 1)

- IDT yo'q: CPU exception (masalan page fault) triple fault → reboot'ga olib
  keladi (QEMU `-no-reboot` bilan to'xtaydi). Phase 2 da tuzatiladi.
- Faqat 32 bpp framebuffer va ASCII 0x20–0x7E belgilar.
- Konsolda shadow buffer yo'q — scroll to'g'ridan-to'g'ri VRAM'dan o'qiydi
  (sekin, lekin boot log uchun yetarli).
