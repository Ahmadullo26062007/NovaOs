/* mandel — Mandelbrot set explorer (floating point + window API).
 * Left click: zoom in 2x around the point. 'r': reset. 'q' or close: quit. */
#include <nova.h>

#define W 480
#define H 360
#define MAX_ITER 96

static nova_window win;

static uint32_t palette(int i)
{
    if (i >= MAX_ITER)
        return 0;
    double t = (double)i / MAX_ITER;
    int r = (int)(9 * (1 - t) * t * t * t * 255);
    int g = (int)(15 * (1 - t) * (1 - t) * t * t * 255);
    int b = (int)(8.5 * (1 - t) * (1 - t) * (1 - t) * t * 255);
    return NOVA_RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

static void render(double cx, double cy, double scale)
{
    uint64_t t0 = uptime_ms();
    for (int y = 0; y < H; y++) {
        double ci = cy + (y - H / 2) * scale;
        for (int x = 0; x < W; x++) {
            double cr = cx + (x - W / 2) * scale;
            double zr = 0, zi = 0;
            int i = 0;
            while (i < MAX_ITER && zr * zr + zi * zi < 4.0) {
                double t = zr * zr - zi * zi + cr;
                zi = 2 * zr * zi + ci;
                zr = t;
                i++;
            }
            win.px[y * W + x] = palette(i);
        }
        if (y % 60 == 59)
            nova_window_present(&win);     /* show progress */
    }
    char label[64];
    snprintf(label, sizeof(label), "zoom x%ld  (%lu ms)", (long)(0.0075 / scale),
             uptime_ms() - t0);
    nova_draw_text(&win, 8, 6, label, NOVA_RGB(255, 255, 255), 1);
    nova_window_present(&win);
    printf("mandel: rendered %dx%d at zoom x%ld in %lu ms\n", W, H,
           (long)(0.0075 / scale), uptime_ms() - t0);
}

int main(void)
{
    if (nova_window_open(&win, W, H, "Mandelbrot") < 0) {
        printf("mandel: no desktop\n");
        return 1;
    }
    double cx = -0.6, cy = 0.0, scale = 0.0075;
    render(cx, cy, scale);

    for (;;) {
        struct nova_event ev;
        while (nova_window_event(&win, &ev) == 1) {
            if (ev.type == EV_CLOSE || (ev.type == EV_KEY && ev.data == 'q')) {
                printf("mandel: bye\n");
                return 0;
            }
            if (ev.type == EV_KEY && ev.data == 'r') {
                cx = -0.6; cy = 0; scale = 0.0075;
                render(cx, cy, scale);
            }
            if (ev.type == EV_MOUSE_DOWN) {
                cx += (ev.x - W / 2) * scale;
                cy += (ev.y - H / 2) * scale;
                scale /= 2;
                render(cx, cy, scale);
            }
        }
        sleep_ms(10);
    }
}
