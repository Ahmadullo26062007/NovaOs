# Phase 8 — Tizim xizmatlari (v0.8+)

| Qadam | Holat |
|---|---|
| 8.1 VFS + FAT32 (o'qish/yozish, LFN), MBR/GPT, fayl syscall'lari | ✅ |
| 8.2 `mmap/munmap/mprotect`, thread'lar + `futex`, user TLS | rejada |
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
