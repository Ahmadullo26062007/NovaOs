# Phase 6 — Ilovalar, o'yinlar va audio (v0.6)

## 6.1 FPU/SSE — `kernel/arch/x86_64/fpu.c`

- Har bir CPU'da: `CR0.MP|NE`, `EM|TS` tozalanadi; `CR4.OSFXSR|OSXMMEXCPT`.
  Boot'da toza holat (`fninit`, `MXCSR = 0x1F80`) bir marta saqlab olinadi.
- Har bir thread uchun 512 baytli FXSAVE maydoni; scheduler har almashishda
  saqlaydi va tiklaydi (eager). Kernel `-mno-sse -mno-80387` bilan
  yig'ilgani uchun kernel ichida user registrlari o'zgarmaydi.
- Userspace endi SSE2 bilan yig'iladi (AVX yoqilmagan).
- Test: `fputest` ning ikki nusxasi bir vaqtda SSE registrlarida aniq
  yig'indilarni hisoblaydi. Saqlash o'chirib qo'yilganda test haqiqatan
  yiqilishi tekshirilgan (salbiy tekshiruv).

## 6.2 Dasturlar uchun oynalar — `kernel/graphics/uwin.c`

"Display server" modeli: WM'ga faqat desktop thread'i tegadi.

| Syscall | Vazifa |
|---|---|
| `map(bytes)` (6) | nol bilan to'ldirilgan RW xotira (jarayonga 64 MiB gacha) |
| `win_create(w, h, title)` (7) | oyna so'rovi; desktop thread yaratguncha kutadi |
| `win_present(handle, pixels, count)` (8) | kadrni oraliq buferga ko'chirish |
| `win_event(handle, *event)` (9) | navbatdagi hodisa: KEY, MOUSE_MOVE/DOWN/UP, CLOSE |
| `win_destroy(handle)` (10) | oynani yopish |

Har bir pointer va o'lcham tekshiriladi (`badptr` testi). Jarayon o'lsa,
uning oynalarini desktop thread yopadi. Yopish tugmasi → `EV_CLOSE`.

### SDK (`userspace/include/nova.h`)

`malloc` (bump, `nova_map` ustida), `nova_rand`, `nova_window_open/present/
event/close`, `nova_clear`, `nova_fill_rect`, `nova_draw_text` (kernel'ning
Terminus shrifti userspace uchun ham kompilyatsiya qilinadi),
`nova_audio_play`, `nova_tone`, `nova_play_tone`.

### Dasturlar

| Dastur | Tavsif |
|---|---|
| `snake` | O'yin: WASD (yoki IJKL), P — pauza, R — qayta, Q — chiqish; ovqat va o'yin tugashida ovoz |
| `mandel` | Mandelbrot (FPU); sichqoncha bilan bosish — 2x zoom, R — reset |
| `tone` | 440/660/880 Hz melodiya |
| `fputest`, `badptr`, `hello`, `counter`, `spin`, `crash`, `peek` | testlar va namunalar |

Snake va Mandelbrot start menyuda ham bor.

## 6.3 Audio — `kernel/drivers/sound/ac97.c`

- Intel AC'97 (PCI `04:01`): cold reset → codec tayyor, master/PCM ovoz
  balandligi 0 dB, VRA bo'lsa 48 kHz. PCM OUT DMA: 32 ta BDL yozuvi ×
  4096 kadr, 4 GiB dan past DMA xotira.
- Format: 16-bit signed, stereo, 48000 Hz; bir martalik ijro (≈2.7 s gacha).
- Har bir klip oxiriga 1024 kadr sukunat qo'shiladi: DMA to'xtaganda
  kontroller oxirgi sample'ni ushlab turadi — test bu DC'ni (≈1.4 s
  "chiqillash") aniqlagan edi.
- `SYS_AUDIO_PLAY` (11), shell: `beep [hz]`.
- `make run` ovozni host'ning PipeWire/PulseAudio'siga chiqaradi
  (`QEMU_AUDIO=` bilan o'chiriladi).

## Testlar

- `tools/test-games.sh`: Mandelbrot (render, bosib zoom, yopish tugmasi →
  dastur chiqadi), Snake (yo'nalishlar, pauza, chiqish), `ps` da qoldiq yo'q.
- `tools/test-audio.sh`: QEMU `-audiodev wav` → `tools/analyze-wav.py`
  chastotalarni zero-crossing bilan topadi (440, 440, 660, 880 Hz tartibda)
  va 150 ms dan uzun DC bo'lsa yiqiladi.
- `make test`: 23 ta tekshiruv (yuklashlar va host tahlillari).

## Cheklovlar

- `free()` hozircha hech narsa qilmaydi (bump allocator).
- Klaviaturada faqat ASCII (strelkalar, key-up hodisalari yo'q).
- Audio: faqat chiqish, bir martalik klip (streaming yo'q); HDA drayveri yo'q.
