/* NovaOS — Intel AC'97 audio driver (PCM out only).
 *
 * NAMBAR (BAR0, I/O) = codec mixer registers, NABMBAR (BAR1, I/O) = bus
 * master. Playback uses the PCM OUT DMA engine with a buffer descriptor
 * list (BDL) of 32 entries, each pointing at a 4096-frame buffer inside one
 * physically contiguous DMA area below 4 GiB (AC'97 is 32-bit).
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/audio.h>
#include <nova/dma.h>
#include <nova/kprintf.h>
#include <nova/pci.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/timer.h>

/* mixer (NAMBAR) */
#define MX_RESET        0x00
#define MX_MASTER_VOL   0x02
#define MX_PCM_OUT_VOL  0x18
#define MX_EXT_ID       0x28
#define MX_EXT_CTRL     0x2A
#define MX_FRONT_RATE   0x2C

/* bus master (NABMBAR) */
#define PO_BDBAR  0x10
#define PO_CIV    0x14
#define PO_LVI    0x15
#define PO_SR     0x16
#define PO_PICB   0x18
#define PO_CR     0x1B
#define GLOB_CNT  0x2C
#define GLOB_STA  0x30

#define CR_RPBM   (1u << 0)
#define CR_RR     (1u << 1)
#define SR_DCH    (1u << 0)
#define SR_CLEAR  0x1C          /* LVBCI | BCIS | FIFOE (write 1 to clear) */

#define BDL_ENTRIES  32
#define BUF_FRAMES   4096
#define BDL_IOC      (1u << 15)
#define BDL_BUP      (1u << 14)

struct bdl_entry {
    uint32_t addr;
    uint16_t samples;          /* 16-bit samples, i.e. frames * 2 */
    uint16_t flags;
} __attribute__((packed));

static bool present;
static uint16_t nam, nabm;
static struct dma_buffer bdl_mem, pcm_mem;
static spinlock_t lock = SPINLOCK_INIT;

static void delay_ms(uint64_t ms)
{
    uint64_t until = timer_uptime_ms() + ms;
    while (timer_uptime_ms() < until)
        cpu_pause();
}

static void stop_dma(void)
{
    outb(nabm + PO_CR, 0);
    outb(nabm + PO_CR, CR_RR);                 /* reset the PCM OUT box */
    for (int i = 0; i < 1000 && (inb(nabm + PO_CR) & CR_RR); i++)
        io_wait();
}

bool audio_init(void)
{
    struct pci_device *d = pci_find_class(0x04, 0x01, 0xFF, 0);
    if (!d || d->bars[0].type != PCI_BAR_IO || d->bars[1].type != PCI_BAR_IO) {
        klog("audio", "no AC'97 controller");
        return false;
    }
    nam = (uint16_t)d->bars[0].base;
    nabm = (uint16_t)d->bars[1].base;
    pci_enable_io(d);
    pci_enable_bus_master(d);

    /* Cold reset de-asserted, then wait for the primary codec. */
    outl(nabm + GLOB_CNT, 0x2);
    delay_ms(20);
    uint64_t until = timer_uptime_ms() + 500;
    while (!(inl(nabm + GLOB_STA) & (1u << 8)) && timer_uptime_ms() < until)
        cpu_pause();
    if (!(inl(nabm + GLOB_STA) & (1u << 8))) {
        klog("audio", "AC'97 codec not ready");
        return false;
    }

    outw(nam + MX_RESET, 0x1);
    delay_ms(10);
    outw(nam + MX_MASTER_VOL, 0x0000);         /* 0 dB, unmuted */
    outw(nam + MX_PCM_OUT_VOL, 0x0808);        /* 0 dB, unmuted */
    if (inw(nam + MX_EXT_ID) & 1) {            /* variable rate audio */
        outw(nam + MX_EXT_CTRL, inw(nam + MX_EXT_CTRL) | 1);
        outw(nam + MX_FRONT_RATE, AUDIO_RATE);
    }
    uint16_t rate = inw(nam + MX_FRONT_RATE);

    if (!dma_alloc(&bdl_mem, BDL_ENTRIES * sizeof(struct bdl_entry), true) ||
        !dma_alloc(&pcm_mem, (size_t)BDL_ENTRIES * BUF_FRAMES * 4, true)) {
        klog("audio", "out of DMA memory");
        return false;
    }
    stop_dma();
    present = true;
    klog("audio", "AC'97 at %02x:%02x.%u (NAM %#x, NABM %#x), %u Hz, 16-bit stereo",
         d->bus, d->dev, d->func, nam, nabm, rate);
    return true;
}

bool audio_available(void) { return present; }
const char *audio_device_name(void) { return present ? "AC'97" : "none"; }

/* Builds the BDL for `frames` already in pcm_mem and starts DMA.
 * Caller holds the lock and has stopped the engine. */
static void start_dma(size_t frames)
{
    memset((int16_t *)pcm_mem.virt + frames * 2, 0, AUDIO_TAIL_FRAMES * 4);
    frames += AUDIO_TAIL_FRAMES;
    struct bdl_entry *bdl = bdl_mem.virt;
    size_t left = frames;
    unsigned n = 0;
    while (left && n < BDL_ENTRIES) {
        size_t chunk = left < BUF_FRAMES ? left : BUF_FRAMES;
        bdl[n].addr = (uint32_t)(pcm_mem.phys + (uint64_t)n * BUF_FRAMES * 4);
        bdl[n].samples = (uint16_t)(chunk * 2);
        bdl[n].flags = 0;
        left -= chunk;
        n++;
    }
    bdl[n - 1].flags = BDL_IOC | BDL_BUP;     /* stop (play silence) at the end */

    outl(nabm + PO_BDBAR, (uint32_t)bdl_mem.phys);
    outb(nabm + PO_LVI, (uint8_t)(n - 1));
    outw(nabm + PO_SR, SR_CLEAR);
    outb(nabm + PO_CR, CR_RPBM);
}

long audio_play(const int16_t *samples, size_t frames)
{
    if (!present)
        return -19;
    if (frames > AUDIO_MAX_FRAMES)
        frames = AUDIO_MAX_FRAMES;
    if (frames == 0)
        return 0;
    uint64_t f = spin_lock_irqsave(&lock);
    stop_dma();
    memcpy(pcm_mem.virt, samples, frames * 4);
    start_dma(frames);
    spin_unlock_irqrestore(&lock, f);
    return (long)frames;
}

bool audio_playing(void)
{
    if (!present)
        return false;
    return !(inw(nabm + PO_SR) & SR_DCH) && (inb(nabm + PO_CR) & CR_RPBM);
}

long audio_beep(uint32_t freq_hz, uint32_t ms)
{
    if (!present)
        return -19;
    if (freq_hz < 20 || freq_hz > 20000)
        return -22;
    size_t frames = (size_t)AUDIO_RATE * ms / 1000;
    if (frames > AUDIO_MAX_FRAMES)
        frames = AUDIO_MAX_FRAMES;
    uint32_t half = AUDIO_RATE / (2 * freq_hz);
    if (half == 0)
        half = 1;

    /* Square wave written straight into the DMA area (integer only). */
    uint64_t f = spin_lock_irqsave(&lock);
    stop_dma();
    int16_t *out = pcm_mem.virt;
    for (size_t i = 0; i < frames; i++) {
        int16_t v = ((i / half) & 1) ? -8000 : 8000;
        out[2 * i] = v;
        out[2 * i + 1] = v;
    }
    start_dma(frames);
    spin_unlock_irqrestore(&lock, f);
    return (long)frames;
}
