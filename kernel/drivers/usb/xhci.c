/* NovaOS — xHCI (USB 3.x) host controller driver.
 *
 * Scope (Phase 3.6):
 *  - one controller, polling mode (usb_poll() from the main loop),
 *  - devices on root hub ports (no external hubs yet), hot-plug attach,
 *  - control transfers on EP0, interrupt IN endpoints,
 *  - HID boot protocol keyboards and mice.
 *
 * All rings are one page (256 TRBs) with a link TRB at the end.
 */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <nova/dma.h>
#include <nova/heap.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/mouse.h>
#include <nova/pci.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/usb.h>
#include <nova/vmm.h>

/* ---------------------------------------------------------------- regs */

/* capability registers */
#define CAP_CAPLENGTH  0x00
#define CAP_HCIVERSION 0x02
#define CAP_HCSPARAMS1 0x04
#define CAP_HCSPARAMS2 0x08
#define CAP_HCCPARAMS1 0x10
#define CAP_DBOFF      0x14
#define CAP_RTSOFF     0x18

/* operational registers */
#define OP_USBCMD   0x00
#define OP_USBSTS   0x04
#define OP_PAGESIZE 0x08
#define OP_CRCR     0x18
#define OP_DCBAAP   0x30
#define OP_CONFIG   0x38
#define OP_PORTSC(n) (0x400 + 0x10 * ((n) - 1))

#define CMD_RS     (1u << 0)
#define CMD_HCRST  (1u << 1)
#define STS_HCH    (1u << 0)
#define STS_CNR    (1u << 11)

#define PORTSC_CCS (1u << 0)
#define PORTSC_PED (1u << 1)
#define PORTSC_PR  (1u << 4)
#define PORTSC_PP  (1u << 9)
#define PORTSC_SPEED(v) (((v) >> 10) & 0xF)
#define PORTSC_CSC (1u << 17)
#define PORTSC_PEC (1u << 18)
#define PORTSC_WRC (1u << 19)
#define PORTSC_OCC (1u << 20)
#define PORTSC_PRC (1u << 21)
#define PORTSC_PLC (1u << 22)
#define PORTSC_CEC (1u << 23)
#define PORTSC_CHANGE (PORTSC_CSC | PORTSC_PEC | PORTSC_WRC | PORTSC_OCC | \
                       PORTSC_PRC | PORTSC_PLC | PORTSC_CEC)

/* interrupter 0 (runtime base + 0x20) */
#define IR_IMAN   0x00
#define IR_IMOD   0x04
#define IR_ERSTSZ 0x08
#define IR_ERSTBA 0x10
#define IR_ERDP   0x18
#define ERDP_EHB  (1ull << 3)

/* ---------------------------------------------------------------- TRBs */

struct trb {
    uint64_t param;
    uint32_t status;
    uint32_t control;
} __attribute__((packed));

#define TRB_TYPE(t)     ((uint32_t)(t) << 10)
#define TRB_GET_TYPE(c) (((c) >> 10) & 0x3F)
#define TRB_CYCLE       (1u << 0)
#define TRB_TC          (1u << 1)    /* link: toggle cycle */
#define TRB_ISP         (1u << 2)
#define TRB_IOC         (1u << 5)
#define TRB_IDT         (1u << 6)

enum {
    TRB_NORMAL = 1, TRB_SETUP = 2, TRB_DATA = 3, TRB_STATUS = 4, TRB_LINK = 6,
    TRB_ENABLE_SLOT = 9, TRB_ADDRESS_DEVICE = 11, TRB_CONFIGURE_EP = 12,
    TRB_EVALUATE_CTX = 13,
    TRB_EV_TRANSFER = 32, TRB_EV_CMD_COMPLETE = 33, TRB_EV_PORT_CHANGE = 34,
};

#define CC_SUCCESS     1
#define CC_SHORT_PACKET 13

#define RING_TRBS 256

struct ring {
    struct trb *trbs;
    uint64_t phys;
    uint32_t enq;
    uint32_t cycle;
    struct dma_buffer mem;
};

/* ---------------------------------------------------------------- state */

#define MAX_SLOTS   64
#define MAX_PORTS   32
#define MAX_HID_EPS 2

enum hid_kind { HID_NONE, HID_KEYBOARD, HID_MOUSE };

struct hid_ep {
    enum hid_kind kind;
    uint8_t dci;
    uint16_t max_packet;
    struct ring ring;
    struct dma_buffer buf;
    uint8_t prev[8];          /* previous keyboard report */
    bool caps;
};

struct usb_device {
    bool used;
    uint8_t slot, port, speed;
    uint16_t vendor, product;
    uint8_t dev_class;
    char desc[48];
    struct ring ep0;
    struct dma_buffer in_ctx, out_ctx, scratch;
    struct hid_ep hid[MAX_HID_EPS];
    unsigned hid_count;
    /* control transfer completion */
    volatile bool ctl_done;
    volatile uint8_t ctl_cc;
};

static struct {
    bool present;
    volatile uint8_t *cap, *op, *rt, *db;
    uint32_t max_slots, max_ports;
    uint32_t ctx_size;
    bool ac64;
    struct dma_buffer dcbaa, scratch_array;
    struct ring cmd;
    struct dma_buffer evt_mem, erst;
    struct trb *evt;
    uint64_t evt_phys;
    uint32_t evt_deq, evt_cycle;
    /* last command completion */
    volatile bool cmd_done;
    volatile uint64_t cmd_trb;
    volatile uint8_t cmd_cc, cmd_slot;
    struct usb_device devs[MAX_SLOTS + 1];   /* indexed by slot id */
    bool port_attached[MAX_PORTS + 1];
    volatile uint32_t port_changed;           /* bitmask from events */
    uint32_t keyboards, mice, devices;
} x;

static inline uint32_t rd32(volatile uint8_t *b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void wr32(volatile uint8_t *b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }
static inline void wr64(volatile uint8_t *b, uint32_t o, uint64_t v)
{
    wr32(b, o, (uint32_t)v);
    wr32(b, o + 4, (uint32_t)(v >> 32));
}

static bool wait32(volatile uint8_t *b, uint32_t o, uint32_t mask, uint32_t val, uint64_t ms)
{
    uint64_t until = timer_uptime_ms() + ms;
    while ((rd32(b, o) & mask) != val) {
        if (timer_uptime_ms() > until)
            return false;
        cpu_pause();
    }
    return true;
}

/* ---------------------------------------------------------------- rings */

static bool ring_init(struct ring *r)
{
    if (!dma_alloc(&r->mem, RING_TRBS * sizeof(struct trb), !x.ac64))
        return false;
    r->trbs = r->mem.virt;
    r->phys = r->mem.phys;
    r->enq = 0;
    r->cycle = 1;
    return true;
}

/* Queues one TRB; returns its physical address. The cycle bit is written
 * last so the controller never sees a half-written TRB. */
static uint64_t ring_push(struct ring *r, uint64_t param, uint32_t status,
                          uint32_t control)
{
    struct trb *t = &r->trbs[r->enq];
    uint64_t phys = r->phys + r->enq * sizeof(struct trb);
    t->param = param;
    t->status = status;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    t->control = (control & ~TRB_CYCLE) | r->cycle;

    if (++r->enq == RING_TRBS - 1) {
        struct trb *link = &r->trbs[r->enq];
        link->param = r->phys;
        link->status = 0;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        link->control = TRB_TYPE(TRB_LINK) | TRB_TC | r->cycle;
        r->enq = 0;
        r->cycle ^= 1;
    }
    return phys;
}

static void ring_doorbell(uint32_t slot, uint32_t target)
{
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    wr32(x.db, slot * 4, target);
}

/* ---------------------------------------------------------------- events */

static void handle_hid_report(struct usb_device *d, struct hid_ep *ep, uint32_t len);

static void handle_event(const struct trb *ev)
{
    uint32_t type = TRB_GET_TYPE(ev->control);
    uint8_t cc = ev->status >> 24;

    if (type == TRB_EV_CMD_COMPLETE) {
        x.cmd_trb = ev->param;
        x.cmd_cc = cc;
        x.cmd_slot = ev->control >> 24;
        x.cmd_done = true;
    } else if (type == TRB_EV_PORT_CHANGE) {
        uint32_t port = (uint32_t)(ev->param >> 24) & 0xFF;
        if (port && port <= MAX_PORTS)
            x.port_changed |= 1u << port;
    } else if (type == TRB_EV_TRANSFER) {
        uint8_t slot = ev->control >> 24;
        uint8_t epid = (ev->control >> 16) & 0x1F;
        if (!slot || slot > MAX_SLOTS || !x.devs[slot].used)
            return;
        struct usb_device *d = &x.devs[slot];
        if (epid == 1) {
            d->ctl_cc = cc;
            d->ctl_done = true;
            return;
        }
        for (unsigned i = 0; i < d->hid_count; i++) {
            struct hid_ep *ep = &d->hid[i];
            if (ep->dci != epid)
                continue;
            if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET)
                handle_hid_report(d, ep, ep->max_packet - (ev->status & 0xFFFFFF));
            else
                klog("usb", "slot %u ep %u: transfer error cc=%u", slot, epid, cc);
            /* Re-arm the endpoint for the next report. */
            ring_push(&ep->ring, ep->buf.phys, ep->max_packet,
                      TRB_TYPE(TRB_NORMAL) | TRB_IOC | TRB_ISP);
            ring_doorbell(slot, ep->dci);
        }
    }
}

static void process_events(void)
{
    bool any = false;
    for (;;) {
        struct trb *t = &x.evt[x.evt_deq];
        if ((t->control & TRB_CYCLE) != x.evt_cycle)
            break;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        struct trb ev = *t;
        if (++x.evt_deq == RING_TRBS) {
            x.evt_deq = 0;
            x.evt_cycle ^= 1;
        }
        any = true;
        handle_event(&ev);
    }
    if (any)
        wr64(x.rt, 0x20 + IR_ERDP,
             (x.evt_phys + x.evt_deq * sizeof(struct trb)) | ERDP_EHB);
}

/* ---------------------------------------------------------------- commands */

/* Issues a command and waits for its completion event. Returns the
 * completion code (0 on timeout); *slot_out gets the slot id field. */
static uint8_t command(uint64_t param, uint32_t control, uint8_t *slot_out)
{
    x.cmd_done = false;
    uint64_t trb = ring_push(&x.cmd, param, 0, control);
    ring_doorbell(0, 0);
    uint64_t until = timer_uptime_ms() + 1000;
    while (!(x.cmd_done && x.cmd_trb == trb)) {
        process_events();
        if (timer_uptime_ms() > until) {
            klog("usb", "command type %u timed out", (control >> 10) & 0x3F);
            return 0;
        }
        cpu_pause();
    }
    if (slot_out)
        *slot_out = x.cmd_slot;
    return x.cmd_cc;
}

/* ---------------------------------------------------------------- contexts */

static uint32_t *in_ctx(struct usb_device *d, unsigned index)  /* 0 = ICC */
{
    return (uint32_t *)((uint8_t *)d->in_ctx.virt + index * x.ctx_size);
}

/* Input context entry for device context index `dci` (0 = slot). */
static uint32_t *in_dev_ctx(struct usb_device *d, unsigned dci)
{
    return in_ctx(d, dci + 1);
}

/* ---------------------------------------------------------------- control */

static int control(struct usb_device *d, uint8_t reqtype, uint8_t req,
                   uint16_t value, uint16_t index, uint16_t len, void *out)
{
    bool in = reqtype & 0x80;
    uint64_t setup = reqtype | ((uint64_t)req << 8) | ((uint64_t)value << 16) |
                     ((uint64_t)index << 32) | ((uint64_t)len << 48);
    uint32_t trt = len ? (in ? 3u : 2u) : 0u;

    if (!in && len)
        memcpy(d->scratch.virt, out, len);

    d->ctl_done = false;
    ring_push(&d->ep0, setup, 8, TRB_TYPE(TRB_SETUP) | TRB_IDT | (trt << 16));
    if (len)
        ring_push(&d->ep0, d->scratch.phys, len,
                  TRB_TYPE(TRB_DATA) | (in ? (1u << 16) : 0));
    ring_push(&d->ep0, 0, 0, TRB_TYPE(TRB_STATUS) | TRB_IOC |
              ((len && in) ? 0 : (1u << 16)));
    ring_doorbell(d->slot, 1);

    uint64_t until = timer_uptime_ms() + 1000;
    while (!d->ctl_done) {
        process_events();
        if (timer_uptime_ms() > until) {
            klog("usb", "slot %u: control request %#x timed out", d->slot, req);
            return -1;
        }
        cpu_pause();
    }
    if (d->ctl_cc != CC_SUCCESS && d->ctl_cc != CC_SHORT_PACKET) {
        klog("usb", "slot %u: control request %#x failed, cc=%u", d->slot, req,
             d->ctl_cc);
        return -2;
    }
    if (in && len && out)
        memcpy(out, d->scratch.virt, len);
    return 0;
}

/* ---------------------------------------------------------------- HID */

static const char hid_normal[0x39] = {
    [0x04] = 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
    'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
    [0x1E] = '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    [0x28] = '\n', [0x29] = 27, [0x2A] = '\b', [0x2B] = '\t', [0x2C] = ' ',
    [0x2D] = '-', '=', '[', ']', '\\', 0, ';', '\'', '`', ',', '.', '/',
};

static const char hid_shift[0x39] = {
    [0x04] = 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
    'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
    [0x1E] = '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    [0x28] = '\n', [0x29] = 27, [0x2A] = '\b', [0x2B] = '\t', [0x2C] = ' ',
    [0x2D] = '_', '+', '{', '}', '|', 0, ':', '"', '~', '<', '>', '?',
};

#define HID_CAPS_LOCK 0x39

static void hid_keyboard(struct hid_ep *ep, const uint8_t *r)
{
    bool shift = r[0] & 0x22;
    unsigned mods = (shift ? KEYMOD_SHIFT : 0) | ((r[0] & 0x11) ? KEYMOD_CTRL : 0) |
                    ((r[0] & 0x44) ? KEYMOD_ALT : 0);
    for (int i = 2; i < 8; i++) {
        uint8_t code = r[i];
        if (code < 4)
            continue;                         /* none / rollover error */
        bool was_down = false;
        for (int j = 2; j < 8; j++)
            if (ep->prev[j] == code)
                was_down = true;
        if (was_down)
            continue;                         /* only new presses */
        if (code == HID_CAPS_LOCK) {
            ep->caps = !ep->caps;
            continue;
        }
        static const uint8_t hid_special[] = {           /* usage 0x49..0x52 */
            KEY_INSERT, KEY_HOME, KEY_PGUP, KEY_DELETE, KEY_END, KEY_PGDN,
            KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP,
        };
        if (code >= 0x49 && code <= 0x52) {
            keyboard_push_key((char)hid_special[code - 0x49], (char)hid_special[code - 0x49], mods);
            continue;
        }
        if (code >= 0x3A && code <= 0x45) {             /* F1..F12 */
            keyboard_push_key((char)(KEY_F1 + code - 0x3A), (char)(KEY_F1 + code - 0x3A), mods);
            continue;
        }
        if (code >= sizeof(hid_normal))
            continue;
        char c = shift ? hid_shift[code] : hid_normal[code];
        if (ep->caps && c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        else if (ep->caps && c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c) {
            klog("usbkbd", "key '%c' (usage %#x, mods %#x)", c >= ' ' ? c : '?', code, mods);
            keyboard_push_key(hid_normal[code], c, mods);
        }
    }
    memcpy(ep->prev, r, 8);
}

static void handle_hid_report(struct usb_device *d, struct hid_ep *ep, uint32_t len)
{
    (void)d;
    const uint8_t *r = ep->buf.virt;
    if (ep->kind == HID_KEYBOARD && len >= 8)
        hid_keyboard(ep, r);
    else if (ep->kind == HID_MOUSE && len >= 3)
        mouse_report((int8_t)r[1], (int8_t)r[2], r[0] & 7);
}

/* ---------------------------------------------------------------- enumeration */

static uint16_t default_mps0(uint8_t speed)
{
    switch (speed) {
    case 2:  return 8;      /* low speed */
    case 3:  return 64;     /* high speed */
    case 4:
    case 5:  return 512;    /* super speed */
    default: return 8;      /* full speed: 8 is always safe, fixed later */
    }
}

static const char *speed_name(uint8_t speed)
{
    static const char *const n[] = { "?", "full", "low", "high", "super", "super+" };
    return speed < 6 ? n[speed] : "?";
}

static bool port_reset(uint32_t port)
{
    uint32_t sc = rd32(x.op, OP_PORTSC(port));
    if (sc & PORTSC_PED)
        return true;                          /* USB3: enabled by link training */
    /* Keep PP, don't write 1 to PED (disables) or to change bits. */
    wr32(x.op, OP_PORTSC(port), (sc & ~(PORTSC_PED | PORTSC_CHANGE)) | PORTSC_PR);
    if (!wait32(x.op, OP_PORTSC(port), PORTSC_PRC, PORTSC_PRC, 500))
        return false;
    sc = rd32(x.op, OP_PORTSC(port));
    wr32(x.op, OP_PORTSC(port), (sc & ~(PORTSC_PED | PORTSC_CHANGE)) | PORTSC_PRC);
    return rd32(x.op, OP_PORTSC(port)) & PORTSC_PED;
}

static uint8_t interval_for(uint8_t speed, uint8_t b_interval)
{
    if (speed >= 3)                           /* HS/SS: 2^(bInterval-1) uframes */
        return b_interval ? (uint8_t)(b_interval - 1) : 0;
    /* FS/LS: bInterval in ms -> 2^n * 125 us */
    uint32_t frames = (uint32_t)(b_interval ? b_interval : 1) * 8;
    uint8_t n = 0;
    while ((1u << (n + 1)) <= frames)
        n++;
    if (n < 3) n = 3;
    if (n > 10) n = 10;
    return n;
}

static bool setup_hid_endpoint(struct usb_device *d, enum hid_kind kind,
                               uint8_t ep_addr, uint16_t mps, uint8_t b_interval)
{
    if (d->hid_count >= MAX_HID_EPS)
        return false;
    struct hid_ep *ep = &d->hid[d->hid_count];
    ep->kind = kind;
    ep->dci = (uint8_t)((ep_addr & 0xF) * 2 + 1);   /* IN endpoint */
    ep->max_packet = mps > 64 ? 64 : mps;
    if (!ring_init(&ep->ring) || !dma_alloc(&ep->buf, 4096, !x.ac64))
        return false;

    memset(d->in_ctx.virt, 0, d->in_ctx.size);
    uint32_t *icc = in_ctx(d, 0);
    icc[1] = 1u | (1u << ep->dci);                  /* add slot + endpoint */

    uint32_t *slot = in_dev_ctx(d, 0);
    const uint32_t *out_slot = d->out_ctx.virt;
    memcpy(slot, out_slot, x.ctx_size);
    uint32_t entries = (slot[0] >> 27) & 0x1F;
    if (ep->dci > entries)
        entries = ep->dci;
    slot[0] = (slot[0] & ~(0x1Fu << 27)) | (entries << 27);

    uint32_t *epc = in_dev_ctx(d, ep->dci);
    epc[0] = (uint32_t)interval_for(d->speed, b_interval) << 16;
    epc[1] = (3u << 1) | (7u << 3) | ((uint32_t)mps << 16);  /* CErr, Interrupt IN */
    epc[2] = (uint32_t)ep->ring.phys | 1;                    /* DCS = 1 */
    epc[3] = (uint32_t)(ep->ring.phys >> 32);
    epc[4] = mps | ((uint32_t)mps << 16);                    /* avg TRB len, max ESIT */

    uint8_t cc = command(d->in_ctx.phys, TRB_TYPE(TRB_CONFIGURE_EP) |
                         ((uint32_t)d->slot << 24), NULL);
    if (cc != CC_SUCCESS) {
        klog("usb", "slot %u: Configure Endpoint failed (cc=%u)", d->slot, cc);
        return false;
    }
    d->hid_count++;

    /* Arm the endpoint. */
    ring_push(&ep->ring, ep->buf.phys, ep->max_packet,
              TRB_TYPE(TRB_NORMAL) | TRB_IOC | TRB_ISP);
    ring_doorbell(d->slot, ep->dci);
    return true;
}

/* Walks the configuration descriptor and sets up HID boot interfaces. */
static void configure_device(struct usb_device *d)
{
    uint8_t cfg[256];
    if (control(d, 0x80, 6, 0x0200, 0, 9, cfg))       /* GET_DESCRIPTOR(config) */
        return;
    uint16_t total = (uint16_t)(cfg[2] | (cfg[3] << 8));
    if (total > sizeof(cfg))
        total = sizeof(cfg);
    if (control(d, 0x80, 6, 0x0200, 0, total, cfg))
        return;
    if (control(d, 0x00, 9, cfg[5], 0, 0, NULL))       /* SET_CONFIGURATION */
        return;

    uint8_t iface = 0, iface_class = 0, iface_sub = 0, iface_proto = 0;
    for (unsigned off = 0; off + 2 <= total && cfg[off] >= 2; off += cfg[off]) {
        const uint8_t *desc = &cfg[off];
        if (desc[1] == 4 && desc[0] >= 9) {            /* interface */
            iface = desc[2];
            iface_class = desc[5];
            iface_sub = desc[6];
            iface_proto = desc[7];
        } else if (desc[1] == 5 && desc[0] >= 7) {     /* endpoint */
            bool is_in = desc[2] & 0x80;
            bool is_int = (desc[3] & 3) == 3;
            if (iface_class != 3 || iface_sub != 1 || !is_in || !is_int)
                continue;
            if (iface_proto != 1 && iface_proto != 2)
                continue;
            enum hid_kind kind = iface_proto == 1 ? HID_KEYBOARD : HID_MOUSE;
            control(d, 0x21, 0x0B, 0, iface, 0, NULL);  /* SET_PROTOCOL(boot) */
            control(d, 0x21, 0x0A, 0, iface, 0, NULL);  /* SET_IDLE(0); may stall */
            uint16_t mps = (uint16_t)((desc[4] | (desc[5] << 8)) & 0x7FF);
            if (setup_hid_endpoint(d, kind, desc[2], mps, desc[6])) {
                if (kind == HID_KEYBOARD)
                    x.keyboards++;
                else
                    x.mice++;
                klog("usb", "slot %u: HID boot %s ready (iface %u, ep %#x, %u B)",
                     d->slot, kind == HID_KEYBOARD ? "keyboard" : "mouse",
                     iface, desc[2], mps);
            }
        }
    }
}

static void attach_port(uint32_t port)
{
    uint32_t sc = rd32(x.op, OP_PORTSC(port));
    if (!(sc & PORTSC_CCS) || x.port_attached[port])
        return;
    if (!port_reset(port)) {
        klog("usb", "port %u: reset failed (PORTSC %#x)", port, rd32(x.op, OP_PORTSC(port)));
        return;
    }
    uint8_t speed = (uint8_t)PORTSC_SPEED(rd32(x.op, OP_PORTSC(port)));

    uint8_t slot_id = 0;
    uint8_t cc = command(0, TRB_TYPE(TRB_ENABLE_SLOT), &slot_id);
    if (cc != CC_SUCCESS || !slot_id || slot_id > MAX_SLOTS) {
        klog("usb", "port %u: Enable Slot failed (cc=%u)", port, cc);
        return;
    }
    struct usb_device *d = &x.devs[slot_id];
    memset(d, 0, sizeof(*d));
    d->slot = slot_id;
    d->port = (uint8_t)port;
    d->speed = speed;
    if (!dma_alloc(&d->in_ctx, 4096, !x.ac64) || !dma_alloc(&d->out_ctx, 4096, !x.ac64) ||
        !dma_alloc(&d->scratch, 4096, !x.ac64) || !ring_init(&d->ep0)) {
        klog("usb", "port %u: out of DMA memory", port);
        return;
    }
    d->used = true;
    ((uint64_t *)x.dcbaa.virt)[slot_id] = d->out_ctx.phys;

    /* Input context: slot + EP0. */
    uint16_t mps0 = default_mps0(speed);
    uint32_t *icc = in_ctx(d, 0);
    icc[1] = 3;                                         /* A0 | A1 */
    uint32_t *slot = in_dev_ctx(d, 0);
    slot[0] = ((uint32_t)speed << 20) | (1u << 27);     /* 1 context entry */
    slot[1] = port << 16;                               /* root hub port */
    uint32_t *ep0 = in_dev_ctx(d, 1);
    ep0[1] = (3u << 1) | (4u << 3) | ((uint32_t)mps0 << 16);   /* CErr, Control */
    ep0[2] = (uint32_t)d->ep0.phys | 1;
    ep0[3] = (uint32_t)(d->ep0.phys >> 32);
    ep0[4] = 8;

    cc = command(d->in_ctx.phys, TRB_TYPE(TRB_ADDRESS_DEVICE) | ((uint32_t)slot_id << 24), NULL);
    if (cc != CC_SUCCESS) {
        klog("usb", "port %u: Address Device failed (cc=%u)", port, cc);
        d->used = false;
        return;
    }

    uint8_t dd[18];
    if (control(d, 0x80, 6, 0x0100, 0, 8, dd))        /* first 8 bytes */
        return;
    if (dd[7] && dd[7] != mps0) {                       /* fix EP0 max packet */
        memset(d->in_ctx.virt, 0, d->in_ctx.size);
        in_ctx(d, 0)[1] = 2;                            /* A1: EP0 */
        ep0 = in_dev_ctx(d, 1);
        memcpy(ep0, (uint8_t *)d->out_ctx.virt + x.ctx_size, x.ctx_size);
        ep0[1] = (ep0[1] & 0xFFFF) | ((uint32_t)dd[7] << 16);
        command(d->in_ctx.phys, TRB_TYPE(TRB_EVALUATE_CTX) | ((uint32_t)slot_id << 24), NULL);
    }
    if (control(d, 0x80, 6, 0x0100, 0, 18, dd))
        return;
    d->vendor = (uint16_t)(dd[8] | (dd[9] << 8));
    d->product = (uint16_t)(dd[10] | (dd[11] << 8));
    d->dev_class = dd[4];
    x.port_attached[port] = true;
    x.devices++;
    klog("usb", "port %u: %s-speed device %04x:%04x (class %#x) -> slot %u",
         port, speed_name(speed), d->vendor, d->product, d->dev_class, slot_id);

    configure_device(d);
}

static void handle_port_changes(void)
{
    uint32_t changed = __atomic_exchange_n(&x.port_changed, 0, __ATOMIC_ACQ_REL);
    for (uint32_t port = 1; port <= x.max_ports && changed; port++) {
        if (!(changed & (1u << port)))
            continue;
        changed &= ~(1u << port);
        uint32_t sc = rd32(x.op, OP_PORTSC(port));
        /* Acknowledge the change bits (RW1C), never touching PED. */
        wr32(x.op, OP_PORTSC(port), (sc & ~PORTSC_PED) | (sc & PORTSC_CHANGE));
        if ((sc & PORTSC_CCS) && !x.port_attached[port]) {
            klog("usb", "port %u: device connected", port);
            attach_port(port);
        } else if (!(sc & PORTSC_CCS) && x.port_attached[port]) {
            klog("usb", "port %u: device disconnected", port);
            x.port_attached[port] = false;
            for (uint32_t s = 1; s <= MAX_SLOTS; s++)
                if (x.devs[s].used && x.devs[s].port == port)
                    x.devs[s].used = false;      /* slot is not reused yet */
        }
    }
}

/* ---------------------------------------------------------------- init */

static void legacy_handoff(void)
{
    uint32_t hcc = rd32(x.cap, CAP_HCCPARAMS1);
    uint32_t off = (hcc >> 16) * 4;
    for (int guard = 0; off && guard < 64; guard++) {
        uint32_t v = rd32(x.cap, off);
        if ((v & 0xFF) == 1) {                          /* USB legacy support */
            wr32(x.cap, off, v | (1u << 24));           /* OS owned */
            if (!wait32(x.cap, off, 1u << 16, 0, 1000))
                klog("usb", "BIOS did not release the xHCI controller");
            /* Disable SMIs from the legacy support control register. */
            wr32(x.cap, off + 4, rd32(x.cap, off + 4) & 0xFFFF1FEEu);
            return;
        }
        uint32_t next = (v >> 8) & 0xFF;
        off = next ? off + next * 4 : 0;
    }
}

static bool controller_init(struct pci_device *pci)
{
    struct pci_bar *bar = &pci->bars[0];
    if (bar->type != PCI_BAR_MMIO)
        return false;
    pci_enable_mmio(pci);
    pci_enable_bus_master(pci);
    x.cap = vmm_map_mmio(bar->base, bar->size);
    x.op = x.cap + (rd32(x.cap, CAP_CAPLENGTH) & 0xFF);
    x.rt = x.cap + (rd32(x.cap, CAP_RTSOFF) & ~0x1Fu);
    x.db = x.cap + (rd32(x.cap, CAP_DBOFF) & ~0x3u);

    uint32_t hcs1 = rd32(x.cap, CAP_HCSPARAMS1);
    uint32_t hcs2 = rd32(x.cap, CAP_HCSPARAMS2);
    uint32_t hcc = rd32(x.cap, CAP_HCCPARAMS1);
    x.max_slots = hcs1 & 0xFF;
    if (x.max_slots > MAX_SLOTS)
        x.max_slots = MAX_SLOTS;
    x.max_ports = (hcs1 >> 24) & 0xFF;
    if (x.max_ports > MAX_PORTS)
        x.max_ports = MAX_PORTS;
    x.ac64 = hcc & 1;
    x.ctx_size = (hcc & (1u << 2)) ? 64 : 32;
    uint32_t scratch = ((hcs2 >> 21) & 0x1F) << 5 | ((hcs2 >> 27) & 0x1F);

    legacy_handoff();

    /* Halt, then reset. */
    wr32(x.op, OP_USBCMD, rd32(x.op, OP_USBCMD) & ~CMD_RS);
    if (!wait32(x.op, OP_USBSTS, STS_HCH, STS_HCH, 100))
        klog("usb", "controller did not halt");
    wr32(x.op, OP_USBCMD, CMD_HCRST);
    if (!wait32(x.op, OP_USBCMD, CMD_HCRST, 0, 1000) ||
        !wait32(x.op, OP_USBSTS, STS_CNR, 0, 1000)) {
        klog("usb", "controller reset timed out");
        return false;
    }

    wr32(x.op, OP_CONFIG, x.max_slots);

    if (!dma_alloc(&x.dcbaa, 4096, !x.ac64))
        return false;
    if (scratch) {
        if (!dma_alloc(&x.scratch_array, 4096, !x.ac64))
            return false;
        uint64_t *arr = x.scratch_array.virt;
        for (uint32_t i = 0; i < scratch && i < 512; i++) {
            struct dma_buffer page;
            if (!dma_alloc(&page, 4096, !x.ac64))
                return false;
            arr[i] = page.phys;
        }
        ((uint64_t *)x.dcbaa.virt)[0] = x.scratch_array.phys;
    }
    wr64(x.op, OP_DCBAAP, x.dcbaa.phys);

    if (!ring_init(&x.cmd))
        return false;
    wr64(x.op, OP_CRCR, x.cmd.phys | 1);                /* RCS = 1 */

    /* Event ring: one segment + its segment table. */
    if (!dma_alloc(&x.evt_mem, RING_TRBS * sizeof(struct trb), !x.ac64) ||
        !dma_alloc(&x.erst, 4096, !x.ac64))
        return false;
    x.evt = x.evt_mem.virt;
    x.evt_phys = x.evt_mem.phys;
    x.evt_deq = 0;
    x.evt_cycle = 1;
    uint64_t *erst = x.erst.virt;
    erst[0] = x.evt_phys;
    erst[1] = RING_TRBS;
    wr32(x.rt, 0x20 + IR_ERSTSZ, 1);
    wr64(x.rt, 0x20 + IR_ERDP, x.evt_phys);
    wr64(x.rt, 0x20 + IR_ERSTBA, x.erst.phys);

    wr32(x.op, OP_USBCMD, CMD_RS);
    if (!wait32(x.op, OP_USBSTS, STS_HCH, 0, 100)) {
        klog("usb", "controller did not start");
        return false;
    }

    uint16_t ver = (uint16_t)(rd32(x.cap, 0) >> 16);
    klog("usb", "xHCI %x.%02x at %02x:%02x.%u: %u slots, %u ports, %u-byte contexts, "
         "%u scratchpad(s), 64-bit: %s", ver >> 8, ver & 0xFF, pci->bus, pci->dev,
         pci->func, x.max_slots, x.max_ports, x.ctx_size, scratch, x.ac64 ? "yes" : "no");
    return true;
}

bool usb_init(void)
{
    struct pci_device *pci = pci_find_class(0x0C, 0x03, 0x30, 0);
    if (!pci) {
        klog("usb", "no xHCI controller");
        return false;
    }
    if (!controller_init(pci)) {
        klog("usb", "xHCI initialisation failed");
        return false;
    }
    x.present = true;

    /* Ports may need a moment after the reset to report connections. */
    uint64_t until = timer_uptime_ms() + 100;
    while (timer_uptime_ms() < until)
        process_events();
    for (uint32_t port = 1; port <= x.max_ports; port++)
        attach_port(port);
    x.port_changed = 0;   /* connections handled above */
    return true;
}

void usb_poll(void)
{
    if (!x.present)
        return;
    process_events();
    if (x.port_changed)
        handle_port_changes();
}

void usb_get_info(struct usb_info *out)
{
    out->present = x.present;
    out->ports = x.max_ports;
    out->devices = x.devices;
    out->keyboards = x.keyboards;
    out->mice = x.mice;
}

void usb_list(void)
{
    if (!x.present) {
        kprintf("no USB controller\n");
        return;
    }
    for (uint32_t s = 1; s <= MAX_SLOTS; s++) {
        struct usb_device *d = &x.devs[s];
        if (!d->used)
            continue;
        kprintf("slot %u port %u: %04x:%04x %s-speed", s, d->port, d->vendor,
                d->product, speed_name(d->speed));
        for (unsigned i = 0; i < d->hid_count; i++)
            kprintf(" [%s]", d->hid[i].kind == HID_KEYBOARD ? "keyboard" : "mouse");
        kprintf("\n");
    }
}
