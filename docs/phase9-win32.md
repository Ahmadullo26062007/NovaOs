# Phase 9 — Windows ilovalari (Wine DLL'lari va GUI)

| Qadam | Holat |
|---|---|
| 9.1 Wine'ning `ucrtbase.dll` i (UCRT) + API set nomlari | ✅ |
| 9.2 GUI: o'z `user32.dll` / `gdi32.dll` (NovaOS oyna API'si ustida) | ✅ |
| 9.3 Maxsus tugmalar, `EDIT` control, menyular | ✅ |
| 9.4 Resurslar: `LoadString`, `FindResource`, dialoglar (`DialogBox`) | ✅ |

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
hech narsa qilmaydi (NovaOS belgini o'zi beradi); scroll bar, clipboard, region/path, boshqa shriftlar va ROP'lar yo'q; sichqoncha
yo'li testda faqat kod darajasida (QEMU'ning nisbiy sichqonchasi bilan
aniq nuqtaga bosish ishonchsiz).

## 9.3 Maxsus tugmalar, `EDIT`, menyular

### Kernel: klaviatura

PS/2 drayveri endi `E0` prefiksli kulrang tugmalarni (strelkalar,
Home/End, Delete, PgUp/PgDn, Insert, keypad Enter) va F1–F12 ni, USB HID
drayveri esa mos usage kodlarini ham uzatadi. Ular umumiy belgi
navbatiga ≥ 0x80 kodlar bilan kiradi (`KEY_UP` … `KEY_F1+n`,
`nova/keyboard.h`), Esc (27) ham endi tashlanmaydi. Shell ularni
e'tiborsiz qoldiradi; foydalanuvchi oynalari ularni `EV_KEY` da oladi.

### user32

- Maxsus tugmalar → `VK_UP/DOWN/LEFT/RIGHT/HOME/END/DELETE/PRIOR/NEXT/
  INSERT/F1…F12`, faqat `WM_KEYDOWN/WM_KEYUP` (Windows'dagidek `WM_CHAR`
  siz).
- `EDIT` control: bir qatorli (gorizontal scroll) va `ES_MULTILINE`
  (`\r\n` qatorlar, vertikal scroll, Up/Down ustunni saqlaydi); caret,
  Backspace/Delete, strelkalar, Home/End, sichqoncha bilan caret,
  `EN_CHANGE`, `WM_SETTEXT/GETTEXT`, `EM_GETSEL/SETSEL/REPLACESEL/
  LIMITTEXT`. `SetWindowText`/`GetWindowText` endi xabar orqali
  (Windows'dagidek), shuning uchun EDIT o'z buferini beradi. Tanlash
  (selection) yo'q.
- Menyular: `CreateMenu`, `CreatePopupMenu`, `AppendMenuA/W` (string,
  popup, separator, grayed, checked), `SetMenu`, `GetMenu`, `GetSubMenu`,
  `EnableMenuItem`, `CheckMenuItem`, `DrawMenuBar`, `DestroyMenu`. Menyu
  qatori oyna buferining yuqorisidagi 20 px — client maydon undan
  pastda boshlanadi. F10 ochadi, strelkalar yuradi (separator va grayed
  o'tkazib yuboriladi), Enter tanlaydi, Esc yopadi; sichqoncha bilan ham.
  `WM_INITMENU`, `WM_INITMENUPOPUP`, tanlov → `WM_COMMAND(id)`.

### Test — `winedit.exe`

Haqiqiy tugma bosishlar bilan: bir qatorli EDIT'da `nova 9`, ← ←, `x`,
Home, `-`, End, Backspace, ←, Delete → `-novax`; ko'p qatorlida `ab`,
Enter, `cd`, ↑, ←, `x`, ↓, End, `e` → `axb\r\ncde`; F10 → File/Hello;
F10 → → ↓ (grayed o'tkaziladi) → Check; F10 ← → About; F10 Esc, F10 ↓
Enter → Exit. Ochiq menyuning ekran rasmi tekshiriladi (ajratilgan
element rangi ~1600 piksel). Birinchi urinishda o'tdi; KVM va TCG.

### Cheklovlar

Alt bilan tezkor tugmalar (`&File` → Alt+F) va accelerator jadvallari
yo'q (klaviatura drayveri Alt/Ctrl kombinatsiyalarini hali uzatmaydi);
EDIT'da tanlash, clipboard, undo yo'q.

## 9.4 Resurslar va dialoglar

- Build: `userspace/win32/<nom>.rc` → `llvm-rc` → `.res` → lld-link exe'ga
  qo'shadi.
- kernel32: `FindResource(Ex)A/W` (resurs katalogi: tur → nom → birinchi
  til; nom raqam, `"#123"` yoki katta-kichik harfga befarq satr),
  `LoadResource`, `LockResource`, `SizeofResource`, `FreeResource`.
- user32: `LoadStringA/W` (16 tadan satr bloklari; `buf_len == 0` da
  ko'rsatkich qaytaradi), dialoglar `DIALOG` va `DIALOGEX` shablonlaridan:
  `DialogBoxParamA/W`, `DialogBoxIndirectParamA`, `CreateDialogParamA/W`,
  `CreateDialogIndirectParamA`, `EndDialog`, `IsDialogMessageA/W` (Tab —
  keyingi `WS_TABSTOP` element, Enter — fokusdagi push button yoki default
  button, Esc — `IDCANCEL`, `ES_WANTRETURN` hurmat qilinadi),
  `Get/SetDlgItemText`, `Get/SetDlgItemInt`, `SendDlgItemMessage`,
  `CheckDlgButton`, `IsDlgButtonChecked`, `MapDialogRect`,
  `GetDialogBaseUnits`. Dialog birliklari: shrift 8x16 bo'lgani uchun
  1 birlik = 2 piksel. Boshqaruv elementlari: BUTTON (push, default push —
  ikki qavat ramka, `BS_(AUTO)CHECKBOX` — `BM_GET/SETCHECK`), EDIT, STATIC;
  boshqalari (ListBox, ComboBox, ScrollBar) hozircha STATIC sifatida
  ko'rsatiladi va log yoziladi.

### Test — `windlg.exe` (`windlg.rc`)

String table (1 va 17 — ikki blok), yo'q satr, `LoadStringW` ko'rsatkich
shakli, RCDATA (`FindResource/LoadResource/SizeofResource`), yo'q resurs →
1814; dialog: `WM_INITDIALOG` (lParam 42, `SetDlgItemText`), klaviatura
bilan: End, `os`, Tab, `33`, Tab, bo'shliq (check box), Enter (default OK) →
`DialogBoxParamA` 77 qaytaradi, matn `novaos`, `GetDlgItemInt` 33, check box
belgilangan; ikkinchi dialog Esc → `IDCANCEL`. 12/12, birinchi urinishda;
ekran rasmi ham ko'rib chiqildi. KVM va TCG.

### Cheklovlar

Dialog shrifti e'tiborsiz (har doim 8x16); `DWLP_MSGRESULT` yo'q; dialog
menyulari, ikonlar/kursorlar/bitmap resurslari (`LoadIcon/LoadBitmap`
haqiqiy rasm bilan) yo'q; ListBox/ComboBox/ScrollBar elementlari yo'q;
Shift+Tab yo'q (klaviatura drayveri Shift+Tab ni alohida bermaydi).
