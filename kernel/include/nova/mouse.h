/* NovaOS — pointer device state (USB HID boot mouse for now). */
#ifndef NOVA_MOUSE_H
#define NOVA_MOUSE_H

#include <stdint.h>

#define MOUSE_LEFT   (1u << 0)
#define MOUSE_RIGHT  (1u << 1)
#define MOUSE_MIDDLE (1u << 2)

struct mouse_state {
    int32_t  x, y;          /* clamped to the screen */
    uint32_t buttons;
    uint64_t events;
};

/* For drivers: relative motion + current button state. */
void mouse_report(int32_t dx, int32_t dy, uint32_t buttons);
void mouse_get(struct mouse_state *out);

#endif
