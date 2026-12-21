/* NovaOS — bootloader-independent boot information.
 *
 * The architecture/bootloader glue (kernel/arch/x86_64/boot/limine.c) fills
 * this in before kmain() is called, so the rest of the kernel never needs to
 * include limine.h directly.
 */
#ifndef NOVA_BOOT_H
#define NOVA_BOOT_H

#include <stdbool.h>
#include <stdint.h>

struct boot_framebuffer {
    void    *address;       /* virtual address of pixel 0,0 */
    uint64_t width;         /* pixels */
    uint64_t height;        /* pixels */
    uint64_t pitch;         /* bytes per scanline */
    uint16_t bpp;           /* bits per pixel */
    uint8_t  red_size, red_shift;
    uint8_t  green_size, green_shift;
    uint8_t  blue_size, blue_shift;
};

struct boot_info {
    const char *bootloader_name;     /* may be NULL */
    const char *bootloader_version;  /* may be NULL */
    uint64_t    base_revision;       /* Limine base revision actually used */
    bool        has_framebuffer;
    struct boot_framebuffer framebuffer;
};

/* Generic kernel entry point, called by the architecture entry code. */
__attribute__((noreturn)) void kmain(const struct boot_info *info);

#endif
