# Phase 2 — Core Kernel

## Init tartibi (`kernel/core/main.c`)

```
kmain
 ├─ framebuffer + konsol            (hali Limine page table'larida)
 ├─ gdt_init()                      GDT + TSS, IST steklar
 ├─ idt_init()                      256 vektor, exception handlerlar
 ├─ pmm_init()      + selftest_pmm  bitmap frame allocator
 ├─ vmm_init()      + selftest_vmm  o'z PML4'imiz, CR3 almashadi
 ├─ heap_init()     + selftest_heap kmalloc/kfree
 ├─ irq_init()                      PIC remap + LAPIC virtual wire
 ├─ timer_init(1000) ; sti          PIT IRQ0, tick'lar kelishi tekshiriladi
 ├─ keyboard_init()                 PS/2 IRQ1
 └─ shell_loop()                    klaviatura echo + mini shell
```

Tartib muhim: IRQ'lar LAPIC MMIO'ni map qilishni talab qiladi (VMM), VMM esa
page table'lar uchun PMM'ga tayanadi.

## GDT va TSS — `kernel/arch/x86_64/gdt.c`, `gdt.asm`

| Selektor | Descriptor |
|---|---|
| `0x08` | kernel code (64-bit) |
| `0x10` | kernel data |
| `0x1B` | user data (DPL 3) |
| `0x23` | user code (DPL 3) |
| `0x28` | TSS (16 bayt) |

User data user code'dan oldin turadi — Phase 5 da `SYSRET` uchun shart.
TSS'da 3 ta IST stek (har biri 16 KiB): `#DF` (IST1), NMI (IST2), `#MC` (IST3).
Shu sababli buzilgan stek bilan sodir bo'lgan double fault ham panic ekranigacha
yetib boradi. `tss_set_kernel_stack()` user mode uchun tayyorlab qo'yilgan.

## IDT va exceptionlar — `idt.c`, `isr.asm`, `exceptions.c`

- `isr.asm` NASM makrolari bilan 256 ta stub yaratadi. Error code bermaydigan
  vektorlar uchun dummy 0 push qilinadi, shu sababli barcha vektorlarda frame
  bir xil (`struct interrupt_frame`).
- `interrupt_dispatch()` → ro'yxatdan o'tgan handler → aks holda exception
  (0–31) → panic, registrlar dump'i bilan (`#PF` uchun CR2 va error code
  dekodlanadi).
- `#BP` (int3) fatal emas: log yoziladi va ish davom etadi.

## PMM — `kernel/memory/pmm.c`

Har bir 4 KiB frame uchun 1 bit. Bitmap eng yuqori usable manzilgacha qamraydi
va birinchi mos usable regionga joylashadi. Faqat `USABLE` xotira beriladi;
`BOOTLOADER_RECLAIMABLE` hozircha band (boot stek va Limine javoblari shu
yerda) — keyinroq qaytarib olinadi. Fizik 0-sahifa hech qachon berilmaydi
(0 = xato qiymati). API: `pmm_alloc_page[_zeroed]`, `pmm_alloc_pages(n)`
(uzluksiz), `pmm_free_page[s]`. Double free va diapazondan tashqari free →
panic.

## VMM — `kernel/memory/vmm.c`

Limine'ning page table'lari o'rniga to'liq yangilari quriladi:

| Hudud | Manzil | Ruxsat |
|---|---|---|
| Kernel `.text` | `0xffffffff80001000…` | R-X |
| Kernel `.rodata` | | R, NX |
| Kernel `.data/.bss`, Limine requests | | RW, NX |
| HHDM (Limine bilan bir xil offset) | `0xffff800000000000` | RW, NX, imkon bo'lsa 2 MiB sahifalar |
| HHDM'dagi kernel nusxasi | | faqat R, NX |
| Framebuffer | HHDM ichida | RW, NX, **write-combining** |
| Heap | `0xffffc00000000000` (1 GiB oyna) | RW, NX |
| MMIO (LAPIC) | `0xffffd00000000000` | RW, NX, UC |

PAT qayta dasturlanadi: indeks 1 (PWT) = WC, indeks 3 (PCD|PWT) = UC.
Kernel yarmidagi 256 ta PML4 yozuvi oldindan yaratiladi — Phase 5 da har bir
jarayonning address space'i ularni nusxalab, kernel bilan bo'lisha oladi.
API: `vmm_map_page`, `vmm_unmap_page`, `vmm_translate`, `vmm_map_mmio`.

## Heap — `kernel/memory/heap.c`

First-fit allocator, manzil bo'yicha tartiblangan ikki tomonlama bog'langan
bloklar ro'yxati (32 baytlik header). Bo'shatilganda qo'shnilar bilan
birlashtiriladi (coalescing), joy yetmasa heap kamida 64 KiB'ga o'sadi.
Har bir headerda magic qiymat bor → double free va buzilish (corruption) panic
bilan aniqlanadi. Barcha pointerlar 16 baytga tekislangan.
API: `kmalloc`, `kcalloc`, `krealloc`, `kfree`, `heap_get_stats`.

## IRQ — `kernel/interrupts/irq.c`, `kernel/arch/x86_64/pic.c`

> Phase 3.2 dan boshlab bu yo'l faqat fallback (`irq=pic`); asosiy rejim — I/O APIC
> (`docs/phase3-hardware.md`).

Limine (base revision ≥ 5) LAPIC'ni yoqib, LINT0'ni maskalab qo'yadi, shu
sababli 8259 PIC uzilishlari CPU'ga yetib bormaydi. Yechim:

1. PIC'lar 32–47-vektorlarga remap qilinadi (CPU exceptionlari bilan
   to'qnashmasligi uchun);
2. LAPIC MMIO map qilinadi, LINT0 = ExtINT, LINT1 = NMI ("virtual wire" rejimi).

ExtINT uzilishlari faqat PIC'da tasdiqlanadi (LAPIC EOI shart emas). IRQ7/15
spurious uzilishlari PIC'ning ISR registri orqali filtrlanadi. Phase 3 da
ACPI MADT o'qilgach, I/O APIC'ga o'tiladi.

## Taymer — `kernel/drivers/timer/pit.c`

PIT 0-kanal, mode 2, 1000 Hz (divisor 1193 → har bir tick 999 847 ns).
API: `timer_ticks`, `timer_uptime_ms`, `timer_sleep_ms` (`hlt` bilan kutadi).
Init paytida 10 ta tick kelishi tekshiriladi, kelmasa panic.

## Klaviatura — `kernel/drivers/input/ps2_keyboard.c`

i8042 controller sozlanadi (IRQ1, translation → scancode set 1), klaviaturaga
`0xF4` (skanerlashni yoqish) yuboriladi. IRQ handler faqat dekodlaydi va
128 belgilik ring buffer'ga yozadi. US layout, Shift, Caps Lock, Ctrl
(hozircha Ctrl kombinatsiyalari e'tiborsiz qoldiriladi). Strelkalar va
boshqa extended tugmalar hali qayta ishlanmaydi.

## Mini shell

`help`, `mem`, `uptime`, `irq`, `clear`. Yuqori o'ng burchakda uptime har
soniyada yangilanadi.

## Testlar

| Buyruq | Nimani tekshiradi |
|---|---|
| `make test` | BIOS + UEFI boot; barcha self-testlar; UEFI'da QEMU `sendkey` bilan klaviatura → shell |
| `make test-faults` | 7 ta alohida kernel: `int3` (davom etadi), `divzero`, `ud`, `pagefault`, `wx` (`.rodata` ga yozish), `nx` (`.data` ni bajarish), `panic` |

Har bir boot'da ishlaydigan self-testlar: PMM (alloc/free/contiguous,
overlap), VMM (translate/map/unmap), heap (32 xil o'lcham, overlap,
coalescing, o'sish, realloc, calloc).

## Ma'lum cheklovlar

- Bitta CPU (SMP — Phase 3).
- PIT + PIC (LAPIC timer va I/O APIC — Phase 3).
- `BOOTLOADER_RECLAIMABLE` xotira hali qaytarib olinmagan.
- PS/2 klaviatura: QEMU va eski uskunalarda bor; zamonaviy noutbuklarda USB
  HID kerak bo'ladi (Phase 3).
