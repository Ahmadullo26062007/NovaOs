# Phase 8 — Tizim xizmatlari (v0.8+)

| Qadam | Holat |
|---|---|
| 8.1 VFS + FAT32 (o'qish/yozish, LFN), MBR/GPT, fayl syscall'lari | ✅ |
| 8.2 `mmap/munmap/mprotect`, thread'lar + `futex`, user TLS, xavfsiz kill | ✅ |
| 8.3 Ko'p yadroli scheduling, SMAP/SMEP, xavfsiz user copy, TLB shootdown | ✅ |
| 8.4 libc porti (mlibc), System V exec stek | ✅ |
| 8.5a PE DLL loader, o'z `ntdll.dll` + `kernel32.dll` (PE DLL) | ✅ |
| 8.5b TEB/PEB (`gs:`), `CreateThread`, TLS | ✅ |
| 8.5c SEH: CPU istisnolari dasturga, `.pdata` unwind, `__try/__except/__finally`, VEH | ✅ |
| 8.5d Wine'ning haqiqiy `msvcrt.dll` i (PE) NovaOS ntdll/kernel32 ustida | ✅ |
| 8.5e Fayllar: NT fayl API + Win32 `CreateFile`/`FindFirstFile`, msvcrt `fopen` | ✅ |

## 8.1 Fayl tizimlari

### Qatlamlar

```
syscall'lar (open/read/write/close/seek/readdir/stat/mkdir/unlink)
        │  fayl deskriptorlari (jarayonga 16 ta; 0–2 — konsol)
VFS (fs/vfs.c)        "/" = mount nuqtalari, path normalizatsiyasi, mutex
 ├── /apps  bootfs    (fs/bootfs.c)  boot dasturlari, faqat o'qish
 └── /diskN fat32     (fs/fat32.c)   FAT32 o'qish + yozish
block qatlami (drivers/block)  per-disk mutex, partition → disk yo'naltirish
partitionlar (fs/partition.c)  MBR (4 ta) va GPT (≤ 256) → "sata0p1"
AHCI (drivers/storage)
```

### Muhim qarorlar

- **Mutex (uxlaydigan lock)**: disk I/O vaqtida interruptlar yoqiq bo'lishi
  shart (AHCI timeout'lari timer'ga tayanadi), shuning uchun FS va block
  qatlami spinlock emas, `mutex_t` (kutayotgan thread `yield` qiladi)
  ishlatadi. Bitta fizik diskning barcha partitionlari bitta mutex'ni bo'lishadi.
- **Write-through FAT32**: FAT (barcha nusxalari), ma'lumot va katalog
  yozuvi darhol diskka yoziladi. `close` hech qanday I/O qilmaydi — shu
  sababli jarayon o'ldirilganda ham fayllarini xavfsiz yopish mumkin.
- **FSInfo**: birinchi o'zgarishdan oldin "bo'sh klasterlar soni" noma'lum
  (`0xFFFFFFFF`) deb belgilanadi — bu spetsifikatsiyaga mos; `fsck.fat` buni
  faqat izoh sifatida aytadi.
- **Xavfsizlik**: model nomi "QEMU" bo'lmagan disk (yoki `disk-write=yes`
  berilmagan) read-only mount qilinadi; yozish `EROFS`.

### FAT32 imkoniyatlari

O'qish: 8.3 nomlar (NT kichik harf bayroqlari bilan), uzun nomlar (LFN,
checksum tekshiruvi), ichma-ich kataloglar, katta-kichik harfga sezgir
bo'lmagan qidiruv. Yozish: fayl yaratish (8.3 yoki LFN + `NAME~N.EXT`
alias), yozish/kengaytirish (yangi klasterlar nol bilan), `O_TRUNC`,
`O_APPEND`, `mkdir` (`.` va `..` bilan), `unlink` (fayl yoki bo'sh katalog;
LFN yozuvlari ham o'chiriladi). Cheklovlar: sana doim 2026-01-01; faqat
ASCII nomlar; 512 baytli sektorlar; rename yo'q.

### Dasturlar diskdan

`run /disk0/prog.elf` — ELF VFS orqali o'qiladi; `run /disk0/app.exe` —
`winrun` faylni yo'l orqali o'qiydi.

### Shell

`ls [yo'l]`, `cat <fayl>`, `write <fayl> <matn>`, `append <fayl> <matn>`,
`mkdir <katalog>`, `rm <yo'l>`.

### Testlar — `tools/test-fs.sh`

1. Host: `tools/mk-fat-image.sh` — 64 MiB image, MBR, FAT32 (`mkfs.fat`),
   `mtools` bilan fayllar (uzun nomli fayl, katalog, `hello.elf`,
   `winhello.exe`).
2. NovaOS: `ls`, `cat` (LFN, subkatalog), `mkdir`/`write`/`append`/`rm`,
   `/apps` ga yozish rad etiladi, ELF va PE diskdan ishga tushadi,
   `fstest` (17 ta syscall tekshiruvi: 5000 bayt yozish/o'qish, seek, EOF,
   append, readdir, ENOENT/EROFS/EISDIR/ENOTEMPTY/EINVAL/EFAULT, unlink).
3. Host: `mtype`/`mcopy` NovaOS yozgan fayllarni o'qiydi (alias'lar
   `LONGNA~1`, `DATAFI~1`), 5000 bayt bayt-ma-bayt bir xil, o'chirilgan
   fayl yo'q, `fsck.fat -n` — xatosiz.
4. GPT disk + `ACME-REAL-DISK` modeli: read-only mount, yozish rad
   etiladi, image bayt-ma-bayt o'zgarmaydi.

Topilgan xatolar: partition device'ning o'z `write` funksiyasi yo'qligi
sababli yozish rad etilardi (tekshiruv disk darajasiga ko'chirildi);
GPT test diskidagi himoya MBR'i tufayli SeaBIOS CD o'rniga diskdan
yuklanishga urinardi (`-boot d`).

## 8.2 Xotira, thread'lar, futex, TLS

### System call'lar

| # | Nomi | Tavsif |
|---|---|---|
| 23 | `mmap(addr, len, prot, flags)` | anonim xotira (`MAP_ANONYMOUS` shart), `MAP_FIXED` eski sahifalarni almashtiradi; nol bilan to'ldirilgan; jarayonga 256 MiB |
| 24 | `munmap(addr, len)` | sahifalarni bo'shatadi (o'rtadan "teshik" ochish ham mumkin) |
| 25 | `mprotect(addr, len, prot)` | `PROT_READ/WRITE/EXEC`, `PROT_NONE`; W+X rad etiladi |
| 26 | `thread_create(entry, stack, arg)` | yangi thread `entry(arg)` (rdi) bilan |
| 27 | `thread_exit(code)` | faqat shu thread; oxirgisi bo'lsa — butun jarayon |
| 28 | `futex(addr, op, val, timeout_ms)` | `WAIT` (atomik tekshiruv, `EAGAIN`, `ETIMEDOUT`), `WAKE` |
| 29 | `set_tls(base)` | thread'ning FS base'i (almashishda tiklanadi) |
| 30 | `gettid()` | |

`exit` (0) endi butun jarayonni tugatadi; har qanday thread'dagi xato ham.

### Dizayn

- **mmap oynasi** `0x100000000000–0x200000000000`: tartiblangan hududlar
  ro'yxati, first-fit; `MAP_FIXED` oynadan tashqarida ham ishlaydi (Wine
  va PE image'lar uchun kerak). `SYS_MAP` endi `mmap` ustida.
- **`PROT_NONE`**: PTE "present" emas, lekin dasturiy bit (`PTE_NONE`)
  frame'ni saqlaydi — ruxsatni qaytarish va bo'shatish mumkin. Thread
  steklarining guard sahifasi shunday.
- **Futex**: kalit = (jarayon, manzil); tekshiruv va bloklanish
  interruptlar o'chiq holda (yagona CPU scheduling) — "yo'qolgan uyg'otish"
  bo'lmaydi. `BLOCKED` holat, timeout'lar `sched_tick` da.
- **Kechiktirilgan kill**: `thread_kill` faqat bayroq qo'yadi va uyqu/futex
  kutishini uzadi; thread o'zini **user mode'ga qaytish nuqtasida**
  (syscall oxiri yoki interruptdan ring 3 ga qaytish) tugatadi. Avvalgi
  "darhol bo'shatish" kernel ichida (masalan, VFS mutex'ini ushlab turgan)
  thread'ni o'ldirib, lock'ni abadiy qulflab qo'yishi mumkin edi.
- Jarayon oxirgi thread'i bo'shatilganda yo'q qilinadi (oynalar, fayllar,
  address space).

### SDK

`mmap/munmap/mprotect`, `futex`, `nova_thread_create/join` (64 KiB stek +
`PROT_NONE` guard sahifa), `nova_mutex_lock/unlock` (uch holatli futex
mutex), `nova_set_tls` / `nova_tls()` (`%fs:0` — o'ziga ko'rsatkich),
`nova_syscall6`. Shell: `killall <nom>`; `ps` `blocked` holatini ko'rsatadi.

### Testlar — `tools/test-threads.sh` (+ boot self-test)

- `threadtest` (17 tekshiruv): mmap/zero/mprotect/W+X/munmap teshik/
  MAP_FIXED/katta mmap rad; futex `EAGAIN`, 50 ms timeout, bo'sh wake;
  4 thread × 100 000 inkrement mutex ostida = 400 000; har bir thread
  o'z TLS'ini saqlaydi; kernel stekli thread rad etiladi.
- `memfault`: read-only sahifaga yozish → jarayon o'ladi.
- `guard`: thread steki guard sahifaga tegadi → butun jarayon (join'da
  bloklangan asosiy thread bilan) o'ladi.
- `threadhang` + `killall`: futex'da bloklangan 3 thread + uxlayotgan
  asosiy thread to'liq tozalanadi.
- Boot self-test: `threadhang` ni o'ldirgandan keyin PMM va heap aniq
  avvalgi holatda.

## 8.3 SMP scheduling va xavfsizlik

### 8.3a — user xotirasiga xavfsiz kirish, SMEP, SMAP

- **Topilgan muammo**: system call'lar user pointer'ni `vmm_space_check` dan
  keyin to'g'ridan-to'g'ri o'qir/yozardi. Boshqa thread shu orada `munmap`
  qilsa, kernel ichida page fault → **panic** (har qanday dastur butun
  tizimni qulata olardi; preemption tufayli bu 8.2 da ham mumkin edi).
- **Yechim**: `user_copy` (NASM, `rep movsb`) + exception fixup: fault
  aynan shu instruksiyada va user manzilida bo'lsa, page fault handler
  `-EFAULT` qaytaradigan joyga o'tkazadi. Barcha user murojaatlari
  `copy_from_user` / `copy_to_user` / `copy_string_from_user` orqali.
- **SMEP** (kernel user sahifasini bajara olmaydi) va **SMAP** (kernel user
  sahifasiga faqat `STAC`…`CLAC` oynasida tega oladi) — har bir CPU'da.
  SMAP har qanday unutilgan to'g'ridan-to'g'ri murojaatni darhol ushlaydi.
- Testlar: `KTEST=smap`, `KTEST=smep` (fault bo'lishi shart); `racecopy` —
  syscall'lar ostida sahifani almashtiradi: ~300 000 `EFAULT`, panic yo'q.

### 8.3b — ko'p yadroli scheduler

- **Per-CPU ma'lumot** (`struct cpu`) `GS` orqali: kernel'da `GS_BASE` →
  `struct cpu`, user'da `KERNEL_GS_BASE` da saqlanadi; `SWAPGS` — SYSCALL
  kirish/chiqishida, ring 3 dan kelgan interruptlarda va `user_enter` da.
  `gs:8` — joriy thread'ning syscall steki (endi global o'zgaruvchi emas).
- **Umumiy ready navbat + `sched_lock`**. Lock **context switch davomida**
  ushlab turiladi va keyingi thread bo'shatadi — boshqa CPU hali stekdan
  tushmagan thread'ni ololmaydi. Uxlash, futex kutish va chiqish holatiga
  o'tish ham lock'ni uzluksiz ushlagan holda (yo'qolgan uyg'otish yo'q).
- Har bir CPU'ning o'z idle thread'i, vaqt bo'lagi va `need_resched` i;
  AP'larning boot konteksti idle thread'ga aylanadi. Uyqu/timeout'larni
  BSP uyg'otadi. `timer=pit` rejimida AP'lar scheduling'ga qo'shilmaydi.
- **TLB shootdown**: `munmap`/`mprotect` dan keyin boshqa CPU'larga IPI
  (vektor `0xFD`, CR3 qayta yuklash) va javob kutiladi; frame'lar faqat
  shundan keyin bo'shatiladi (64 talik partiyalar — VMM lock ostida
  `kmalloc` qilib bo'lmaydi). Shootdown lock'i interruptlar yoqiq holda
  olinadi — ikki CPU bir-birini kutib qolmaydi.
- **Jarayonlar**: `proc_lock` (ro'yxat va thread ro'yxatlari); `ps` va
  `killall` endi pointer emas, lock ostida olingan nusxa (`thread_info`,
  `process_info`) bilan ishlaydi. Lock tartibi:
  `proc → sched → heap → vmm → pmm`.
- Compositor damage ro'yxati — spinlock (konsol istalgan CPU'dan yozadi).
- `getcpu()` syscall (31); `ps` da CPU ustuni.

### Testlarda topilgan xatolar

1. `gdt_init()` segment registrlarini qayta yuklaydi va **GS base'ni
   nollaydi** — GS endi GDT'dan keyin o'rnatiladi (BSP va AP'larda).
2. `SYSCALL` MSR'lari (`EFER.SCE`, `STAR`, `LSTAR`, `FMASK`) **har bir
   CPU'niki** — faqat BSP'da sozlangani uchun AP'da ishlagan har qanday
   jarayon birinchi syscall'da `#UD` bilan o'lardi.
3. Scheduler self-test bitta CPU uchun yozilgan edi (4 yadroda thread'lar
   parallel ishlaydi, almashish kerak emas) — endi CPU'lardan bitta ko'p
   yield qilmaydigan spinner bilan preemption va taqsimot tekshiriladi.
4. `tlbtest` ning birinchi varianti shootdown'siz ham o'tardi (boshqa
   thread ishga tushganda CR3 qayta yuklanib TLB tozalanadi). Endi
   `mprotect` qaytgan zahotiyoq o'lchanadi: shootdown bilan **0** ta
   o'qish, shootdown o'chirilganda 46 000–334 000 ta "eskirgan" o'qish.
5. KVM'siz (TCG) 4 CPU'da jarayon oqish testi yiqildi: jarayon ro'yxatdan
   chiqqanda uning sahifalari hali boshqa CPU'da bo'shatilayotgan bo'lishi
   mumkin, test esa 5 ms kutardi. Endi hisob qaytishini 1 s gacha kutadi
   (haqiqiy oqish baribir aniqlanadi) — TCG'da ham oqish yo'qligi tasdiqlandi.

### Testlar

- Boot self-test: 5 spinner + 1 yielder 4 CPU'da (`work ran on 4 CPU(s)`).
- `threadtest` 4 CPU'da: 4 × 100 000 mutex ostida = 400 000, thread'lar 4
  ta CPU'da ishlagan; `tlbtest`; `racecopy`; `KTEST=smap/smep`.
- `make test` ning qolgan barcha testlari endi ko'p yadroli scheduler bilan.

### Cheklovlar

Bitta umumiy navbat (per-CPU navbatlar va yuk balansi — keyin); bo'sh
CPU yangi tayyor thread'ni keyingi tick'da (≤ 1 ms) ko'radi (wake-up IPI
yo'q); kernel heap mappinglarini olib tashlashda shootdown yo'q (faqat
xotira tugaganda rollback'da ishlatiladi).

## 8.4 C kutubxonasi: mlibc porti

NovaOS endi oddiy C dasturlarini (`printf`, `malloc`, `fopen`, `pthread`,
`libm`, ...) ishga tushira oladi. Kutubxona —
[mlibc](https://github.com/managarm/mlibc) (master, `eb300eb`), static.

### Tuzilishi

- `tools/build-mlibc.sh` — mlibc'ni `third_party/mlibc` ga yuklaydi (pin
  qilingan commit), `ports/mlibc/nova` ni `sysdeps/nova` sifatida qo'shadi,
  meson/ninja bilan quradi va `build/sysroot/{include,lib}` ga o'rnatadi.
  `make mlibc` yoki birinchi libc dasturini qurishda avtomatik ishlaydi.
- `ports/mlibc/nova/` — NovaOS sysdeps: `generic.cpp` (fayl, xotira, vaqt,
  futex, katalog), `thread.cpp`/`thread.S` (thread yaratish, 1 MiB stek +
  `PROT_NONE` guard sahifa), `crt1.S`, `entry.cpp`, `nova/syscall.h`.
- ABI sarlavhalari — mlibc'ning Linux sarlavhalari: kernel errno, `O_*`,
  `PROT_*`, `MAP_*`, `SEEK_*` uchun Linux qiymatlarini ishlatadi.
- Dasturlar: `userspace/libc-apps/*.c` → `build/apps/*.elf`,
  `crt1.o + dastur + libc.a libm.a libpthread.a + compiler-rt`.

### Kernel o'zgarishlari

- **System V exec stek:** `argc`, `argv` (dastur nomi + `run` argumentlari),
  `envp` (`PATH=/apps`, `HOME=/`), auxv (`AT_PHDR/PHENT/PHNUM`, `AT_PAGESZ`,
  `AT_ENTRY`, `AT_RANDOM`), 16 baytga tekislangan.
- **mmap regionlarini birlashtirish:** mlibc allocator'i ko'p kichik
  qo'shni `mmap` qiladi; 128 ta region chegarasi ~512 KiB da `ENOMEM`
  berardi. Endi tegib turgan regionlar bitta yozuvga birlashadi (ular faqat
  band manzillarni yozadi, himoya bitlari sahifa jadvalida), chegara 256.

### Kompilyator haqida (halol izoh)

mlibc master C++23 talab qiladi. Host'dagi clang 18 uning freestanding
sarlavhalarini kompilyatsiya qila olmaydi (`constexpr` defaulted
`operator=`, alias template CTAD — clang 19+). Shuning uchun **kutubxona
host GCC 13 bilan** freestanding rejimda quriladi (`cross-nova.ini`:
`-ffreestanding -nostdinc`, Ubuntu standart bayroqlari — PIE, stack
protector, `_FORTIFY_SOURCE`, CET, `__linux__` — o'chirilgan). GCC 13 da
yo'q yagona xususiyat — "deducing this" (GCC 14) — uchta joyda
`ports/mlibc/gcc13-compat.py` orqali ekvivalent C++20 ga qayta yozilgan.
Dasturlarning o'zi clang 18 bilan quriladi. clang 19+/GCC 14+ o'rnatilsa,
patch kerak bo'lmaydi. `bsd` opsiyasi (pty, `ioctl`) o'chirilgan.

### Test — `tools/test-libc.sh` (`make test` ichida)

`run ctest a1 b2` 4 CPU'da: 16 ta tekshiruv — `snprintf` (jumladan `%f/%e/%g`),
`sscanf`, 10 000 malloc/realloc/free + 16 MiB blok, satr funksiyalari,
`qsort/bsearch`, `strtol/strtod`, `libm`, `getenv`, `nanosleep`,
`time/gmtime_r`, `fopen/fread`, `ENOENT`, `opendir/readdir`, 4 ta `pthread`
+ mutex (400 000) + `__thread`, `atexit`. KVM va TCG (KVM'siz) da o'tdi.

### Cheklovlar

stdin hali dasturga ulanmagan (`read(0)` → 0); fayllarda `fstat` → `ENOSYS`;
faylni `mmap` qilish yo'q; `fork/exec`, signallar, joriy katalog yo'q;
`REALTIME` soat — boot vaqti + 2026-01-01 (RTC drayveri yo'q); dinamik
bog'lash yo'q (faqat static).

## 8.5a PE DLL loader, o'z `ntdll.dll` va `kernel32.dll`

Windows dasturlari endi shim jadvaliga emas, haqiqiy PE32+ DLL'larga
bog'lanadi. `ntdll.dll`, `kernel32.dll` va test uchun `wintest.dll`
clang (MSVC target) + `lld-link /dll` bilan quriladi va `/apps` da turadi.

### Loader (`userspace/apps/winrun.c`)

- Modullar ro'yxati: exe va DLL'lar; nom normallashtiriladi
  (`C:\x\KERNEL32` → `kernel32.dll`).
- Import'lar rekursiv yuklanadi (sikllar to'xtaydi: modul importlari
  bog'lanishidan oldin ro'yxatga qo'shiladi), nom va **ordinal** bo'yicha.
- Export jadvali: nom, ordinal, **forwarder**'lar (`kernel32!HeapAlloc` →
  `NTDLL.RtlAllocateHeap`, `X.#12` shakli ham).
- Har bir DLL uchun base relocation (DIR64), bo'limlar ruxsati (W^X).
- `DllMain(PROCESS_ATTACH)` — bog'liqliklar birinchi, har DLL uchun bir
  marta; `FALSE` qaytsa yuklash xato bilan tugaydi.
- `LoadLibraryA`, `GetModuleHandleA` (NULL → exe), `GetProcAddress` (nom
  yoki ordinal), `FreeLibrary` — `ntdll` ning `NovaLdr*` export'lari orqali
  loader'ga yetadi (`NovaLdrSetOps`: ntdll yuklangach loader o'z
  funksiyalarini beradi). Nomlar ataylab NovaOS'ga xos: haqiqiy
  `LdrLoadDll` `UNICODE_STRING` oladi.
- `user32.dll` hozircha loader ichida (built-in): `MessageBoxA` NovaOS
  oyna API'siga (ELF tomoni) muhtoj.

### `ntdll.dll` (`userspace/windll/ntdll.c`)

`NtTerminateProcess`, `NtQueryInformationProcess` (BasicInformation),
`NtDelayExecution`, `NtYieldExecution`, `NtGetTickCount`,
`NtQueryPerformanceCounter` (1000 Hz), `NtWriteFile` (konsol),
`NtAllocateVirtualMemory` / `NtFreeVirtualMemory` (W+X rad etiladi),
`Rtl{Create,Destroy,Allocate,ReAllocate,Free,Size}Heap` (32 B–32 KiB
o'lcham sinflari + katta bloklar alohida sahifalarda, spinlock, ikki marta
bo'shatish aniqlanadi), `RtlGet/SetLastWin32Error`, `RtlNtStatusToDosError`,
`memcpy/memset/memmove/memcmp/strlen`.

### `kernel32.dll` (`userspace/windll/kernel32.c`, `kernel32.def`)

`ntdll` ustida: konsol, `ExitProcess`, `GetCurrentProcessId`, vaqt,
`Sleep`, `QueryPerformance*`, `GetProcessHeap` (heap `DllMain` da
yaratiladi), `HeapFree`, `VirtualAlloc/Free`, `lstrlenA`, modul
funksiyalari. `GetLastError`, `SetLastError`, `HeapAlloc`, `HeapReAlloc`,
`HeapSize` — Windows'dagidek ntdll'ga forwarder.

### Test — `tools/test-win32.sh`

Eski 4 dastur endi haqiqiy DLL'lar bilan ishlaydi (`winbad.exe` —
`CreateFileA` ni kernel32 export qilmagani uchun rad etiladi). Yangi
`windll.exe` — 18 tekshiruv: `DllMain` bir marta, nom/ordinal/data
importlari, DLL relocation'i, `LoadLibraryA` takroriy yuklamaydi,
`GetProcAddress` (nom, ordinal, data, yo'q → 127), yo'q DLL → 126,
forwarder ntdll'ga yetadi, `GetModuleHandleA(NULL)`, last error, 2000 ta
heap bloki, `HeapReAlloc`, double free rad etiladi, `VirtualAlloc/Free`,
`PAGE_EXECUTE_READWRITE` rad etiladi. KVM va TCG'da o'tdi.

Testda topilgan xato: `RtlFreeHeap` free-list havolasini blok sarlavhasi
ustiga yozib, keyin o'sha sarlavhadan sinf raqamini o'qirdi → `#PF`.
Havola endi foydalanuvchi qismida saqlanadi.

### Cheklovlar

~~Last error butun jarayon uchun bitta~~ (8.5b da TEB'ga ko'chdi); `MEM_RESERVE`
xotirani darhol ajratadi; `VirtualProtect` yo'q (eski himoyani kuzatish
kerak); DLL'lar xotiradan chiqarilmaydi (`FreeLibrary` faqat hisobni
kamaytiradi); fayllar, Unicode API yo'q — shuning uchun MSVC/mingw CRT
bilan yig'ilgan dasturlar hali ishlamaydi.

## 8.5b TEB/PEB, Windows thread'lari, TLS

### Kernel

- `struct thread` ga `gs_base` qo'shildi. Kernel ichida GS `struct cpu`
  ni ko'rsatadi, foydalanuvchining GS bazasi esa `KERNEL_GS_BASE` MSR'da
  turadi (`swapgs` chiqishda qaytaradi). Shuning uchun
  `arch_thread_switch` keyingi thread'ning `gs_base` ini `KERNEL_GS_BASE`
  ga yozadi.
- Yangi syscall `SYS_SET_GS` (32) — joriy thread'ning user GS bazasi
  (uzilishlar o'chiq holda: maydon va MSR orasida almashuv bo'lmasin).
  CR4.FSGSBASE yoqilmagan — user o'zi `wrgsbase` qila olmaydi.
- `SYS_THREAD_EXIT(code, notify)`: `notify` berilsa, kernel unga 1 yozadi va
  futex'ni uyg'otadi — thread endi user stekida emas, kutayotgan tomon
  stek va TEB'ni bo'shatishi mumkin (Linux'dagi `CLEARTID` g'oyasi).

### ntdll / kernel32

- `NovaProcessInit` (ntdll yuklanishi bilan, har jarayonda — import
  qilinmasa ham): PEB (`ImageBaseAddress`, `ProcessHeap`), asosiy
  thread TEB'i, `gs:0x30` = TEB. Offsetlar x64 Windows'niki
  (`_Static_assert` bilan tekshiriladi): `ClientId` 0x40, TLS massivi 0x58,
  PEB 0x60, `LastErrorValue` 0x68, `TlsSlots` 0x1480.
- Last error — TEB'da (`GetLastError` → `NTDLL.RtlGetLastWin32Error`).
- Thread'lar: `RtlCreateUserThread` (1 MiB stek + guard sahifa, o'z TEB,
  handle jadvali `0x2000+4n`), `RtlExitUserThread`,
  `NtWaitForSingleObject` (futex, timeout bilan), `NtClose`,
  `NtQueryInformationThread`. Chiqqan va handle'i yopilgan thread'larning
  steki va TEB'i keyingi `NtClose`/`CreateThread` da qaytariladi.
- kernel32: `CreateThread`, `ExitThread`, `WaitForSingleObject`,
  `GetExitCodeThread` (`STILL_ACTIVE`), `CloseHandle`,
  `GetCurrentThreadId`, `GetCurrentThread/Process`,
  `TlsAlloc/TlsFree/TlsGetValue/TlsSetValue` (64 slot; yangi slot barcha
  thread'larda 0).
- Implicit TLS (`__declspec(thread)`): loader har bir image'ni
  `NovaLdrRegisterModule` bilan ro'yxatga oladi; TLS katalogi bo'lsa indeks
  beriladi (`_tls_index`), har bir thread shablondan nusxa oladi
  (`gs:0x58`). TLS callback'lar va `DllMain` — `PROCESS_ATTACH`,
  `THREAD_ATTACH`, `THREAD_DETACH` (detach teskari tartibda).

### Test — `winthread.exe` (`tools/test-win32.sh`, endi `-smp 4`)

22 tekshiruv: `gs:0x30`/ClientId/PEB maydonlari, last error TEB+0x68 da,
TLS callback (`PROCESS_ATTACH`), `TlsAlloc`, 4 thread: har birining o'z
TEB'i, last error'i, TLS slot'i, `__declspec(thread)` nusxasi va
`Sleep` dan keyin ham to'g'ri `gs`; 4 × 100 000 atomik qo'shish; chiqish
kodlari; asosiy thread holati buzilmagan; `DllMain` va TLS callback
`THREAD_ATTACH/DETACH` har thread uchun bir marta; `STILL_ACTIVE`,
timeout, `ExitThread(77)`, ikki marta `CloseHandle` rad etiladi,
`TlsFree`; 64 marta yaratish/kutish/yopish. KVM (3 marta) va TCG'da o'tdi.

Topilgan xatolar: (1) testning o'zida — `TlsGetValue` last error'ni 0
qiladi (Windows semantikasi), test buni hisobga olmagan edi; (2) 4 CPU'da
oyna menejerining log qatori `winmsg` chiqishi o'rtasiga tushib, satrli
tekshiruv yiqildi — tekshiruv dastur chiqish kodiga almashtirildi.

### Cheklovlar

`CREATE_SUSPENDED` yo'q; faqat thread obyektlarini kutish mumkin (event,
mutex, semaphore — keyin); `LoadLibrary` bilan yuklangan TLS'li DLL
blokini faqat yuklagan thread va yangi thread'lar oladi; loader lock yo'q
(`DllMain(THREAD_*)` parallel chaqirilishi mumkin); handle jadvali 256 ta.

## 8.5c Strukturaviy istisnolar (SEH)

### Kernel

- `SYS_SET_EXC_HANDLER` (33): jarayonning user istisno handler'i. User
  rejimdagi #DE, #DB, #BP, #OF, #BR, #UD, #NM, #GP, #PF, #MF, #AC, #XM
  endi jarayonni o'ldirmaydi: kernel registrlarni (`struct nova_exception`:
  vektor, xato kodi, CR2, barcha GPR, rip, rflags) user stekiga (red zone
  ostiga, 64 baytga tekislab) yozadi va `rip` ni handler'ga buradi
  (`rdi` = yozuv). Handler bo'lmasa yoki stek yozilmasa — oldingidek
  jarayon to'xtatiladi. Kontekst user rejimda tiklanadi (Windows'dagi
  `RtlRestoreContext` kabi), qaytish syscall'i kerak emas.
- IDT: `int3` va `into` gate'lari DPL 3 — oldin ring 3 dagi `int3`
  #BP o'rniga #GP berardi (testda topildi). Handler'siz ELF dasturdagi
  `int3` endi log yoziladi va davom etadi.

### ntdll (`ntdll_except.c`, `ntdll_asm.S`)

- `nova_exc_entry` (asm): FXSAVE, CONTEXT, so'ng `nova_exc_dispatch`.
  Uning unwind ma'lumoti (`.seh_pushframe`, `.seh_savereg` lar CONTEXT
  ichiga) unwinder'ni dispatcher'dan to'g'ri xato bergan funksiyaga
  olib boradi.
- Kodlar: #PF → `STATUS_ACCESS_VIOLATION` (o'qish/yozish/bajarish + manzil),
  #DE → `INTEGER_DIVIDE_BY_ZERO`, #UD → `ILLEGAL_INSTRUCTION`, int3 →
  `BREAKPOINT` (Rip int3 ning o'zida, Windows'dagidek), #GP → AV (−1) ...
- `RtlLookupFunctionEntry` (`.pdata`, ikkilik qidiruv),
  `RtlVirtualUnwind` (barcha x64 unwind kodlari, chained info, prolog
  ichida qisman), `RtlDispatchException` (avval VEH, keyin frame
  handler'lari), `RtlUnwindEx`/`RtlUnwind` (`__finally` va unwind
  handler'lar, target frame'da `rax` = qaytish qiymati),
  `RtlCaptureContext`, `RtlRestoreContext`, `RtlRaiseException`,
  `__C_specific_handler` (clang/MSVC `__try` scope jadvali),
  `RtlAdd/RemoveVectoredExceptionHandler`,
  `RtlSetUnhandledExceptionFilter`. Ushlanmagan istisno:
  `ntdll: unhandled exception 0x... (...) at ..., writing 0x...` va jarayon
  istisno kodi bilan tugaydi.
- kernel32: `RaiseException`, `SetUnhandledExceptionFilter`,
  `Add/RemoveVectoredExceptionHandler` va `Rtl*` unwind funksiyalari
  (ntdll'ga forwarder).

### Test — `winseh.exe` (13 tekshiruv)

#PF (kod + manzil), #DE, #UD, 20 frame orqali unwind (lokal
o'zgaruvchilar saqlanadi), `EXCEPTION_CONTINUE_SEARCH` → tashqi
`__except`, `RaiseException` argumentlar bilan, filter `__finally` dan
oldin ishlaydi, DLL ichidagi xato exe'da ushlanadi, VEH int3 ni o'tkazib
davom ettiradi, VEH sahifa xatosida xotirani commit qilib bajarishni
qaytaradi (16 sahifa), ikkinchi thread o'z xatosini ushlaydi, oddiy
`__finally`; oxirida ataylab ushlanmagan xato — jarayon `0xC0000005`
bilan tugaydi. `winwx.exe` ning xatosi ham endi ntdll orqali xabar
qilinadi. KVM va TCG'da o'tdi.

Topilgan xatolar: (1) Windows kodi unwind jadvallarisiz (`.pdata`)
kompilyatsiya qilinardi — `-fasynchronous-unwind-tables` qo'shildi;
(2) user `int3` → #GP (IDT DPL); (3) testda: clang (MSVC `/EHa` siz
kabi) kichik funksiyalarni "istisno chiqarmaydi" deb isbotlab, ular
atrofidagi `__try` ni olib tashladi — test chaqiruvlari `volatile`
ko'rsatkichlar orqali qilindi (boshqa modulga chaqiruv kabi).

### Cheklovlar

Epilog ichidagi xato body'dagidek unwind qilinadi; nested/collided unwind
"continue search" deb qaraladi; stek to'lishi (guard sahifa) handler'ga
yetkazilmaydi — stekda joy yo'q, jarayon to'xtatiladi; x87 holati
CONTEXT'da faqat FXSAVE ko'rinishida.

## 8.5d Wine'ning C runtime'i (`msvcrt.dll`)

Host'dagi Wine 9.0 ning PE formatdagi `msvcrt.dll` i
(`/usr/lib/x86_64-linux-gnu/wine/x86_64-windows`, 3,4 MiB image, 249
relocation) ISO'ga nusxalanadi (repozitoriyaga kirmaydi; Wine yo'q bo'lsa
qadam o'tkazib yuboriladi) va o'zimizning `ntdll.dll`/`kernel32.dll`
ustida ishlaydi. `wincrt.exe` faqat msvcrt'ni chaqiradi: `printf`
(float bilan), `sprintf`, heap, satrlar, `qsort/bsearch`,
`strtol/strtod`, libm, `time`, `rand`, `setjmp/longjmp` (msvcrt
`RtlUnwind` orqali ochadi) — 10/10, KVM va TCG.

### Loader

- Eksport qilinmagan import endi yuklashni to'xtatmaydi: u stub'ga
  bog'lanadi (Wine kabi). Stub faqat chaqirilganda
  `winrun: unsupported import DLL!Func called (not implemented)` deb
  dasturni to'xtatadi. Stub'lar alohida sahifalarda, yozilgach R-X
  (W^X). Yuklashda: `msvcrt.dll: N imports not implemented`.
- PEB `ProcessParameters` (ImagePathName, CommandLine,
  CurrentDirectory); modul fayl nomi `C:\apps\<nom>`.

### ntdll qo'shimchalari

Wine debug kanallari (`__wine_dbg_header` sinfni tekshiradi: faqat
fixme/err chiqadi), critical section'lar (Windows qiymati: `LockCount`
−1 = bo'sh — Wine statik CS'larni shunday e'lon qiladi; `DebugInfo`
ajratiladi), bitmap'lar, `NtQuerySystemTime`, `RtlTimeToSecondsSince1970`,
`RtlPcToFileHeader`, `LdrAddRefDll`; `RtlRestoreContext` `STATUS_LONGJUMP`
da registrlarni jump buffer'dan oladi.

### kernel32 qo'shimchalari (`kernel32_env.c`)

Kod sahifalari (1252 = Latin-1, UTF-8 to'liq), `GetStringType`,
`LCMapString`, `CompareString`, locale (faqat en-US), buyruq qatori,
environment, `GetStartupInfo`, `GetFileType`, `GetModuleFileName`,
versiya (Windows 10 19045), protsessor imkoniyatlari, vaqt/sana
(`FileTimeToSystemTime` va teskarisi), vaqt zonasi (UTC), konsol
(`GetConsoleMode`, `WriteConsoleW`, `VerifyConsoleIoHandle`), heap'lar,
critical section'lar, FLS, `GetCurrentDirectory` (`C:\`).

### Topilgan xatolar

1. msvcrt `DllMain` i `crit.DebugInfo->Spare[0]` ga yozadi — `DebugInfo`
   NULL edi (AV 0x28). Endi ajratiladi.
2. Barcha CPU'lar HLT'da — deadlock: Wine statik critical section'lari
   `LockCount = -1` (bo'sh) bilan boshlanadi, bizda 0 = bo'sh edi.
   QEMU monitor (`MON_LOG`, `info registers -a`) bilan topildi.
3. Wine 9 da trace qarori `__wine_dbg_header` da: u -1 qaytarmasa barcha
   trace chiqadi.

### Cheklovlar

stdin yo'q, faqat en-US locale, vaqt zonasi yo'q, `VirtualProtect`/`VirtualQuery`
yo'q; Wine DLL'larining 52 ta importi hali stub.

## 8.5e Fayllar

Windows dasturlari NovaOS VFS'idagi fayllar bilan ishlaydi. Drayv `C:` —
VFS ildizi: `C:\disk0\x.txt` = `/disk0/x.txt`, `C:\apps` = `/apps`
(faqat o'qish). Joriy katalog doim `C:\`.

- ntdll (haqiqiy NT imzolar bilan): `NtCreateFile` (dispozitsiyalar
  SUPERSEDE…OVERWRITE_IF, `FILE_DIRECTORY_FILE` → katalog yaratish,
  `FILE_DELETE_ON_CLOSE`), `NtOpenFile`, `NtReadFile` (`END_OF_FILE`),
  `NtWriteFile` (fayl handle'lari ham), `NtQueryInformationFile`
  (Basic/Standard/Position), `NtSetInformationFile` (Position,
  Disposition), `NtQueryAttributesFile`, `NtDeleteFile`; NovaOS xatolari
  NTSTATUS'ga, so'ng Win32 kodlariga (2, 3, 5, 19, 80, 112, 145, 183 ...).
  Katalog ro'yxati uchun `NovaQueryDirectory` (NT `NtQueryDirectoryFile`
  hali yo'q).
- kernel32: `CreateFileA/W`, `ReadFile`, `SetFilePointer(Ex)`,
  `GetFileSize(Ex)`, `SetEndOfFile`, `DeleteFile`, `Create/RemoveDirectory`,
  `GetFileAttributes(Ex)`, `SetFileAttributes`, `FindFirstFile/FindNextFile/
  FindClose` (`*`, `?`), `GetFullPathName`; `GetFileType` fayllar uchun
  `FILE_TYPE_DISK`.
- `winbad.exe` endi `CreateNamedPipeA` ni import qiladi (CreateFileA endi
  mavjud).

### Test — `tools/test-fs.sh` (FAT32 disk bilan)

`winfile.exe` (Win32 API, 21 tekshiruv) va `wincrtio.exe` (Wine msvcrt
`fopen/fprintf/fgets/fread/fseek/ftell/remove`, 9 tekshiruv). Host
tomonda mtools bilan: `WINFILE.TXT` mazmuni, `WINDIR\inner.txt`,
o'chirilgan fayl yo'qligi, `CRTIO.TXT` matn rejimida `\r\n` bilan;
`fsck.fat` xatosiz. KVM va TCG.

Topilgan xatolar: ikkalasi ham testning o'zida (kutilgan offset va satr
uzunligi noto'g'ri hisoblangan edi).

### Cheklovlar

Fayl vaqtlari (FAT32 vaqtlari VFS orqali o'tmaydi — boot vaqti
ko'rsatiladi), `SetEndOfFile` faqat o'lchamni o'zgartirmasa (truncate
yo'q), qayta nomlash (`MoveFile`) yo'q, faqat `C:` drayvi, bir nechta
jarayon orasida fayl qulflari yo'q.
