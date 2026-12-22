# Phase 9 — Windows ilovalari (Wine DLL'lari va GUI)

| Qadam | Holat |
|---|---|
| 9.1 Wine'ning `ucrtbase.dll` i (UCRT) + API set nomlari | ✅ |
| 9.2 GUI: o'z `user32.dll` / `gdi32.dll` (NovaOS oyna API'si ustida) | rejada |

## Nega Wine'ning `user32`/`gdi32` i emas

Wine 9 da `user32.dll` va `gdi32.dll` deyarli hamma ishni `win32u.dll`
ga beradi, `win32u.dll` esa ~1300 ta `NtUser*`/`NtGdi*` funksiyasini
`syscall` instruksiyasi bilan Wine'ning Unix tomoniga (`win32u.so`:
oyna menejeri, GDI chizish, X11 drayveri) yuboradi va
`KUSER_SHARED_DATA` (0x7ffe0000) ni o'qiydi. Ularni ishlatish — shu Unix
tomonni butunlay qayta yozish demakdir. Shuning uchun GUI uchun o'z
`user32`/`gdi32` imiz yoziladi (9.2), C runtime esa Wine'niki.

## 9.1 UCRT

- Hozirgi MSVC dasturlari C runtime'ni `api-ms-win-crt-*-l1-1-0.dll`
  nomlari orqali import qiladi. Windows bu "API set" nomlarini schema
  orqali haqiqiy DLL'ga bog'laydi; NovaOS loader'i ham:
  `api-ms-win-crt-*` → `ucrtbase.dll`, `api-ms-win-core-*`/`ext-ms-win-*`
  → `kernel32.dll`.
- Wine 9.0 ning `ucrtbase.dll` i (host'dan, ISO'ga nusxalanadi) bizning
  ntdll/kernel32 ustida o'zgarishsiz ishladi: 8.5d dagi kernel32 ishi
  yetarli bo'ldi (29 ta import hali stub).
- `winucrt.exe`: MSVC CRT'ning startup ketma-ketligi
  (`_set_app_type`, `_configure_narrow_argv`,
  `_initialize_narrow_environment`, `__p___argc/argv`), `printf`/`sprintf`
  UCRT'dagidek `__stdio_common_vfprintf/vsprintf` orqali, heap, `qsort`,
  `strtod`, libm, `rand`, `_time64`, `_errno`, `_crt_atexit` — 10/10 va
  atexit handler ishladi. KVM va TCG.
