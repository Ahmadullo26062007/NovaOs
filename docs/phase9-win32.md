# Phase 9 — Windows ilovalari (Wine DLL'lari va GUI)

| Qadam | Holat |
|---|---|
| 9.1 Wine'ning `ucrtbase.dll` i (UCRT) + API set nomlari | ✅ |
| 9.2 GUI: o'z `user32.dll` / `gdi32.dll` (NovaOS oyna API'si ustida) | ✅ |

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

## 9.2 GUI: `user32.dll` va `gdi32.dll`

Ikkalasi ham haqiqiy PE DLL (`userspace/windll/user32.c`, `gdi32.c`).
`winrun` dagi ichki `MessageBoxA` olib tashlandi — u endi user32'ning
oddiy oynasi.

### gdi32

DC'lar 32-bitli piksel yuzasiga chizadi: oyna buferi (user32
`NovaGdiCreateSurfaceDC` bilan yaratadi) yoki memory DC'ga tanlangan
bitmap. Obyektlar: solid brush, solid pen (qalinlik bilan), shrift
(Terminus 8x16 — kernel'ning o'sha fayli; balandligi ≥ 24 bo'lsa ×2),
bitmap, stock obyektlar. Funksiyalar: `SelectObject`, `DeleteObject`,
`SetTextColor/SetBkColor/SetBkMode`, `TextOutA/W`,
`GetTextExtentPoint32`, `GetTextMetrics`, `Rectangle`, `Ellipse`,
`MoveToEx/LineTo`, `Polyline`, `SetPixel/GetPixel`, `PatBlt`, `BitBlt`,
`CreateCompatibleDC/Bitmap`, `GetDeviceCaps`.

### user32

- Oyna klasslari (`RegisterClass(Ex)A/W`), `CreateWindowExA/W`:
  top-level oyna = NovaOS oynasi (o'lcham Windows 10 ramkasini o'z ichiga
  oladi: client = kenglik − 16, balandlik − 39; `AdjustWindowRect` mos),
  child oyna = ota-oyna buferidagi to'rtburchak.
- Xabarlar: `GetMessage`, `PeekMessage`, `DispatchMessage`,
  `SendMessage`, `PostMessage`, `PostQuitMessage`; NovaOS hodisalari →
  `WM_KEYDOWN/WM_CHAR/WM_KEYUP` (fokusdagi oynaga), `WM_MOUSEMOVE`,
  `WM_LBUTTONDOWN/UP` (child'larga hit-test, capture), `WM_CLOSE`;
  `WM_PAINT` (navbat bo'sh bo'lganda, ota-oyna avval), `WM_TIMER`
  (`SetTimer/KillTimer`, TIMERPROC ham).
- `BeginPaint/EndPaint`, `InvalidateRect`, `UpdateWindow`,
  `GetDC/ReleaseDC`, `FillRect`, `FrameRect`, `DrawTextA/W`, tizim
  ranglari, `SetFocus`, `Get/SetWindowLongPtr`, `Get/SetWindowText`,
  `GetDlgItem`, `DestroyWindow`, `DefWindowProc`.
- Boshqaruv elementlari: `BUTTON` (sichqoncha va klaviatura: bo'shliq/Enter
  → `WM_COMMAND BN_CLICKED`), `STATIC`. `MessageBoxA/W` — modal oyna.

### Test — `wingui.exe` (`tools/test-win32.sh`)

Oyna klassi, `WM_CREATE` da tugma va label, `WM_PAINT` da GDI (to'rtburchak,
ellips, qalin chiziq, oddiy va katta matn), `GetPixel` bilan o'qib
tekshirish, 50 ms timer, klaviatura: `b` tugmani fokuslaydi, bo'shliq uni
bosadi (label "clicks: 1"), `m` modal MessageBox (Enter bilan yopiladi), `q`
— `PostQuitMessage(7)`. Test ekran rasmini oladi va ranglarni sanaydi
(yashil ~15000, pushti ~14000, ko'k ~4000 piksel) — chizilgan narsa
haqiqatan ekranda. KVM va TCG.

Topilgan xato: chiqish ikki `write` bilan yozilardi va kernel log qatori
o'rtasiga tushardi — bitta `write` ga o'tkazildi.

### Cheklovlar

Bitta GUI thread; oyna joyini kompozitor tanlaydi (`CreateWindow` ning
x, y si e'tiborsiz, `GetWindowRect` joyni bilmaydi); `TranslateMessage`
hech narsa qilmaydi (NovaOS belgini o'zi beradi); maxsus tugmalar (strelkalar,
F1…) yo'q; menyular, resurslardan dialoglar, scroll bar, edit control,
clipboard, region/path, boshqa shriftlar va ROP'lar yo'q; sichqoncha
yo'li testda faqat kod darajasida (QEMU'ning nisbiy sichqonchasi bilan
aniq nuqtaga bosish ishonchsiz).
