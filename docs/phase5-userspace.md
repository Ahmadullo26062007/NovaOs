# Phase 5 — Userspace (v0.5)

## 5.1 Thread'lar va scheduler — `kernel/sched/sched.c`, `arch/x86_64/switch.asm`

- `struct thread`: holat (`ready/running/sleeping/dead`), 16 KiB kernel stek,
  saqlangan `rsp`, `proc` (user jarayoni bo'lsa).
- `context_switch` (NASM): callee-saved registrlar stekka, `rsp` almashadi.
  Yangi thread `thread_trampoline` dan boshlanadi.
- **Preemptive round-robin**, 10 ms vaqt bo'lagi. BSP timer'i `sched_tick`
  chaqiradi (uyg'otish, bo'lak hisobi); almashish har bir interruptning
  oxirida, EOI'dan keyin (`sched_preempt_point`). Idle thread `hlt` qiladi.
- `sched_yield`, `sched_sleep_ms`, `thread_exit`, `thread_kill`. O'lgan
  thread'lar (stek, jarayon resurslari) keyingi almashishdan so'ng
  boshqa stekda bo'shatiladi.
- Desktop va matn rejimi sikllari endi `hlt` o'rniga `sched_sleep_ms(1)`.
- **Faqat BSP'da** scheduling (AP'lar idle). Ko'p yadroli scheduling keyin.

## 5.2 Address space'lar — `kernel/memory/vmm.c`

- `vmm_space_create`: yangi PML4; kernel yarmi (256–511) umumiy — 256 ta
  kernel PDPT oldindan yaratilgani uchun keyingi kernel mappinglar hamma
  joyda avtomatik ko'rinadi.
- `vmm_space_map` (faqat `< 0x0000800000000000`), `vmm_space_check` (har
  bir darajada P+U, yozish uchun W), `translate`, `activate` (CR3),
  `destroy` (barcha user sahifalari va jadvallar PMM'ga qaytadi).

## 5.3 User mode va system call'lar — `arch/x86_64/usermode.asm`, `proc/syscall.c`

- Ring 3 ga kirish: `iretq` (CS `0x23`, SS `0x1B`, IF=1), registrlar
  tozalanadi.
- `SYSCALL`/`SYSRET`: `EFER.SCE`, `STAR` (kernel `0x08`, user baza `0x10`),
  `LSTAR`, `FMASK` (IF, DF, TF, AC). Kirishda kernel stekiga o'tiladi
  (`syscall_kernel_rsp`, scheduler har almashishda yangilaydi), system
  call'lar preemptible. Qaytishda RIP canonical ekanligi va RFLAGS
  tozaligi tekshiriladi.
- TSS `rsp0` — joriy thread'ning kernel steki (user mode'dagi interruptlar uchun).

| # | Nomi | Argumentlar | Natija |
|---|---|---|---|
| 0 | exit | code | — |
| 1 | write | fd (1/2), buf, len (≤ 4096) | baytlar / `-EBADF`, `-EFAULT` |
| 2 | getpid | — | pid |
| 3 | yield | — | 0 |
| 4 | sleep_ms | ms | 0 |
| 5 | uptime_ms | — | ms |

Noma'lum raqam → `-ENOSYS`. User pointer'lar `vmm_space_check` bilan
tekshiriladi (SMAP hali yoqilmagan).

## 5.4 Jarayonlar va ELF loader — `proc/process.c`

- Dasturlar ISO'dagi `/boot/apps/*.elf`; Limine ularni module sifatida
  yuklaydi (`limine.conf` dagi `@MODULES@` qatori build vaqtida
  `module_path` qatorlariga almashtiriladi).
- ELF64 tekshiruvi: magic, 64-bit LE, `ET_EXEC`, x86_64, program header
  chegaralari; har bir `PT_LOAD`: manzil `0x10000` dan yuqori va stekdan
  past, `filesz ≤ memsz`, fayl ichida; **W+X segment rad etiladi**;
  entry bajariladigan segment ichida bo'lishi shart.
- Stek: 64 KiB, `0x7FFFFFFFF000` ostida, NX; ostidagi sahifa map
  qilinmagan (guard).
- User mode'dagi har qanday exception (masalan, `#PF`) faqat jarayonni
  o'ldiradi: `[pid N name] killed: ...`.
- Shell: `apps`, `run <nom>`, `ps`, `kill <pid>`.

## 5.5 SDK — `userspace/`

```
userspace/include/nova.h   syscall raqamlari va wrapper'lar, printf
userspace/lib/crt0.asm     _start: stekni tekislaydi, main(), exit()
userspace/lib/libnova.c    syscall wrapper'lar, printf/puts
userspace/user.ld          0x400000, sahifaga tekislangan R-X / R / RW segmentlar
userspace/apps/*.c         dasturlar (har biri build/apps/<nom>.elf)
```

`printf` kernel'ning freestanding formatter'idan (`kernel/lib/format.c`)
foydalanadi. Yangi dastur qo'shish: `userspace/apps/<nom>.c` yarating —
Makefile uni avtomatik yig'adi va ISO'ga qo'shadi.

Dasturlar: `hello`, `counter` (sleep), `spin` (3 s yield qilmaydi —
preemption testi), `crash` (NULL ga yozish), `peek` (kernel xotirasini
o'qishga urinish), `badptr` (noto'g'ri pointer/fd/syscall raqamlari).

Cheklov: FPU/SSE holati saqlanmaydi — dasturlar `-mno-sse` bilan yig'iladi
(Phase 6 da FPU qo'llab-quvvatlanadi).

## Testlar

- Boot self-testlari: scheduler (yield qilmaydigan thread ham, yield
  qiladigani ham oldinga siljishi kerak), address space'lar (destroy
  barcha sahifalarni qaytaradi), jarayonlar (spawn/exit/kill dan keyin
  PMM va heap avvalgi holatda — oqish yo'q).
- `tools/test-user.sh` (`make test` ichida, 4 CPU, desktop): barcha
  dasturlar, izolyatsiya, `spin` ishlayotganda shell javob berishi.
