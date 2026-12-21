/* NovaOS — bitmap font description. Glyph rows are 1 byte (8 px) wide,
 * most significant bit = leftmost pixel. */
#ifndef NOVA_FONT_H
#define NOVA_FONT_H

#include <stdint.h>

struct nova_font {
    uint8_t width;
    uint8_t height;
    uint8_t first_char;
    uint8_t last_char;
    const uint8_t *glyphs;   /* (last_char - first_char + 1) * height bytes */
};

/* Terminus 8x16, ASCII 0x20..0x7E (kernel/graphics/font_terminus16.c). */
extern const struct nova_font font_terminus16;

#endif
