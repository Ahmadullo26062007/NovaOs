/* NovaOS — screen back buffer and flushing to the framebuffer. */
#include <nova/display.h>
#include <nova/framebuffer.h>
#include <nova/kprintf.h>

static struct surface back;
static bool ready;

bool display_init(void)
{
    if (!fb_available())
        return false;
    if (!surface_alloc(&back, (int32_t)fb_width(), (int32_t)fb_height())) {
        klog("display", "cannot allocate a %ux%u back buffer", fb_width(), fb_height());
        return false;
    }
    gfx_fill(&back, rect_make(0, 0, back.w, back.h), 0);
    ready = true;
    klog("display", "back buffer %dx%d (%lu KiB)", back.w, back.h,
         (uint64_t)back.w * (uint64_t)back.h * 4 / 1024);
    return true;
}

struct surface *display_back_buffer(void)
{
    return ready ? &back : NULL;
}

void display_flush(struct rect r)
{
    if (!ready)
        return;
    r = rect_intersect(r, rect_make(0, 0, back.w, back.h));
    if (rect_empty(r))
        return;
    fb_blit_xrgb((uint32_t)r.x, (uint32_t)r.y, (uint32_t)r.w, (uint32_t)r.h,
                 back.px, (uint32_t)back.stride);
}
