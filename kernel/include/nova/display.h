/* NovaOS — double-buffered display.
 *
 * Everything is drawn into a back buffer in RAM; display_flush() copies
 * changed rectangles to the (write-combining) framebuffer. Reading the
 * framebuffer is never needed, and the screen never shows half a frame.
 */
#ifndef NOVA_DISPLAY_H
#define NOVA_DISPLAY_H

#include <stdbool.h>
#include <nova/gfx.h>

bool display_init(void);
struct surface *display_back_buffer(void);
void display_flush(struct rect r);

#endif
