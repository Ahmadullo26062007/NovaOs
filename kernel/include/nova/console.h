/* NovaOS — text console rendered on the framebuffer. */
#ifndef NOVA_CONSOLE_H
#define NOVA_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>

/* Default palette (0xRRGGBB). */
#define CONSOLE_BG        0x0b1020u
#define CONSOLE_FG        0xd8dee9u
#define CONSOLE_ACCENT    0x5ec8ffu
#define CONSOLE_OK        0x7ddc8cu
#define CONSOLE_DIM       0x6b7590u

bool console_init(void);        /* requires fb_init() first */
bool console_ready(void);
void console_clear(void);
void console_putc(char c);
void console_write(const char *s);

void console_set_color(uint32_t fg, uint32_t bg);
/* Integer glyph scaling (1 = 8x16, 2 = 16x32, ...). Starts a new line if
 * the cursor is not at column 0. */
void console_set_scale(uint32_t scale);
/* Writes one line horizontally centred at the current scale. */
void console_write_centered(const char *s);
/* Moves the cursor to a pixel row (top margin is not applied). */
void console_set_y(uint32_t y);
uint32_t console_line_height(void);
uint32_t console_glyph_width(void);
/* Draws text at a pixel position without moving the cursor ('\n' is not
 * interpreted). Uses the current scale. */
void console_draw_at(uint32_t x, uint32_t y, const char *s, uint32_t fg,
                     uint32_t bg);

#endif
