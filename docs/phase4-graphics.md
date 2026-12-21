# Phase 4 — Graphics (v0.4)

## Qatlamlar

```
apps/  terminal.c  sysmon.c  about.c        oyna ichidagi tarkib
graphics/wm.c         oynalar, bezaklar, sichqoncha/klaviatura, taskbar, start menyu
graphics/compositor.c damage ro'yxati, fon, kursor, render tartibi
graphics/display.c    back buffer → framebuffer (dirty rect flush)
graphics/gfx.c        surface, rect, chizish primitivlari
graphics/console.c    matn konsoli (framebuffer yoki surface target)
```

## 4.1 Grafika yadrosi — `gfx.c`, `display.c`

- `struct surface` (piksellar `0x00RRGGBB`, `stride`, `clip`), `surface_sub`
  (bir xil piksellarga oyna), `struct rect` (kesishma, birlashma).
- Primitivlar: `gfx_fill`, `gfx_fill_blend` (ARGB), `gfx_frame`,
  `gfx_gradient_v`, `gfx_blit`, `gfx_text` (shaffof fon, butun masshtab).
  Hammasi surface chegarasi va `clip` bo'yicha kesiladi.
- **Double buffering**: hamma narsa RAM'dagi back buffer'ga chiziladi,
  `display_flush(rect)` faqat o'zgargan to'rtburchakni framebuffer'ga
  ko'chiradi (format mos bo'lsa `memcpy`, aks holda har piksel konvertatsiya).
  Framebuffer hech qachon o'qilmaydi (WC xotira — o'qish juda sekin).
- **Konsol target'lari**: konsol endi framebuffer'ga (boot log, panic) yoki
  surface'ga (Terminal oynasi, damage callback bilan) chiza oladi. Panic har
  doim framebuffer'ga qaytadi.

## 4.2 Compositor — `compositor.c`

- Damage ro'yxati (≤ 32 ta to'rtburchak; ustma-ust tushganlari
  birlashtiriladi, to'lib qolsa hammasi bittaga birlashadi).
- Har bir damaged to'rtburchak uchun `clip` o'rnatilib, pastdan yuqoriga
  chiziladi: fon (bir marta oldindan chizilgan surface'dan blit) → oynalar
  (soya, ramka, sarlavha, tugmalar, tarkib) → taskbar + start menyu → kursor;
  so'ng faqat shu to'rtburchak flush qilinadi.
- Kursor: 12×19 strelka; harakatda faqat eski va yangi joyi qayta chiziladi.

## 4.3 Window manager — `wm.c`

- Z-order (pastdan yuqoriga bog'langan ro'yxat) va alohida taskbar ro'yxati
  (yaratilish tartibi — fokus o'zgarganda tugmalar sakramaydi).
- Chap tugma: oynani fokuslaydi va oldinga chiqaradi; sarlavha — sudrash;
  `_` — yig'ish; `x` — yopish. Sarlavha ekrandan chiqib ketmaydi.
- Klaviatura fokusdagi oynaning `on_key` ga boradi.
- Oyna API: `wm_create`, `wm_close`, `wm_focus`, `wm_find`,
  `wm_damage_content`; callback'lar: `on_key`, `on_tick` (≈1 s), `on_close`.
- Sichqoncha hodisalari navbati (`mouse_poll_event`); serial'ga faqat tugma
  holati o'zgarishi yoziladi (har bir harakatni yozish UI'ni sekinlashtirardi).

## 4.4 Desktop, taskbar, ilovalar

- Fon: vertikal gradient, o'ng pastda "NovaOS" belgisi.
- Taskbar: **Nova** (start menyu: Terminal, System Monitor, About NovaOS,
  Reboot, Shut down; hover yoritiladi), har bir oyna uchun tugma (bosish:
  tiklash/fokus, fokusdagi bo'lsa — yig'ish), o'ngda CPU soni va uptime.
- **Terminal**: shell (`kernel/apps/shell.c`) shu oynada ishlaydi; bitta
  nusxa (konsol global). Yopilsa, chiqish "null" target'ga ketadi.
- **System Monitor**: har soniyada uptime, timer, har bir CPU tick/s,
  xotira (progress bar), heap, qurilmalar soni.
- **About NovaOS**.
- `gui=off` (Limine menyusida "NovaOS (text mode)") — eski matn rejimi.
- Shell'ga `crash` qo'shildi (desktop ustida panic'ni sinash uchun).

## Testlar

`tools/test-desktop.sh` — QEMU monitor orqali sichqoncha: Terminal'ni
sarlavhasidan sudrash → `(140, 100)`, System Monitor'ni yopish, start
menyudan About'ni ochish, taskbar orqali Terminal'ni fokuslash, About'ni
ikki marta bosib yig'ish, so'ng `mem` yozish — buyruq Terminal'dagi shell'ga
yetib borishi kerak. Qo'shimcha: desktop ustidagi panic, `gui=off` rejimi.
`make test` jami 18 ta yuklash.

## Cheklovlar

- Ilovalar kernel ichida (userspace — Phase 5); bitta Terminal.
- Oyna o'lchamini o'zgartirish, ikki marta bosish, sichqoncha g'ildiragi,
  kursor shakllari, shrift faqat 8×16 ASCII.
- Render faqat BSP'da; SSE'siz kernel bo'lgani uchun blend/fill skalyar.
