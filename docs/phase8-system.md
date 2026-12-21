# Phase 8 — Tizim xizmatlari (v0.8+)

| Qadam | Holat |
|---|---|
| 8.1 VFS + FAT32 (o'qish/yozish, LFN), MBR/GPT, fayl syscall'lari | ✅ |
| 8.2 `mmap/munmap/mprotect`, thread'lar + `futex`, user TLS, xavfsiz kill | ✅ |
| 8.3 Ko'p yadroli scheduling, SMAP/SMEP | rejada |
| 8.4 libc porti (mlibc) | rejada |
| 8.5 PE DLL loader + o'z `ntdll` → Wine PE DLL'lari | rejada |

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
