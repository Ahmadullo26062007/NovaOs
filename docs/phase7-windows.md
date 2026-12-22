# Phase 7 — Windows moslik (v0.7)

## Holat (halol baho)

| Qism | Holat |
|---|---|
| 7.1 PE32+ (x64 `.exe`) loader + Win32 subset (konsol, vaqt, xotira, MessageBox) | ✅ ishlaydi, testlangan |
| Haqiqiy Windows ilovalari/o'yinlari (CRT, fayllar, oynalar, DirectX) | ❌ hali yo'q — quyidagi yo'l xaritasi |
| Wine porti | ❌ boshlanmagan — POSIX qatlami talab qilinadi |
| DirectX / Vulkan | ❌ tadqiqot bosqichida — GPU drayveri yo'q |

## 7.1 PE loader — `userspace/apps/winrun.c`

`run program.exe` → shell `winrun` ni `program.exe` argumenti bilan ishga
tushiradi (`winrun` — oddiy NovaOS ELF dasturi):

1. Fayl `SYS_FILE_READ` bilan o'qiladi (`/boot/apps/*.exe`, Limine module).
2. Tekshiruv: `MZ`, `PE\0\0`, `IMAGE_FILE_MACHINE_AMD64`, PE32+ (`0x20B`),
   section'lar fayl/image ichida, `SectionAlignment = 0x1000`, ≤ 64 MiB.
3. Image `SYS_MAP` bilan ajratilgan xotiraga ko'chiriladi (header'lar +
   section'lar), odatda preferred `0x140000000` dan boshqa manzilga.
4. Base relocation'lar: `DIR64` qo'llanadi, `ABSOLUTE` o'tkaziladi, boshqa
   turlar rad etiladi. Relocation jadvali yo'qligi faqat
   `IMAGE_FILE_RELOCS_STRIPPED` bo'lsa xato (Windows qoidasi — dastlabki
   versiya bu yerda xato qilgan, test topdi).
5. Import'lar nom bo'yicha shim jadvaliga bog'lanadi; topilmasa —
   `unsupported import DLL!Name` va chiqish (kod 3). Ordinal import yo'q.
6. Ruxsatlar (`SYS_PROTECT`, W^X majburiy): `.text` R-X, yoziladigan
   data RW, qolgani R. W+X section rad etiladi.
7. Entry nuqta Microsoft x64 ABI (`__attribute__((ms_abi))`) bilan chaqiriladi.

### Qo'llab-quvvatlanadigan API

| DLL | Funksiyalar |
|---|---|
| kernel32 | `GetStdHandle`, `WriteFile`, `WriteConsoleA` (stdout/stderr), `ExitProcess`, `GetTickCount(64)`, `Sleep`, `GetCurrentProcessId`, `Get/SetLastError`, `GetProcessHeap`, `HeapAlloc` (`HEAP_ZERO_MEMORY`), `HeapFree`, `VirtualAlloc` (manzilsiz), `VirtualFree`, `lstrlenA` |
| user32 | `MessageBoxA` — NovaOS oynasi, OK tugmasi / Enter / yopish → `IDOK` |

### Yangi system call'lar

| # | Nomi | Vazifa |
|---|---|---|
| 12 | `file_read(name, buf, size)` | `/boot/apps` dagi faylni o'qish (`size = 0` — hajmini so'rash) |
| 13 | `protect(addr, len, prot)` | sahifa ruxsatlari: 0 / `PROT_WRITE` / `PROT_EXEC` (ikkalasi birga — rad) |
| 14 | `getarg(buf, size)` | `run <dastur> <argument>` dagi argument |

### Test dasturlari (`userspace/win32/`) va build

Haqiqiy PE fayllar: `clang --target=x86_64-pc-windows-msvc` (CRT'siz) +
`lld-link /dynamicbase`, import kutubxonalari `.def` fayllardan
`llvm-dlltool` bilan. mingw shart emas.

| Dastur | Tekshiradi |
|---|---|
| `winhello.exe` | konsol, `Sleep`, `GetTickCount`, heap, `.data` yozish, DIR64 relocation, `ExitProcess(7)` |
| `winmsg.exe` | `MessageBoxA` oynasi va qaytgan qiymat |
| `winbad.exe` | qo'llab-quvvatlanmaydigan import (`CreateFileA`) aniq rad etiladi |
| `winwx.exe` | o'z `.text` iga yozish → page fault, faqat shu jarayon o'ladi |

`tools/test-win32.sh` (`make test` ichida) — 14 ta tekshiruv.

### Cheklovlar

DLL yuklash yo'q edi (barcha importlar shim'dan; 8.5a da qo'shildi — `docs/phase8-system.md`), TLS callback'lar, SEH/unwind
(`.pdata`), TEB (`gs:` segment), Unicode (`*W`) API, thread'lar, fayl
tizimi, registry, GDI — yo'q. Shu sababli MSVC/mingw CRT bilan yig'ilgan
oddiy dasturlar ham hali ishlamaydi (ular `GetCommandLineW`, TLS, SEH va
boshqalarni chaqiradi) — loader buni aniq xabar bilan aytadi.

## 7.2 Tadqiqot: Wine, DirectX, Vulkan

### Wine'ni portlash nimani talab qiladi

Wine Windows'ni emulyatsiya qilmaydi — u Windows DLL'larini POSIX ustida
qayta yozgan. Unix tomoni (`ntdll.so`, `win32u.so`, drayverlar) uchun
NovaOS'da quyidagilar kerak:

1. **Fayl tizimi + VFS** (FAT32/ext2 AHCI diskda) — Wine prefiksi, DLL'lar.
2. **libc** (masalan, hobby OS'lar uchun yozilgan *mlibc* yoki *musl* porti).
3. **Xotira**: `mmap(MAP_FIXED)`, `munmap`, `mprotect` — Windows image
   manzillari va `VirtualAlloc` semantikasi uchun.
4. **Thread'lar**: thread yaratish, `futex`, TLS (`FS`/`GS` base) — Wine
   har bir Windows thread'ini POSIX thread qiladi.
5. **Signallar**: `SIGSEGV`/`SIGILL` → Windows SEH (Wine istisnolarni
   shunday ushlaydi).
6. **Dinamik linker** (ELF `ld.so`) yoki Wine'ni statik yig'ish.
7. **Display/audio drayverlari**: X11/Wayland o'rniga `winenova.drv`
   (`winemac.drv` ga o'xshash) — NovaOS window API ustida; audio
   (`winealsa` o'rniga) — NovaOS audio ustida.

### Muqobil yo'l (tavsiya): o'z NT qatlamimiz + Wine/ReactOS PE DLL'lari

Wine 7.0+ ko'p DLL'larini PE formatida yig'adi. `winrun` allaqachon PE
yuklaydi. Shuning uchun:

1. `winrun` → to'liq PE DLL loader (import'lar haqiqiy DLL'lardan, TLS,
   `DllMain`, SEH uchun `.pdata` unwind).
2. Eng pastki qatlam — o'zimizning `ntdll` (NT syscall'lar → NovaOS
   syscall'lari), TEB/PEB (`gs:`), SEH dispatch.
3. Ustiga Wine/ReactOS'ning PE `kernel32`, `user32`, `gdi32`… DLL'lari.

Bu yo'l POSIX qatlamisiz ham boshlanadi va hozirgi kod bazasining tabiiy
davomi.

### DirectX va Vulkan

- D3D9–11 → Vulkan: **DXVK**; D3D12 → Vulkan: **VKD3D-Proton**; Wine'ning
  `wined3d` — D3D → OpenGL/Vulkan. Hammasi **Vulkan drayveri** talab qiladi.
- Sizning uskunangiz: Intel Iris Plus G7 (Gen11, Ice Lake) — ochiq drayver
  Mesa **ANV**, u Linux'ning DRM/i915 kernel interfeysiga bog'liq (o'n
  minglab qator kernel kodi: GEM/GuC/display). NVIDIA MX230 — ochiq
  drayveri (nouveau) bu avlodda reklocking'siz deyarli foydasiz.
- Realistik birinchi qadam: **dasturiy Vulkan** (Mesa *lavapipe*/llvmpipe)
  — u ham libc, thread'lar va LLVM JIT talab qiladi.
- Xulosa: GPU-tezlashtirilgan DirectX — yillik loyiha; avval POSIX/libc,
  fayl tizimi va dasturiy rendering.

### Tavsiya etilgan keyingi bosqichlar (Phase 8+)

1. VFS + FAT32 (AHCI disk), fayl syscall'lari (`open/read/write/close`).
2. `mmap/munmap/mprotect`, thread'lar + `futex`, user TLS.
3. Ko'p yadroli scheduling (hozir faqat BSP), SMAP/SMEP.
4. libc porti (mlibc) → mavjud C dasturlarni portlash.
5. PE DLL loader + o'z `ntdll` → Wine PE DLL'lari.
6. Dasturiy Vulkan (lavapipe) → DXVK sinovlari.
