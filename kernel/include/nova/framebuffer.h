/* NovaOS — linear framebuffer primitives. Colours are given as 0xRRGGBB and
 * converted to the native pixel layout reported by the bootloader. */
#ifndef NOVA_FRAMEBUFFER_H
#define NOVA_FRAMEBUFFER_H

#include <stdbool.h>
#include <stdint.h>
#include <nova/boot.h>

bool fb_init(const struct boot_framebuffer *fb);
bool fb_available(void);
uint32_t fb_width(void);
uint32_t fb_height(void);

void fb_put_pixel(uint32_t x, uint32_t y, uint32_t rgb);
void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);
void fb_clear(uint32_t rgb);
/* Moves the rows [src_y, src_y + h) to dst_y (used for scrolling). */
void fb_move_rows(uint32_t dst_y, uint32_t src_y, uint32_t h);
/* Copies the rectangle (x, y, w, h) of a full-screen 0x00RRGGBB buffer to
 * the same position on screen, converting the pixel format if needed. */
void fb_blit_xrgb(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                  const uint32_t *src, uint32_t src_stride);

#endif
