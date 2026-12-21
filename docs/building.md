# NovaOS — build tizimi

## Toolchain

| Vosita | Vazifasi |
|---|---|
| clang (`--target=x86_64-unknown-none-elf`) | C kompilyator (asosiy) |
| ld.lld | linker (asosiy) |
| gcc + GNU ld | `TOOLCHAIN=gnu` fallback |
| nasm | assembler (Phase 2 dan; `*.asm` fayllar avtomatik topiladi) |
| xorriso | gibrid BIOS/UEFI ISO |
| qemu-system-x86_64 + OVMF | emulyatsiya |

Host'ning x86_64 kompilyatori freestanding rejimda ishlatiladi, shuning uchun
alohida cross-compiler qurish shart emas. Kernel host kutubxonalaridan
**to'liq ajratilgan**:

- `-ffreestanding -fno-builtin -nostdinc` — faqat kompilyatorning freestanding
  headerlari (`stdint.h`, `stddef.h`, `stdarg.h`, `stdbool.h`)
- `-nostdlib -static` — libc/crt bog'lanmaydi
- `-mno-sse -mno-mmx -mno-80387` — kernel FPU/SIMD holatini saqlamaydi
- `-mno-red-zone` — interruptlar stekni buzmasligi uchun (Phase 2 da muhim)
- `-mcmodel=kernel` — kernel yuqori 2 GiB'da (`0xffffffff80000000`)

## Make maqsadlari

| Maqsad | Natija |
|---|---|
| `make` | `build/novaos.elf` |
| `make iso` | `build/novaos.iso` (BIOS + UEFI, `limine bios-install` bilan) |
| `make run` / `make run-uefi` | QEMU oynasi, serial log terminalga |
| `make test` | headless BIOS + UEFI test, `build/test/serial-*.log`, `screen-*.png` |
| `make PANIC_TEST=1 ...` | boot oxirida ataylab panic (handler testi) |
| `make check-tools` | vositalarni tekshirish (hech narsa o'rnatmaydi) |
| `make deps` | Limine'ni `third_party/` ga yuklab olish |
| `make clean` / `make distclean` | `build/` / + `third_party/` ni o'chirish |

## Avtomatik test qanday ishlaydi

`tools/qemu-test.sh` QEMU'ni oynasiz ishga tushiradi, serial portni faylga
yo'naltiradi va `Welcome to NovaOS!` satri chiqishini kutadi. So'ng QEMU
monitor orqali framebuffer screenshot olinadi (`tools/ppm2png.py` bilan PNG'ga
o'giriladi) va QEMU to'xtatiladi.

ISO hali yo'q bo'lsa (xorriso o'rnatilmagan), UEFI rejimida papkani to'g'ridan
to'g'ri FAT disk sifatida yuklash mumkin:

```bash
tools/qemu-test.sh uefi build/iso_root build/test
```
