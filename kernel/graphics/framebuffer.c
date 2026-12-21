/* NovaOS — linear framebuffer driver.
 *
 * Phase 1 supports 32 bits-per-pixel direct-colour framebuffers, which is
 * what Limine provides on QEMU (BIOS and UEFI) and on virtually all modern
 * GOP implementations. Other depths are rejected explicitly instead of
 * drawing garbage.
 */
#include <stddef.h>
#include <stdint.h>
#include <nova/framebuffer.h>
#include <nova/kprintf.h>
#include <nova/string.h>

static struct boot_framebuffer fb;
static bool fb_ok;

static inline uint32_t channel(uint32_t value8, uint8_t size, uint8_t shift)
{
    /* Scale an 8-bit channel to the native channel size, then position it. */
    uint32_t v = size >= 8 ? value8 << (size - 8) : value8 >> (8 - size);
    return v << shift;
}

static inline uint32_t to_native(uint32_t rgb)
{
    return channel((rgb >> 16) & 0xff, fb.red_size, fb.red_shift) |
           channel((rgb >> 8) & 0xff, fb.green_size, fb.green_shift) |
           channel(rgb & 0xff, fb.blue_size, fb.blue_shift);
}

bool fb_init(const struct boot_framebuffer *info)
{
    fb_ok = false;
    if (!info || !info->address)
        return false;
    if (info->bpp != 32) {
        klog("fb", "unsupported framebuffer depth: %u bpp", info->bpp);
        return false;
    }
    fb = *info;
    fb_ok = true;
    return true;
}

bool fb_available(void) { return fb_ok; }
uint32_t fb_width(void) { return fb_ok ? (uint32_t)fb.width : 0; }
uint32_t fb_height(void) { return fb_ok ? (uint32_t)fb.height : 0; }

static inline volatile uint32_t *row_ptr(uint32_t y)
{
    return (volatile uint32_t *)((uint8_t *)fb.address + (uint64_t)y * fb.pitch);
}

void fb_put_pixel(uint32_t x, uint32_t y, uint32_t rgb)
{
    if (!fb_ok || x >= fb.width || y >= fb.height)
        return;
    row_ptr(y)[x] = to_native(rgb);
}

void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    if (!fb_ok || x >= fb.width || y >= fb.height)
        return;
    if (w > fb.width - x)
        w = (uint32_t)fb.width - x;
    if (h > fb.height - y)
        h = (uint32_t)fb.height - y;

    uint32_t px = to_native(rgb);
    for (uint32_t row = 0; row < h; row++) {
        volatile uint32_t *p = row_ptr(y + row) + x;
        for (uint32_t col = 0; col < w; col++)
            p[col] = px;
    }
}

void fb_clear(uint32_t rgb)
{
    fb_fill_rect(0, 0, fb_width(), fb_height(), rgb);
}

void fb_move_rows(uint32_t dst_y, uint32_t src_y, uint32_t h)
{
    if (!fb_ok || dst_y >= fb.height || src_y >= fb.height)
        return;
    uint32_t max = (uint32_t)fb.height - (dst_y > src_y ? dst_y : src_y);
    if (h > max)
        h = max;
    memmove((uint8_t *)fb.address + (uint64_t)dst_y * fb.pitch,
            (uint8_t *)fb.address + (uint64_t)src_y * fb.pitch,
            (size_t)h * fb.pitch);
}

void fb_blit_xrgb(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                  const uint32_t *src, uint32_t src_stride)
{
    if (!fb_ok || x >= fb.width || y >= fb.height)
        return;
    if (w > fb.width - x)
        w = (uint32_t)fb.width - x;
    if (h > fb.height - y)
        h = (uint32_t)fb.height - y;

    bool native = fb.red_size == 8 && fb.red_shift == 16 && fb.green_size == 8 &&
                  fb.green_shift == 8 && fb.blue_size == 8 && fb.blue_shift == 0;
    for (uint32_t row = 0; row < h; row++) {
        const uint32_t *s = src + (uint64_t)(y + row) * src_stride + x;
        volatile uint32_t *d = row_ptr(y + row) + x;
        if (native) {
            memcpy((void *)d, s, (size_t)w * 4);
        } else {
            for (uint32_t i = 0; i < w; i++)
                d[i] = to_native(s[i]);
        }
    }
}
