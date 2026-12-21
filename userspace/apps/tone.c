/* tone — plays a short three-note melody (440, 660, 880 Hz). */
#include <nova.h>

int main(void)
{
    static const uint32_t notes[] = { 440, 660, 880 };
    int16_t *buf = malloc((size_t)NOVA_AUDIO_RATE * 2 * 4);
    if (!buf)
        return 1;
    size_t frames = 0;
    for (int i = 0; i < 3; i++)
        frames += nova_tone(buf + frames * 2, notes[i], 400, 10000);
    long r = nova_audio_play(buf, frames);
    if (r < 0) {
        printf("tone: no audio device (%ld)\n", r);
        return 1;
    }
    printf("tone: playing 440, 660, 880 Hz (%ld frames)\n", r);
    sleep_ms(1300);
    printf("tone: done\n");
    return 0;
}
