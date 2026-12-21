/* NovaOS — windows owned by user processes.
 *
 * The desktop thread is the only one that touches the window manager. User
 * system calls talk to it through `struct uwin`:
 *   create  -> request flag, the desktop thread makes the window,
 *   present -> pixels copied into a pending buffer, picked up next frame,
 *   events  -> per-window queue filled by the desktop thread.
 */
#ifndef NOVA_UWIN_H
#define NOVA_UWIN_H

#include <stdint.h>

#define UWIN_MAX_W 1024
#define UWIN_MAX_H 680

struct nova_event {
    uint32_t type;
    int32_t  x, y;
    uint32_t data;
};

struct process;

int64_t uwin_create(struct process *p, int32_t w, int32_t h, const char *title);
/* `count` = number of pixels in `pixels` (already validated), must be w*h. */
int64_t uwin_present(struct process *p, uint32_t handle, const uint32_t *pixels,
                     uint64_t count);
int64_t uwin_poll_event(struct process *p, uint32_t handle, struct nova_event *out);
int64_t uwin_destroy(struct process *p, uint32_t handle);
/* Process is gone: its windows are closed by the desktop thread. */
void uwin_process_exit(struct process *p);
/* Desktop thread, every frame. */
void uwin_service(void);
/* False in text mode (no desktop running). */
void uwin_set_desktop_running(void);

#endif
