# Uchinchi tomon komponentlari

| Komponent | Versiya | Litsenziya | Qayerda |
|---|---|---|---|
| Limine bootloader | 11.x (`v11.x-binary`, 11.4.1 bilan sinalgan) | BSD-2-Clause | `third_party/limine/` (`make deps`) |
| Limine protocol header (`limine.h`) | `limine-protocol` trunk | 0BSD | `third_party/limine-protocol/` (`make deps`) |
| mlibc (C kutubxonasi) | master `eb300eb` | MIT | `third_party/mlibc/` (`tools/build-mlibc.sh` yuklaydi) |
| Wine PE DLL'lari: `msvcrt.dll`, `ucrtbase.dll` | host'dagi Wine 9.0 | LGPL-2.1-or-later | build paytida `/usr/lib/x86_64-linux-gnu/wine/x86_64-windows` dan ISO'ga nusxalanadi, repozitoriyada yo'q |
| mingw-w64 runtime, libgcc, libstdc++ (test `.exe` larga statik qo'shiladi) | host'dagi Debian `mingw-w64` (GCC 13) | mingw-w64: ZPL/public domain; libgcc/libstdc++: GPL-3.0 + GCC Runtime Library Exception | faqat build natijasida (`build/apps/mg*.exe`), repozitoriyada yo'q |
| Lua | 5.4.7 | MIT | `tools/fetch-win-ports.sh` → `third_party/lua-5.4.7` (repozitoriyada yo'q), `build/apps/lua.exe` |
| SQLite (amalgamation + shell) | 3.47.2 | public domain | `tools/fetch-win-ports.sh` → `third_party/sqlite-3470200` (repozitoriyada yo'q), `build/apps/sqlite3.exe` |
| Terminus Font 8x16 | console-setup tarkibidagi `Uni2-Terminus16.psf.gz` | SIL Open Font License 1.1 | `kernel/graphics/font_terminus16.c` (generatsiya qilingan) |

Manbalar: <https://github.com/limine-bootloader/limine>,
<https://github.com/limine-bootloader/limine-protocol>.
Limine 2026-yilda Codeberg'dan GitHub'ga qaytgan — Makefile GitHub'dan oladi.

## Terminus Font

Copyright (c) 2010 Dimitar Toshkov Zhekov, with Reserved Font Name
"Terminus Font". Licensed under the SIL Open Font License, Version 1.1
(<https://openfontlicense.org>). NovaOS kernelga shriftning faqat ASCII
glyph'larini bitmap ko'rinishida joylashtiradi; shriftning o'zi alohida
tarqatilmaydi va nomi o'zgartirilmagan.

## Wine DLL'lari

`msvcrt.dll` va `ucrtbase.dll` — Wine loyihasining (<https://www.winehq.org>)
o'zgartirilmagan PE fayllari, LGPL-2.1-or-later. Ular NovaOS
repozitoriyasiga kirmaydi: `make` ularni host tizimidagi Wine
o'rnatmasidan ISO tasviriga nusxalaydi. ISO'ni tarqatganda LGPL talablari
(manba kodini taklif qilish) shu fayllarga taalluqli.
