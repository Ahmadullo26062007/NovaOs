/* NovaOS — USB host support (xHCI) with HID boot keyboard and mouse. */
#ifndef NOVA_USB_H
#define NOVA_USB_H

#include <stdbool.h>
#include <stdint.h>

/* Initialises the first xHCI controller and enumerates attached devices.
 * Returns false if there is no usable controller. */
bool usb_init(void);
/* Processes pending controller events (input reports, hot-plug).
 * Called regularly from the main loop. */
void usb_poll(void);

struct usb_info {
    bool     present;
    uint32_t ports;
    uint32_t devices;
    uint32_t keyboards, mice;
};
void usb_get_info(struct usb_info *out);
/* Prints one line per device through kprintf (shell "lsusb"). */
void usb_list(void);

#endif
