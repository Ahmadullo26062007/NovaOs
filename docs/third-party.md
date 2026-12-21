# Uchinchi tomon komponentlari

| Komponent | Versiya | Litsenziya | Qayerda |
|---|---|---|---|
| Limine bootloader | 11.x (`v11.x-binary`, 11.4.1 bilan sinalgan) | BSD-2-Clause | `third_party/limine/` (`make deps`) |
| Limine protocol header (`limine.h`) | `limine-protocol` trunk | 0BSD | `third_party/limine-protocol/` (`make deps`) |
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
