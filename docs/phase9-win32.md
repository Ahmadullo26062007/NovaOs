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

## 9.5 mingw-w64 bilan yig'ilgan dasturlar

Endi NovaOS'da Windows uchun boshqa toolchain — Debian'ning `mingw-w64` GCC 13 si —
bilan yig'ilgan dasturlar ham ishlaydi. Ularni yig'ish uchun oddiy buyruq ishlatiladi
(`x86_64-w64-mingw32-gcc`/`g++`) va NovaOS'ga xos hech narsa qo'shilmaydi.
Bu dasturlar quyidagilarni ishlatadi:

- mingw'ning o'z start-up kodi (`mainCRTStartup`/`WinMainCRTStartup`, TLS callback'lar, pseudo-relocation);
- Wine'ning `msvcrt.dll` i;
- C++ uchun `-static` bilan ichiga qo'shilgan `libstdc++` va `libgcc`.

Makefile: `userspace/mingw/*.c|*.cpp` → `build/apps/<nom>.exe`. Agar mingw o'rnatilmagan
bo'lsa, bu dasturlar yig'ilmaydi va test ularni `skip` qiladi.

### Yangi qismlar

**Kernel**
- `SYS_VMQUERY` (34): manzildan boshlab bir xil holatdagi sahifalar ketma-ketligini qaytaradi
  (`struct nova_vmregion`). Ma'lumot `vmm_space_query()` orqali page table'dan o'qiladi.
- Shell: `run x.exe a b` — argumentlar endi `winrun` ga uzatiladi. Ular dasturning
  buyruq qatoriga tushadi (`GetCommandLine`, `argv`).

**ntdll**
- `NtQueryVirtualMemory`: `MEM_IMAGE`/`MEM_PRIVATE`/`MEM_FREE`, `AllocationBase`.
- `NtProtectVirtualMemory`: eski himoyani qaytaradi. W^X sababli `PAGE_EXECUTE_READWRITE`
  `PAGE_READWRITE` ga aylanadi.
- SRW lock'lar (`RtlAcquireSRWLock*` va boshqalar) va condition variable'lar
  (`RtlSleepConditionVariableCS/SRW`, `RtlWake(All)ConditionVariable`) — futex ustida.
- Event, mutex va semaphore obyektlari: `NtCreateEvent/Mutant/Semaphore`, `NtSet/ResetEvent`,
  `NtReleaseMutant/Semaphore`.
- `NtWaitForMultipleObjects` (all/any).
- `NtQueryInformationThread` yangi thread'ning id'sini darhol qaytaradi. Oldin u TEB hali
  to'ldirilmagan bo'lsa 0 qaytarishi mumkin edi.

**kernel32**
- Xotira: `VirtualQuery`, `VirtualProtect`, `Local*`/`Global*`.
- Thread'lar va kutish: `GetThreadId`, `SleepConditionVariableCS/SRW`, `WaitForMultipleObjects(Ex)`,
  `WaitForSingleObjectEx`.
- Sinxronizatsiya obyektlari: `CreateEvent(Ex)A/W`, `Set/ResetEvent`, `CreateMutexA/W`, `ReleaseMutex`,
  `CreateSemaphore(Ex)A/W`, `ReleaseSemaphore`.
- Matn: `IsDBCSLeadByte(Ex)`, `FormatMessageA/W` (tizim xabarlari jadvali, `%1`, `%2!d!`,
  `%n`, `ALLOCATE_BUFFER`, `ARGUMENT_ARRAY`).
- Forward eksportlar ntdll'ga: SRW lock'lar va condition variable'lar.

**user32**
- `CreateWindowEx` top-level oyna uchun `hMenu` ni menyu qatori sifatida o'rnatadi.

### Testlar (`tools/test-win32.sh`)

| Dastur | Nimani tekshiradi | Natija |
|---|---|---|
| `mgcrt.exe alpha 42` (C) | `argv`; pseudo-relocation (`_sys_nerr`); `printf`/matematika; `FormatMessage`; o'z `.exe` faylini `fopen`; `VirtualQuery`/`VirtualProtect`; `LocalAlloc`; `_beginthreadex` va critical section; producer/consumer (condition variable'lar); SRW lock (yozuvchi va o'quvchilar); event, semaphore va rekursiv mutex 3 thread bilan; `WaitForMultipleObjects` (all/any) | 27/27 |
| `mgcpp.exe` (C++, `-static`) | exception'lar: 6 kadr orqali, destructor'lar bilan; `std::out_of_range`, ichma-ich throw, `catch (...)`, `unique_ptr`. GCC'ning SEH unwinder'i NovaOS'ning `RtlUnwindEx`/`RtlVirtualUnwind` ustida ishlaydi. Shuningdek `std::map`, `std::sort`, `ostringstream` | 9/9 |
| `mggui.exe` (`-mwindows`, `WinMain`) | `RegisterClassEx`, menyuli oyna, BUTTON va EDIT, timer, GDI (`FillRect`, `Ellipse`, `TextOut`). Klaviatura: bo'shliq tugmani 2 marta bosadi, F10 + Enter → File > Exit, chiqish kodi 2. Ekran rasmida rang piksellari sanaladi | o'tdi |

Hammasi KVM'da (4 marta) va TCG'da o'tdi.

### Topilgan va tuzatilgan xatolar

- **`CreateEvent`/`CreateMutex`/`CreateSemaphore` doim NULL qaytarardi.** Sabab:
  `created(NtCreateEvent(&h, ...), h)` chaqiruvida argumentlar tartibi aniqlanmagan,
  shuning uchun `h` Nt chaqiruvidan oldin o'qilgan. Tuzatish: `h` ko'rsatkich orqali uzatiladi.
- **`FormatMessage` doim xato berardi.** Sabab: bufer `RtlReAllocateHeap(NULL)` bilan
  ochilardi, Windows'da ham bu xato. Tuzatish: birinchi marta `RtlAllocateHeap` ishlatiladi.
- **`GetThreadId` ba'zida 0 qaytarardi.** Sabab: poyga — yangi thread o'z TEB'idagi id'ni
  hali yozmagan bo'lardi.
- **Log qatorlari kernel log'i bilan aralashib ketardi.** Sabab: mingw'ning `printf` i belgilarni
  birma-bir `fputc` qiladi, buferlanmagan konsolda esa bu har bir belgi uchun alohida
  `write` degani. Bu xato emas, Windows'da ham shunday. Tuzatish: test dasturlari
  `setvbuf(_IOFBF)` + `fflush` ishlatadi.

### Cheklovlar

- **Obyekt nomlari:** e'tiborga olinadi, lekin bo'lishilmaydi. Har bir `Create*` yangi obyekt
  yaratadi va `ERROR_ALREADY_EXISTS` hech qachon qaytmaydi.
- **Thread'ni kutish:** bir nechta obyektga kutishda ular orasida thread bo'lsa, holat
  5 ms'da bir tekshiriladi.
- **Mutex:** abandoned holati yo'q.
- **Absolute timeout:** yo'q (RTC yo'q).
- **SRW lock:** adolatsiz — o'quvchilar yozuvchini kuttirib qo'yishi mumkin.
- **`FormatMessage`:** `FROM_HMODULE` (message table) yo'q.
- **`PAGE_EXECUTE_READWRITE`:** `RW` beradi, sahifa execute huquqini yo'qotadi.
- **`std::thread`:** yo'q — Debian'ning `-win32` thread modelida u yo'q. Posix varianti
  winpthreads bilan sinalmagan.

## 9.6 Ctrl/Alt/Shift: accelerator'lar, mnemonic'lar, Alt+F4

### Kernel: modifikatorlar
- Klaviatura buferi endi 16 bitli: belgi yoki `KEY_*` kodi va `KEYMOD_SHIFT` (0x100),
  `KEYMOD_CTRL` (0x200), `KEYMOD_ALT` (0x400) bitlari.
- PS/2 drayveri chap va o'ng Alt'ni (`0x38` / `E0 38`), USB HID esa modifikator baytini o'qiydi.
- Ctrl yoki Alt bosilganda tugmaning shiftsiz belgisi beriladi (`'s' | CTRL | SHIFT`). Oldin
  Ctrl kombinatsiyalari tashlab yuborilardi.
- `keyboard_getchar` (shell) Ctrl/Alt'li tugmalarni o'tkazib yuboradi; yangi
  `keyboard_getkey` hammasini beradi.
- Oyna menejeri `on_key(window, uint16_t key)` orqali kalitni to'liq uzatadi, `EV_KEY.data`
  ham shu qiymatni oladi.

### user32
- **Windows tartibi:** NovaOS kaliti Windows'dagi xabarlar ketma-ketligiga aylanadi:
  modifikator `WM_KEYDOWN`'lari (`VK_SHIFT`/`VK_CONTROL`, Alt uchun `WM_SYSKEYDOWN VK_MENU`)
  → `WM_KEYDOWN` (Alt bilan `WM_SYSKEYDOWN`, lParam'ning 29-biti) → `WM_KEYUP` → modifikatorlar
  qo'yib yuboriladi. VK kodlari, shu jumladan `VK_OEM_*` (US joylashuvi) to'g'ri beriladi.
- **`TranslateMessage` endi haqiqiy.** `WM_CHAR`/`WM_SYSCHAR` ni key-down'dan yasaydi va
  navbatning boshiga qo'yadi: `KEYDOWN, CHAR, KEYUP`. Belgi lParam'ning 16–23-bitlarida
  (Windows'da bu joyda scan code bo'ladi). Ctrl+harf → 1..26 boshqaruv belgilari, xuddi
  Windows'dagidek. Accelerator ushlab qolgan tugma `WM_CHAR` bermaydi.
- **Tugma holati:** `GetKeyState`, `GetAsyncKeyState`, `GetKeyboardState` — dastur olgan
  xabarlar bo'yicha.
- **Accelerator'lar:** `LoadAcceleratorsA/W` (`RT_ACCELERATOR`), `CreateAcceleratorTableA/W`,
  `CopyAcceleratorTableA/W`, `DestroyAcceleratorTable`, `TranslateAcceleratorA/W`.
  - `VIRTKEY` + `SHIFT`/`CONTROL`/`ALT` yozuvlari `WM_(SYS)KEYDOWN` bilan, belgili yozuvlar
    (`"^N"`) `WM_(SYS)CHAR` bilan solishtiriladi.
  - `WM_COMMAND` ning yuqori so'zi 1 bo'ladi. Avval `WM_INITMENU` yuboriladi.
  - Menyuda grayed bo'lgan buyruq bajarilmaydi.
- **Menyular:**
  - **Mnemonic'lar:** `&` dan keyingi harf tagiga chiziladi, `&&` oddiy `&` bo'ladi. Alt+harf
    (`WM_SYSCHAR` → `DefWindowProc` → `WM_SYSCOMMAND SC_KEYMENU`) o'sha menyuni ochadi. Ochiq
    menyuda harf bosilsa, o'sha band tanlanadi.
  - Tab'dan keyingi matn (`"&New\tCtrl+N"`) o'ng tomonga tekislanadi.
  - `LoadMenuA/W`, `LoadMenuIndirectA/W`: `MENU` va `MENUEX` shablonlari.
  - Klassning `lpszMenuName` menyusi avtomatik yuklanadi.
- **Alt+F4:** `WM_SYSKEYDOWN` → `WM_SYSCOMMAND SC_CLOSE` → `WM_CLOSE`.
- **Dialoglar:** `IsDialogMessage` endi `WM_KEYDOWN` darajasida ishlaydi:
  - Tab va Shift+Tab — keyingi/oldingi tab stop;
  - Enter, Esc;
  - Alt+harf — mnemonic: tugma bosiladi, `"&Name:"` label esa keyingi maydonga fokus beradi;
  - qolgan xabarlar `TranslateMessage` + dispatch qilinadi.
- **Matn chizish:** `DrawText` endi `&` prefikslarini qayta ishlaydi: `DT_NOPREFIX`,
  STATIC'da `SS_NOPREFIX`. MessageBox matnida `SS_NOPREFIX` ishlatiladi.

**Muvofiqlik:** `winedit.exe` loop'iga `TranslateMessage` qo'shildi. Haqiqiy Windows
dasturlarida u har doim bor, ilgari esa NovaOS uni talab qilmasdi.

### Test — `winaccel.exe` (`winaccel.rc`)

Hamma kiritish QEMU `sendkey` bilan bo'ladi (KVM va TCG), 20/20.

| Tugmalar | Kutilgan natija |
|---|---|
| Ctrl+N (`"^N"`) | buyruq bajariladi |
| Ctrl+Shift+S, F5 | buyruq bajariladi |
| Ctrl+D | grayed band — bajarilmaydi |
| Ctrl+K | `GetKeyState` to'g'ri natija beradi |
| Alt+Q | buyruq bajariladi |
| Shift+A, b | matn `Ab` |
| Alt+F, keyin `n` | File menyusidan New tanlanadi |
| Alt+E, keyin `o` | dialog ochiladi |

Dialog ichida:
- `ab`, Tab, `7`, Shift+Tab, `c` → Name `abc`;
- Alt+V → check box belgilanadi;
- Alt+A, `1` → Age `71`;
- Enter → dialog yopiladi.

Keyin Alt+F4 oynani yopadi. Boshqaruv belgilari `WM_CHAR` sifatida o'tib ketmadi.

Ekran rasmida tekshirildi:
- Alt+F bilan ochilgan menyu: mnemonic'lar tagiga chizilgan, shortcut'lar o'ngda.
- Dialog: `Name`, `Age` va `Verbose` mnemonic'lari tagiga chizilgan.

### Cheklovlar
- **Alt'ning o'zi:** bosib qo'yib yuborilganda menyu faollashmaydi — F10 yoki Alt+harf ishlatiladi.
- **Tizim menyusi:** yo'q (Alt+Space).
- **Klaviatura joylashuvi:** faqat US. AltGr belgilari yo'q.
- **Caps Lock:** `GetKeyState` uning toggle bitini bermaydi.
- **Shell (terminal):** Ctrl+C va boshqa Ctrl kombinatsiyalari hali yo'q.
- **EDIT:** Ctrl+strelka (so'z bo'yicha yurish), tanlash va clipboard yo'q.

## 9.7 LISTBOX, COMBOBOX, SCROLLBAR, ikki marta bosish

### user32

**Scroll bar'lar.** Uch xil scroll bar bitta chizish va bosishni aniqlash kodidan foydalanadi:
- `SCROLLBAR` boshqaruv elementi (`SB_CTL`, `SBS_VERT`/gorizontal);
- top-level oynaning `WS_VSCROLL`/`WS_HSCROLL` bar'lari. Ular Windows'dagidek client area'dan
  tashqarida turadi, shuning uchun client 16 px kichrayadi;
- LISTBOX'ning o'z ichidagi bar'i.

Ishlashi:
- **Bosish:** strelkalar `SB_LINEUP`/`SB_LINEDOWN`, track `SB_PAGEUP`/`SB_PAGEDOWN` beradi.
- **Thumb'ni sudrash:** harakatda `SB_THUMBTRACK`, qo'yib yuborganda `SB_THUMBPOSITION`,
  oxirida `SB_ENDSCROLL`.
- **Klaviatura** (fokusdagi `SCROLLBAR`): strelkalar, PgUp/PgDn, Home/End.
- **Pozitsiya:** Windows'dagidek bar faqat xabar beradi, pozitsiyani dastur o'zgartiradi.
  API: `Set/GetScrollInfo`, `Set/GetScrollPos`, `Set/GetScrollRange`, `ShowScrollBar`,
  `EnableScrollBar`.

**LISTBOX.**
- Elementlar: `LB_ADD/INSERT/DELETESTRING`, `RESETCONTENT`, `GET/SETCURSEL`,
  `GETTEXT(LEN)`, `GETCOUNT`, `FINDSTRING(EXACT)`, `SELECTSTRING`, `GET/SETITEMDATA`,
  `GET/SETTOPINDEX`, `GETITEMHEIGHT`.
- `LBS_SORT` — katta-kichik harfga befarq tartiblaydi.
- `LBS_NOTIFY` — `LBN_SELCHANGE` va `LBN_DBLCLK` xabarlarini yuboradi.
- `WS_VSCROLL` — ichki bar bilan.
- Klaviatura: strelkalar, Home/End, PgUp/PgDn; harf bosilsa, shu harf bilan boshlanadigan
  keyingi element tanlanadi.

**COMBOBOX** (`CBS_DROPDOWNLIST`, `CBS_DROPDOWN`).
- **Balandlik:** oyna bir qator (24 px) balandlikda. CreateWindow yoki dialog shablonidagi
  balandlikning qolgan qismi ochiladigan ro'yxatga ketadi (Windows'dagi ma'no).
- **Ro'yxat:** ochiq menyu kabi hamma narsaning ustidan chiziladi. Pastda joy bo'lmasa,
  yuqoriga ochiladi.
- **Klaviatura:** F4 yoki Alt+↓ ochadi; ↑/↓ yuradi; Enter tanlaydi; Esc bekor qiladi; harf
  bo'yicha qidiradi; yopiq holatda ↑/↓ tanlovni o'zgartiradi. Ochiq ro'yxat dialogda
  `WM_GETDLGCODE` → `DLGC_WANTALLKEYS` qaytaradi, shuning uchun Enter/Esc dialogni
  yopmaydi.
- **`CBS_DROPDOWN`:** tahrirlanadigan matn (`CBN_EDITCHANGE`).
- **Xabarlar:** `CB_*` xabarlari `LB_*` ga mos keladi; `CB_SHOWDROPDOWN`,
  `CB_GETDROPPEDSTATE`; `CBN_SELCHANGE/DROPDOWN/CLOSEUP/SELENDOK/SELENDCANCEL`.

**Ikki marta bosish.** 500 ms ichida va 5 px yaqinlikda ikkinchi bosish, agar oyna klassida
`CS_DBLCLKS` bo'lsa, `WM_LBUTTONDBLCLK` beradi. Klass `style` endi saqlanadi.

**Dialog shablonlari:** `0x83` LISTBOX, `0x84` SCROLLBAR va `0x85` COMBOBOX atomlari
qo'llanadi.

### Kernel
- USB klaviatura Esc tugmasini (HID usage `0x29`) yo'qotar edi — tuzatildi.

### Test vositalari
- `tools/qemu-test.sh` da `mouse_button` buyruqlari endi `sendkey` kabi tez yuboriladi.
  Oldin har buyruqdan keyin 0,3 s pauza bor edi, shuning uchun ikki marta bosish
  500 ms'ga sig'masdi.

### Test — `winlist.exe` (`winlist.rc`)

`tools/test-win32.sh` ichidagi ikkinchi boot'da ishlaydi: USB sichqoncha va klaviatura bilan,
`winlist` birinchi oyna bo'lgani uchun koordinatalar ma'lum. 28/28, ekran rasmida ochiq
combo ro'yxati tekshirildi.

| Qism | Natija |
|---|---|
| Tartiblangan ro'yxat | apple … plum |
| Item data | 333 |
| `FINDSTRINGEXACT` | 8 |
| Oyna scroll bar'i sichqoncha bilan | pastki strelka → 1, track → 11, thumb'ni sudrash → `THUMBPOSITION` |
| List box'da ikki marta bosish | `LBN_DBLCLK` (banana) → shablondan dialog ochiladi |
| Dialog: list box va combo klaviatura bilan | green / blue |
| Combo sichqoncha bilan | ochiladi, `huge` tanlanadi |
| Shift+Tab bilan list box'ga qaytish | ↓, End, `m` → mango |
| Combo: ↑ | large |
| Combo: F4, ↓, Enter | `SELENDOK` → huge |
| Combo: Alt+↓, Esc | `SELENDCANCEL` |
| Tahrirlanadigan combo | `xy` yoziladi, ↓ → alpha |
| `SCROLLBAR` boshqaruv elementi | → `LINEDOWN` 1, End → `BOTTOM` 50 |

### Cheklovlar
- **List box:** ko'p tanlov (`LBS_MULTIPLESEL`/`EXTENDEDSEL`), owner-draw va ko'p ustunli
  rejim yo'q.
- **Combo box:** `CBS_SIMPLE` `CBS_DROPDOWN` kabi chiziladi. Tahrir matnida caret faqat
  oxirida turadi, tanlash yo'q.
- **`WS_VSCROLL`/`WS_HSCROLL`:** faqat top-level oyna va LISTBOX'da ishlaydi. Boshqa child
  oynalarda bar chizilmaydi.
- **Sichqoncha g'ildiragi:** yo'q, kernel g'ildirak hodisalarini bermaydi.

## 9.8 Haqiqiy dasturlar: Lua 5.4 va SQLite 3

Ikki mashhur ochiq kodli dastur Windows uchun mingw-w64 bilan yig'ildi va NovaOS'da
o'zgarishsiz ishlaydi:

| Dastur | Versiya | Litsenziya | Ichida |
|---|---|---|---|
| `lua.exe` | Lua 5.4.7 | MIT | interpretator |
| `sqlite3.exe` | SQLite 3.47.2 | public domain | ma'lumotlar bazasi shell'i |

Manbalar `tools/fetch-win-ports.sh` orqali SHA-256 bo'yicha qotirilgan holda
`third_party/` ga yuklanadi. Ular repozitoriyaga kirmaydi va o'zgartirilmaydi. Makefile
ularni o'zi chaqiradi.

### Ularga kerak bo'lgan va qo'shilgan qismlar

**Kernel**
- `SYS_RENAME` (36):
  - VFS'da `vfs_rename`, FAT32'da `f_rename`;
  - yangi yozuv eskisi o'chirilishidan oldin yoziladi;
  - mavjud fayl almashtiriladi;
  - papka boshqa papkaga ko'chsa, uning `..` yozuvi tuzatiladi;
  - papkani o'z ichiga ko'chirish rad etiladi;
  - ochiq handle'lar yangi joyga ergashadi.
- `SYS_FTRUNCATE` (37): `vfs_truncate`, FAT32'da `f_truncate`. Kichraytirishda
  cluster'lar bo'shatiladi, kattalashtirishda nollar qo'shiladi.
- **FAT32: bir faylning bir nechta ochiq handle'i.** Bu oldindan bor xato edi: ochiq
  handle'lar endi ro'yxatda turadi va hajm/birinchi cluster o'zgarsa, hammasi
  yangilanadi. Oldin ikkinchi handle eskirgan hajmni yozib yuborardi.
- `SYS_CPUCOUNT` (35) — `GetSystemInfo` uchun.

**ntdll / kernel32**
- `ReadFile`/`WriteFile` `OVERLAPPED` bilan: offset bo'yicha sinxron I/O. Natija
  OVERLAPPED'ga yoziladi, event set qilinadi. SQLite fayl offset'ini shu yo'l bilan beradi.
- `SetEndOfFile` endi haqiqatan kesadi va kattalashtiradi
  (`FileEndOfFileInformation`).
- `MoveFileA/W`, `MoveFileExA/W`: rename, `MOVEFILE_REPLACE_EXISTING`. Ikki xil disk
  orasida → `ERROR_NOT_SAME_DEVICE`.
- **Joriy papka:** `SetCurrentDirectoryA/W`, `GetCurrentDirectory`. Nisbiy yo'llar,
  `.` va `..` ntdll'da va `GetFullPathName` da hal qilinadi.
- **File mapping:** `CreateFileMappingA/W`, `MapViewOfFile(Ex)`, `UnmapViewOfFile`,
  `FlushViewOfFile` (`NtCreateSection` / `NtMapViewOfSection`).
  - Faylning view'i — xususiy nusxa: `Flush`/`Unmap` qilinganda faylga qayta yoziladi.
  - Pagefile mapping — barcha view'lar uchun umumiy xotira.
  - SQLite'ning WAL `-shm` fayli shu bilan ishlaydi.
- **Boshqalar:** `GetSystemInfo`, `GetNativeSystemInfo`, `GetDiskFreeSpaceA/W`,
  `GetTempPathW`, `AreFileApisANSI`, `OutputDebugStringA/W` (stderr'ga),
  `GetConsoleScreenBufferInfo`, `SetConsoleTextAttribute`, `LockFileEx`/`UnlockFileEx`,
  `SetFileTime` — oxirgi uchtasi cheklovlar bo'limiga qarang.

### Test (`tools/test-fs.sh`, FAT disk bilan)

**Lua** — `run lua.exe /apps/lua-test.lua alpha`, 19/19:
- `arg`, `string.format`, butun va kasr sonlar, pattern'lar, `table.sort`;
- closure'lar, coroutine'lar, `pcall` + xato obyekti, metatable'lar, `utf8`, `string.pack`;
- GC 100 000 jadvalni bo'shatadi;
- fayl operatsiyalari: `io.open` bilan yozish va o'qish (5000 baytli qator), append +
  `io.lines`, `os.rename`, `os.remove`;
- `fib(24)`.

**SQLite** — `run sqlite3.exe -init /apps/sqltest.sql /disk0/TEST.DB`:
- jadvallar; recursive CTE bilan 5000 qator, indeks; yig'indi 41679167500;
- tranzaksiya va `ROLLBACK` — journal faylidan tiklanadi, fayl kesiladi;
- `printf`, `avg`, `json_object`, `integrity_check`.

Ikkinchi ishga tushirish (`sqltest2.sql`):
- bazani qayta ochadi;
- WAL rejimiga o'tadi (`-shm` file mapping), qator qo'shadi, checkpoint qiladi va
  `DELETE` rejimiga qaytadi.

**Host'da tekshiruv:**
- Python'ning `sqlite3` moduli `TEST.DB` ni o'qiydi: 4 qator, yig'indi, integrity `ok`,
  journal rejimi `delete`.
- Journal yoki WAL fayli qolmagan.
- `fsck.fat` xato topmaydi.

**`winfile.exe` ga qo'shilgan tekshiruvlar:**
- `MoveFileExA` (uzun nomga, mavjud faylga — xato, `REPLACE_EXISTING`, papkani boshqa
  papkaga, papkani o'z ichiga — rad);
- `Set/GetCurrentDirectoryA`, nisbiy yo'l va `..`;
- `SetEndOfFile` bilan 20000 → 5000 → 9000 bayt.

Host bularni mtools orqali ko'radi.

### Topilgan va tuzatilgan xatolar
- **USB klaviatura:** Esc tugmasini yo'qotardi (9.7).
- **`MoveFileEx`:** oldin ishlamas edi (`ERROR_NOT_SUPPORTED`) — Lua'ning `os.rename` i
  shundan yiqildi.
- **SQLite "disk I/O error":** bazani ocholmasdi. Sabab: `ReadFile` `OVERLAPPED` ni rad
  etardi. Keyin `ROLLBACK` va WAL ham "disk I/O error" berdi — `SetEndOfFile` fayl
  hajmini o'zgartira olmasdi.
- **Testdagi xato:** birinchi variantda test ikkinchi `sqlite3.exe` ni birinchisi tugashidan
  oldin ishga tushirdi. Bu NovaOS'da fayl qulflari yo'qligini ko'rsatdi (pastga qarang).
  Test endi ketma-ket ishlaydi.

### Cheklovlar
- **Fayl qulflari:** 9.8 da byte-range lock'lar yo'q edi — `LockFile(Ex)` hech narsani qulflamay
  muvaffaqiyat qaytarardi. 9.10 da qo'shildi.
- **File mapping:** kogerent emas. View — nusxa, shuning uchun SQLite'ning `mmap_size`
  (default 0) yoqilsa, eski ma'lumot ko'rinishi mumkin.
- **Fayl vaqtlari:** VFS'da yo'q. `SetFileTime` hech narsa qilmaydi.
- **`GetDiskFreeSpace`:** qat'iy qiymat qaytaradi: 512 baytli sektorlar, 1 GiB bo'sh joy.
- **Konsol:** ranglar yo'q — `SetConsoleTextAttribute` hech narsa qilmaydi. Konsol kiritish
  9.8 da yo'q edi (`sqlite3.exe` interaktiv rejimda darhol EOF olardi) — 9.9 da qo'shildi.
- **Rename:** faqat harflar katta-kichikligi o'zgaradigan rename rad etiladi.
- **Diskni ishlatish:** sqlite3 test'i SATA/AHCI orqali FAT32 disk'da o'tadi; boshqa
  disklarda sinalmagan.

## 9.9 Konsol kiritishi: dasturlar klaviaturadan o'qiydi

Shell'ning yangi `exec <dastur> [argumentlar]` buyrug'i dasturni konsolning **foreground**
dasturi qilib ishga tushiradi. U tugaguncha terminalda bosilgan tugmalar shell'ga emas, unga
boradi; tugagach shell prompt'i qaytadi. `run` avvalgidek fonda ishga tushiradi — bunday
dasturning stdin'i darhol fayl oxiri (EOF).

### Kernel: `kernel/drivers/input/conin.c` (`nova/conin.h`)
- **Navbat:** 16-bitli tugma kodlari navbati va tahrir qatori.
- **Qator rejimi** (default): bosilgan belgilar echo qilinadi, Backspace oxirgisini o'chiradi,
  Enter qatorni navbatga o'tkazadi. Bitta `read` ko'pi bilan bitta qator qaytaradi.
- **Xom rejim:** har bir tugma (strelkalar, Ctrl/Alt bilan) darhol navbatga tushadi.
- **Maxsus tugmalar:**
  - Ctrl+C — har qanday rejimda foreground dasturni to'xtatadi (`^C`);
  - Ctrl+D — bo'sh qatorda EOF;
  - Ctrl+Z — `0x1A` belgisi (Windows EOF belgisi).
- **`read(0)`:** foreground jarayon uchun kirish kelguncha bloklanadi. Boshqa jarayonlarga
  0 (EOF) qaytaradi.
- **Kutish:** yangi `sched_kwait` — futex kutishining kernel so'zi uchun varianti.
  Jarayon o'ldirilsa, kutish `-EINTR` bilan uziladi.
- **Foreground'ni bog'lash:** `process_spawn_fg` jarayonni thread yaratilishi bilan, u
  ishlab ketishidan oldin bog'laydi (`proc_lock` ostida). Jarayon yo'q bo'lganda
  `conin_process_gone` konsolni shell'ga qaytaradi. `shellfg` kernel thread'i prompt'ni
  qayta chiqaradi.
- **Yangi syscall:** `SYS_CONSOLE` (38): rejimni olish/o'rnatish, navbatdagi tugmalar soni,
  tozalash, tugma kodlarini o'qish (kutib yoki `peek`). `SYS_COUNT` endi 39.
- **Klaviaturadan kelish yo'li:** terminal va matn rejimi tugmalarni `shell_key()` ga beradi,
  u foreground dastur bo'lsa `conin_key()` ga yuboradi.

### ntdll / kernel32
- **`NtReadFile(stdin)`** — Windows konsoli kabi:
  - qator rejimida Enter `"\r\n"` beradi;
  - `Ctrl+Z` bilan boshlangan qator EOF;
  - xom rejimda Enter `"\r"` beradi.
- **`GetConsoleMode` / `SetConsoleMode`:** `ENABLE_LINE_INPUT` va `ENABLE_ECHO_INPUT`
  kernel rejimiga o'tadi. Echo faqat qator rejimi bilan birga bo'lishi mumkin (Windows'dagidek).
  Boshqa bayroqlar eslab qolinadi, lekin ta'sir qilmaydi.
- **Yangi funksiyalar:** `ReadConsoleA/W`, `ReadConsoleInputA/W`, `PeekConsoleInputA/W`,
  `FlushConsoleInputBuffer`. `GetNumberOfConsoleInputEvents` endi haqiqiy son qaytaradi.
- **`KEY_EVENT` yozuvlari:** virtual-key, scan code, belgi, Shift/Ctrl/Alt holati. Strelkalar
  uchun `ENHANCED_KEY` beriladi.
- **`CreateFile("CONIN$" / "CONOUT$")`:** konsol handle'larini qaytaradi — Wine msvcrt'ning
  `_getch` / `_kbhit` funksiyalari shulardan foydalanadi.

### SQLite: Wine CRT bo'shlig'i va shim
SQLite shell konsolda stdin'ni `_O_WTEXT` rejimiga o'tkazadi va `fgetws` bilan o'qiydi.
Microsoft CRT'da bu `ReadConsoleW` orqali ishlaydi. Wine'ning `msvcrt.dll` i esa `ReadConsoleW`
ni umuman import qilmaydi: u baytlarni `ReadFile` bilan o'qib, UTF-16 deb qabul qiladi
("got odd number of bytes in UTF16 mode").

Shuning uchun `shell.c` `-D_setmode=nova_setmode` bilan kompilyatsiya qilinadi:
- `userspace/ports/wtext-shim.c` `_O_WTEXT` ni `_O_U8TEXT` ga almashtiradi;
- natijada belgilar o'sha `ReadFile` orqali UTF-8 dan to'g'ri o'giriladi;
- SQLite manbasi o'zgarmaydi.

### Test — `tools/test-console.sh` (`make test` ichida)

**`mgcon.exe` (mingw, `exec` bilan), 10/10:**
- stdin konsol, default rejim: processed + line + echo;
- `fgets` "hello nova" — Backspace bilan tahrirlangan;
- `ReadFile` `"abc\r\n"` (5 bayt);
- echo o'chiq: sir so'z o'qiladi va serial logda **yo'q** (test buni tekshiradi);
- `_getch`: `x`, keyin strelka = `0xE0 0x48`;
- `GetNumberOfConsoleInputEvents` / `PeekConsoleInput` / `ReadConsoleInput`: Shift+Q va
  Ctrl+A (VK, belgi, modifikator bayroqlari), so'ng navbat bo'sh;
- uchta qatordan keyin Ctrl+Z, Enter = EOF.

**Fonda (`run mgcon.exe bg`):** stdin darhol EOF, 0 ta event.

**Lua 5.4 REPL (`exec lua.exe`):**
- `print(6*7)` → `42`; satrlar; `#x`;
- ko'p qatorli `for` (`>>` prompt'i);
- Ctrl+Z bilan chiqish;
- `while true do end` → Ctrl+C dasturni to'xtatadi, shell qaytadi.

**SQLite shell (`exec sqlite3.exe`):** `select 6*7;`, jadval yaratish, `insert`,
`'sum=' || sum(a)` → `sum=42`, `.quit`.

**Oxirida:** shell yana buyruq qabul qiladi (`uptime`).

**Sinovlar:** KVM (1 va 4 CPU) va TCG (2 CPU).

**Test vositasi:** `qemu-test.sh` ga `waitn N TEXT` qo'shildi — matn N marta chiqquncha kutadi.
Ikkinchi Lua sessiyasi birinchisining chiqishi bilan adashmasligi uchun kerak bo'ldi: TCG'da
klaviatura Lua tayyor bo'lmasdan yuborilgan edi.

### Cheklovlar
- **Bitta foreground:** faqat bitta foreground dastur. Pipe va stdin'ni faylga yo'naltirish yo'q.
- **Klaviatura:** faqat ASCII (US joylashuvi). `ReadConsoleW` belgilarni bevosita kengaytiradi.
- **`ReadConsoleInput`:** faqat tugma bosilish (key-down) event'lari. Qo'yib yuborish,
  sichqoncha va oyna o'lchami event'lari yo'q.
- **Ctrl+C:** jarayonni darhol to'xtatadi. `SetConsoleCtrlHandler` handler'lari chaqirilmaydi.
- **Qator tahriri:** strelkalar va tarix yo'q.
- **Konsol chiqishi:** o'zgarmadi — ranglar yo'q, kursor joylashuvi yo'q.

## 9.10 Fayl qulflari (byte-range locks)

### Kernel: VFS (`kernel/fs/vfs.c`)
- **API:** `vfs_lock(file, start, len, flags)` va `vfs_unlock(...)`. Qoidalar Windows'ning
  `LockFileEx` iniki bilan bir xil.
- **Egasi:** qulf uni olgan ochiq faylga (`struct file`) tegishli. Shu jarayonning boshqa
  handle'i ham "boshqa" hisoblanadi.
- **Exclusive qulf:** boshqa handle'lar diapazonni o'qiy ham, yoza ham olmaydi.
- **Shared qulf:** hech kim, egasi ham, yoza olmaydi. Boshqa handle'lar shared qulf ola oladi.
- **O'z qulfi ustiga** exclusive qulf olib bo'lmaydi.
- **Majburiy tekshiruv:** `vfs_read` / `vfs_write` taqiqlangan diapazonga tegsa `-E_ACCES` qaytaradi.
  Windows'da bu `ERROR_LOCK_VIOLATION` bo'ladi.
- **Ochish:** `vfs_unlock` faqat aynan shu diapazonni ochadi. `vfs_close` handle'ning hamma
  qulflarini ochadi — jarayon tugaganda ham.
- **Kutish:** `VFS_LOCK_WAIT` bilan qulf bo'shaguncha `sched_kwait` da kutiladi. Jarayon
  o'ldirilsa, `-E_INTR` bilan uziladi.
- **Faylni aniqlash:** yangi ixtiyoriy `fs_ops.same`. FAT32 qisqa directory yozuvining joyini
  solishtiradi; rename hamma ochiq handle'larni birga ko'chiradi.
- **Saqlash:** qulflar xotirada, alohida spinlock ostida. `vfs_close` jarayon tozalanayotganda
  uzilishlar o'chiq holatda chaqiriladi, shuning uchun mutex ishlatib bo'lmaydi.
- **Yangi syscall:** `SYS_LOCK` (39): `lock(fd, offset, length, LOCK_EXCLUSIVE | LOCK_WAIT | LOCK_UNLOCK)`.
  `SYS_COUNT` endi 40.
- **Nom o'zgarishi:** VFS mutex'i `vfs_mutex` deb qayta nomlandi (`vfs_lock` endi funksiya).

### ntdll / kernel32
- **ntdll:** `NtLockFile` va `NtUnlockFile` (sinxron).
- **Status kodlari:**
  - `STATUS_LOCK_NOT_GRANTED` va `STATUS_FILE_LOCK_CONFLICT` → `ERROR_LOCK_VIOLATION` (33);
  - `STATUS_RANGE_NOT_LOCKED` → `ERROR_NOT_LOCKED` (158).
- **kernel32:** `LockFileEx` / `UnlockFileEx` (offset `OVERLAPPED` dan), `LockFile` / `UnlockFile`
  endi haqiqiy. Oldin ular hech narsa qilmay "muvaffaqiyat" qaytarardi.

### Test (`tools/test-fs.sh`, FAT disk)

**`mglock.exe` (mingw), 27/27.** Ikkinchi jarayon `mglock.exe hold` bitta baytni qulflab,
qulfni ochmasdan chiqadi. Asosiy dastur:
- avval o'sha bayt rad etilishini ko'radi;
- keyin kutuvchi qulf o'sha jarayon tugashi bilan beriladi (~0,8 s kutadi);
- ikki handle orasida:
  - exclusive va shared qulflar;
  - `ReadFile` / `WriteFile` rad etilishi;
  - egasi qulflangan diapazonda o'qiy va yoza oladi, shared diapazonda esa egasi ham yoza
    olmaydi;
  - aniq diapazon bilan ochish;
  - 1 GiB'dagi (fayl oxiridan keyingi) qulf;
  - `LockFile` / `UnlockFile`;
- thread ichida kutuvchi `LockFileEx`;
- `CloseHandle` qulflarni ochishi.

**Ikki `sqlite3.exe` bitta `CONC.DB` ga bir vaqtda yozadi:**
- har biri 20 tranzaksiyada 200 qator qo'shadi;
- har bir tranzaksiya yozish qulfini ushlab turib hisob-kitob qiladi;
- `.timeout` band bo'lgan yozuvchini kutib qayta urinishga majbur qiladi.

Tekshiriladi:
- B, A hali yozayotgan paytda boshlangan (log tartibi);
- jami 400 qator (A 200, B 200), yig'indi 40200, `integrity_check` = ok;
- host'dagi Python `sqlite3` ham shu natijani ko'radi.

SQLite'ning busy handler'i so'rov bilan qayta urinadi. Shuning uchun bir yozuvchi odatda
hamma navbatini birinchi oladi: qatorlar aralashmaydi, `writer switches` 1 bo'ladi. Ma'lumot
yo'qolmagani va baza butunligi esa tekshiriladi.

**Sinovlar:** KVM (1 va 4 CPU) va TCG (2 CPU).

**TCG'da topilganlar (test vositasi):**
- `wait` 20 soniyada tugab qolgan va yozuvchilar tugamasdan tekshiruv boshlangan. Bunda
  ham tekshiruvchi butun bazani ko'rgan: 100 qator, integrity ok. `qemu-test.sh` da
  `WAIT_TIMEOUT` qo'shildi: KVM'siz default 80 s, `test-fs` da 400 s.
- B `database is locked` olgan. SQLite qulfni so'rov bilan kutadi, A esa qulfni har bir
  tranzaksiyadan keyin darhol qayta oladi. Sekin TCG'da B 60 soniya ichida bo'sh oraliq
  topa olmagan (starvation). Bu SQLite'ning o'z xatti-harakati — Windows'da ham shunday.
  Testdagi `.timeout` 600 s qilindi.

**Topilgan eski kernel xatosi (Phase 5 dan beri): `spawn()` dagi use-after-free.** `make test`
da va TCG'dagi GPT boot'da ikki marta panic chiqdi: bitta CPU'li BIOS boot'ida o'zini sinash
paytida `hello` jarayoni ikki marta yo'q qilindi (`pmm_free: double free`).

*Sabab:* `spawn()` thread'ni `proc_lock` ostida yaratadi, lekin qulf ochilgandan keyin
`p->thread` ni yana o'qirdi (`if (!p->thread)`) va "started" qatori uchun `p` ni ishlatardi.
Agar shu oraliqda uzilish kelib, dastur ishlab, chiqib, to'liq tozalansa:
- `process_reap` `p->thread` ni NULL qilgan, `p` esa bo'shatilgan bo'ladi;
- `spawn()` bo'shatilgan xotiradan NULL ni o'qib, "thread yaratilmadi" deb `destroy_process`
  ni ikkinchi marta chaqiradi.

Logdagi belgilar shunga mos: ikki "gone" qatori bor, "started" qatori yo'q. Xato faqat host
og'ir yuklanganda chiqardi — vCPU aynan shu oraliqda to'xtab qolganda.

*Tuzatish:* pid, thread, entry va sahifalar soni qulf ostida lokal o'zgaruvchilarga olinadi.
Thread yaratilmasa, jarayon ro'yxatdan qulf ostida chiqariladi. `process_thread_create` dagi
xuddi shunday `return t->tid` (thread tugab bo'shatilgan bo'lishi mumkin) ham tuzatildi.

*Isbot:* yangi `KTEST=spawnrace` (`make test-faults` ichida). Bu kernel qulf ochilgandan keyin
100 ms uxlaydi, shuning uchun dastur o'sha oraliqda tugaydi:
- eski kod har safar `torn down twice` bilan yiqiladi;
- tuzatilgan kod o'tadi.

*Kuzatilgan:* bir marta host og'ir yuklangan paytda `make test` ichidagi GPT boot'ida QEMU
`sendkey` bilan yuborilgan ikki tugma yo'qoldi (`mkdir` o'rniga `mir`). Sabab va yechim — 9.12.

*Qo'shimcha himoyalar:*
- `destroy_process` ikkinchi chaqiruvni chaqiruvchi manzili bilan aniqlaydi;
- scheduler invariantlari: o'lik yoki ikki marta navbatga qo'shilgan thread, ikki marta
  zombi bo'lgan thread, thread'siz qolgandan keyin reap qilingan jarayon.

### Cheklovlar
- **Faqat xotirada:** qulflar diskda saqlanmaydi. Boshqa OS bilan baham ko'riladigan disk uchun ma'nosi yo'q.
- **Native dasturlar:** POSIX `fcntl` / `flock` mlibc'ga ulanmagan. Qulflar hozircha faqat Win32 orqali.
- **Asinxron rejim yo'q:** `OVERLAPPED.hEvent` bilan kutish va APC qo'llab-quvvatlanmaydi.
  Kutuvchi `LockFileEx` chaqiruvchi thread'ni bloklaydi.
- **Kutish adolatli emas:** qulf ochilganda hamma kutuvchilar uyg'onadi va birinchisi oladi
  (navbat yo'q).
- **File mapping:** view'lar orqali yozishda qulflar tekshirilmaydi (view — nusxa, 9.8 ga qarang).

## 9.11 Common controls: o'z `comctl32.dll` imiz

**Yangi DLL:** `userspace/windll/comctl32.c` — boshqa DLL'lar kabi clang + lld-link bilan
yig'iladigan haqiqiy PE32+ DLL. Boshqaruv elementlari faqat user32/gdi32'ning **ochiq API'si**
orqali yozilgan, oddiy dastur qanday yozsa shunday: `RegisterClass`, `WM_PAINT` +
`BeginPaint` va GDI chizish, ota oynaga `WM_NOTIFY` / `WM_COMMAND`, `SetCapture`, `SetFocus`.
Klasslar DLL yuklanganda ro'yxatga olinadi; `InitCommonControls(Ex)` ham chaqirsa bo'ladi.

| Element | Qo'llab-quvvatlanadi |
|---|---|
| **Image list** | `ImageList_Create/Destroy/Add/AddMasked/Draw/Remove/GetImageCount/GetIconSize`; shaffoflik — rang kaliti yoki maska bitmap |
| **Status bar** (`msctls_statusbar32`, `CreateStatusWindowA/W`) | ota oynaning pastiga joylashadi; `SB_SETPARTS/GETPARTS/GETRECT`, `SB_SETTEXT/GETTEXT/GETTEXTLENGTH` (A/W), `SB_SIMPLE`, `SBT_NOBORDERS` |
| **Progress bar** (`msctls_progress32`) | `PBM_SETRANGE(32)/SETPOS/DELTAPOS/SETSTEP/STEPIT/GETPOS/GETRANGE/SETBARCOLOR` |
| **Toolbar** (`ToolbarWindow32`) | `TB_ADDBITMAP` (resursdan; kulrang 192,192,192 — shaffof), `TB_SETIMAGELIST`, `TB_ADDBUTTONS/INSERTBUTTON` (A/W), `TB_ADDSTRING`, matn rasm ostida yoki `TBSTYLE_LIST`; separatorlar, `BTNS_CHECK`/`CHECKGROUP`; `TB_ENABLE/CHECK/PRESS/HIDEBUTTON`, `TB_IS*`, `TB_GET/SETSTATE`, `TB_GETBUTTON`, `TB_GETITEMRECT`, `TB_AUTOSIZE`; bosilganda ota oynaga `WM_COMMAND` |
| **List view** (`SysListView32`, report ko'rinishi) | ustunlar (`LVCFMT_RIGHT`), qatorlar va sub-item'lar (A/W), kichik image list, tanlash (bitta/`Ctrl` bilan bir nechta, `LVS_SINGLESEL`), `LVM_GETNEXTITEM/SETITEMSTATE/GETITEMSTATE/GETSELECTEDCOUNT`, `LVM_SORTITEMS`, `LVS_SORTASCENDING`, `LVM_ENSUREVISIBLE`, klaviatura (strelkalar, Home/End, PgUp/PgDn, Enter); bildirishnomalar: `LVN_ITEMCHANGED`, `LVN_COLUMNCLICK`, `LVN_KEYDOWN`, `NM_CLICK/DBLCLK/RETURN` |
| **Tree view** (`SysTreeView32`) | `TVM_INSERTITEM` (`TVI_FIRST/LAST/SORT`, A/W), `DELETEITEM`, `EXPAND`, `GETNEXTITEM` (ROOT/NEXT/PREVIOUS/PARENT/CHILD/CARET/…VISIBLE), `SELECTITEM`, `GET/SETITEM`, `SORTCHILDREN`, `ENSUREVISIBLE`, image list; `TVS_HASBUTTONS/HASLINES/LINESATROOT`; `TVN_SELCHANGING/SELCHANGED`, `TVN_ITEMEXPANDING/EXPANDED` (bolalarni kech to'ldirish uchun); sichqoncha (`[+]`, ikki marta bosish) va klaviatura (strelkalar, Home/End, Enter) |

**user32 / gdi32 qo'shimchalari:**
- user32: `MoveWindow`, `SetWindowPos` (faqat child oynalar — top-level oynalarni
  compositor joylashtiradi), `GetDlgCtrlID`;
- user32: `LoadBitmapA/W`, `LoadImageA/W` (resursdagi bitmap);
- gdi32: `SetDIBits` (BI_RGB 1/4/8/24/32 bit), `GetObjectA/W` (BITMAP).

### Test — `mgexplore.exe` (`tools/test-comctl.sh`, `make test` ichida)
mingw-w64 bilan **haqiqiy `<commctrl.h>`** sarlavhalari asosida yozilgan kichik fayl ko'ruvchi.
Shu sababli strukturalarning ABI'si ham tekshiriladi. Unda toolbar, papkalar daraxti, fayllar
ro'yxati, status bar va uning ichidagi progress bar bor. Toolbar va belgi bitmap'larini
`tools/mk-explore-bmp.py` yig'ish paytida chizadi va ular `windres` bilan resursga qo'shiladi.

**O'z-o'zini tekshirish (15/15):**
- `LoadBitmap` / `GetObject` — 64x16;
- image list (maska bilan);
- toolbar: tugmalar soni, check holati, yoqish/o'chirish, balandlik;
- status bar: qismlar va matn;
- progress bar: 20 + 5 + step 10 = 35;
- daraxt: `TVN_ITEMEXPANDING` da to'ldiriladi, `TVI_SORT`, navigatsiya;
- ro'yxat: soni `FindFirstFile` bilan teng, progress, saralash, `LVN_ITEMCHANGED`.

**Klaviatura:**
- daraxtda: o'ng (ochish), past (DOCS), chap (ota papka);
- Tab bilan ro'yxatga o'tish; End / Home tanlaydi;
- Enter DOCS papkasini ochadi (daraxt ham shunga o'tadi).

**USB sichqoncha:**
- toolbar'dagi Up;
- "Size" sarlavhasi ikki marta: o'sish va kamayish tartibi;
- Details (check) — `Type` ustuni olib tashlanadi;
- qatorni ikki marta bosish — faylni ochadi;
- daraxtdagi `[+]` — bo'sh papka uchun `[+]` yo'qoladi;
- Alt+F4.

**Ekran rasmi host'da tekshiriladi:** toolbar bitmap'idagi yashil strelka, papka belgisi
va olib tashlangan `Type` ustuni.

**Test vositasidagi xato:** `$(click ...)` subshell'da bajarilgani uchun sichqoncha o'rni
yangilanmay qolardi. Buni kernel'ning `[mouse]` logidagi koordinatalar ko'rsatdi; tuzatildi.

### Cheklovlar
- **Faqat ASCII:** matn 8-bitli saqlanadi. "W" xabarlari UTF-16'ni aylantiradi, ASCII bo'lmagan
  belgilar `?` bo'ladi.
- **List view:** faqat report ko'rinishi — icon/small icon/list ko'rinishlari yo'q. Header
  alohida control emas (`LVM_GETHEADER` → NULL). Ustun kengligini sichqoncha bilan o'zgartirib
  bo'lmaydi. Sichqoncha bilan aylantirish (scroll) yo'q — faqat klaviatura va
  `LVM_ENSUREVISIBLE`; o'ngda faqat ko'rsatkich chizig'i bor.
- **Tree view:** checkbox'lar, matnni joyida tahrirlash, drag & drop yo'q.
- **Yo'q:** tooltip'lar, rebar, tab control, up-down, trackbar, header control.
- **Ikonlar:** standart toolbar ikonlari (`HINST_COMMCTRL`) va ikonlar (`HICON`,
  `ImageList_ReplaceIcon`) yo'q — faqat bitmap'lar.
- **Chizish tezligi:** rasmlar `SetPixel` bilan chiziladi (16x16 uchun yetarli).
- **Bildirishnomalar:** control birinchi "W" xabarini olgach W kodlari bilan yuboriladi
  (`WM_NOTIFYFORMAT` so'ralmaydi).

## 9.12 Testlarda tugmalar yo'qolishi: sabab va yechim

**Muammo:** host og'ir yuklangan bir paytda `make test` da ikki tugma yo'qoldi (`mkdir` o'rniga
`mir`).

### Tekshiruv
1. **Yuklamasiz qayta hosil qilish** — 20 buyruq, 300 tugma: xato yo'q.
2. **8 ta CPU yuklovchi + 3 ta parallel QEMU** — 3×20 buyruq: xato yo'q.
3. **Bitta monitor ulanishida 15 tugmali zarb** — xato yo'q. QEMU kiritish hodisalarini o'z
   navbatida tartiblaydi, shuning uchun monitor buyruqlari to'planib qolishi sabab emas.
4. **Yangi diagnostika buyrug'i `stall <ms>`** — CPU'ni uzilishlar o'chiq holatda ushlab turadi,
   shu paytda NovaOS PS/2 portini o'qimaydi. `stall 3000` paytida 30 tugma yuborildi: faqat
   birinchi 8 tasi (`mkdir /d`) yetib keldi, qolganlari yo'qoldi, keyingi buyruq esa unga
   qo'shilib ketdi (`mkdir /dkbdstat`).

**Sabab:** QEMU'ning PS/2 klaviatura navbati 16 bayt — taxminan 8 tugma (bosish + qo'yib yuborish).
Mehmon OS baytlarni o'qimayotgan paytda tugmalar kelaversa, QEMU ortiqchasini tashlab yuboradi.
Test vositasi esa tugmalarni qat'iy 80 ms oraliqda yuborardi. Host vCPU'ni bir lahzaga to'xtatsa
(bir martalik yiqilishda shunday bo'lgan), QEMU'ning taymerlari ishlashda davom etib, navbatni
to'ldirgan. Baytlar QEMU ichida yo'qoladi — NovaOS ularni tiklay olmaydi. Haqiqiy klaviaturaning
ichki buferi ham chekli.

### Yechim (test vositasi)
- **Kernel — COM2 hodisa kanali:** navbatga qo'shilgan har bir tugma uchun ikkinchi serial portga
  (COM2) bitta bayt yuboriladi. COM2 loopback bilan tekshiriladi; u bo'lmasa (QEMU'da ikkinchi
  `-serial` berilmasa, yoki haqiqiy kompyuterda) hech narsa qilinmaydi.
  - Birinchi urinishda bu belgi COM1 logiga yozilgan edi (`[kbd] in`). Lekin u `test-console` da
    dastur echo qilgan qatorlarning o'rtasiga tushib, `> print(6*7)` qatorlarini bo'lib yubordi.
    Shuning uchun u alohida kanalga ko'chirildi.
  - Shell'dagi eski `[kbd] key '...'` logi olib tashlandi.
- **`qemu-test.sh`:** ikkinchi `-serial file:keys-<rejim>.log` qo'shadi. Har bir `sendkey`
  (`MON_CMDS` va `KEYS`) dan keyin shu fayl bir baytga o'sguncha kutadi. Natijada QEMU navbatida
  eng ko'pi bilan bitta tugma turadi.
- **Kutish:** tugma kelmasa, KVM'da 3 s, TCG'da 12 s kutiladi. Keyin
  `WARN: key '...' was not received` yoziladi va test davom etadi.
- **Tekshiruv:** `stall 3000` paytida 49 tugmaning hammasi yetib keldi (oldin 8 tasi).

### Yangi diagnostika
- **`stall <ms>`:** shell buyrug'i, uzilishlarni o'chirib kutadi (sinov uchun).
- **`kbdstat`:** shell buyrug'i — scancode'lar, navbatga qo'shilgan va bufer to'lgani uchun
  tashlangan tugmalar soni.
- **Bufer to'lishi:** kernel'ning 256 tugmali buferi to'lsa, endi bu jimgina emas,
  `[kbd] buffer full: key ... dropped` deb logga yoziladi.

### Cheklovlar
- **Tiklab bo'lmaydi:** mehmon uzoq ishlamasa, QEMU (yoki haqiqiy klaviatura) yo'qotgan
  baytlarni NovaOS tiklay olmaydi. Yechim faqat test vositasining yozish usulida.
- **Klaviaturasiz tugmalar:** NovaOS navbatga hech narsa qo'shmaydigan tugmalar (masalan,
  faqat Shift) bilan `sendkey` testlarda ishlatilmaydi. Ular har biri bir kutish muddatini
  isrof qiladi va `WARN` beradi.

