/* NovaOS SDK — sound. */
#include <nova.h>

long nova_audio_play(const int16_t *samples, size_t frames)
{
    return nova_syscall(SYS_AUDIO_PLAY, (long)samples, (long)frames, 0);
}

/* cos(x) for |x| <= pi by Taylor series (no libm yet). */
static double cos_small(double x)
{
    double x2 = x * x, term = 1, sum = 1;
    for (int n = 1; n < 12; n++) {
        term *= -x2 / ((2 * n - 1) * (2 * n));
        sum += term;
    }
    return sum;
}

size_t nova_tone(int16_t *out, uint32_t freq_hz, uint32_t ms, int volume)
{
    size_t frames = (size_t)NOVA_AUDIO_RATE * ms / 1000;
    double w = 2 * 3.14159265358979323846 * freq_hz / NOVA_AUDIO_RATE;
    double c2 = 2 * cos_small(w);
    /* Sine by recurrence: y[n] = 2cos(w) y[n-1] - y[n-2]. */
    double y1 = 0, y2 = -cos_small(3.14159265358979323846 / 2 - w);  /* -sin(w) */
    size_t fade = frames / 20;            /* soften clicks at both ends */
    for (size_t i = 0; i < frames; i++) {
        double y = c2 * y1 - y2;
        y2 = y1;
        y1 = y;
        double env = 1.0;
        if (i < fade)
            env = (double)i / fade;
        else if (i > frames - fade)
            env = (double)(frames - i) / fade;
        int16_t v = (int16_t)(y * volume * env);
        out[2 * i] = v;
        out[2 * i + 1] = v;
    }
    return frames;
}

long nova_play_tone(uint32_t freq_hz, uint32_t ms)
{
    static int16_t *buf;
    if (!buf)
        buf = malloc((size_t)NOVA_AUDIO_RATE * 3 * 4);   /* up to 3 s */
    if (!buf)
        return -E_NOMEM;
    if (ms > 2500)
        ms = 2500;
    size_t n = nova_tone(buf, freq_hz, ms, 9000);
    return nova_audio_play(buf, n);
}
