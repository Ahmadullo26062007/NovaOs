/* NovaOS — audio output (AC'97 for now).
 *
 * Format: signed 16-bit little-endian, stereo (interleaved L/R), 48000 Hz.
 * Playback is one-shot: audio_play() replaces whatever is playing.
 */
#ifndef NOVA_AUDIO_H
#define NOVA_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_RATE 48000
/* Longest clip audio_play() accepts, in frames (~2.7 s). The driver adds
 * AUDIO_TAIL_FRAMES of silence: when DMA stops the controller keeps
 * outputting the last sample, which must be 0 (no DC offset / click). */
#define AUDIO_TAIL_FRAMES 1024
#define AUDIO_MAX_FRAMES  (32 * 4096 - AUDIO_TAIL_FRAMES)

bool audio_init(void);
bool audio_available(void);
const char *audio_device_name(void);
/* Starts playing `frames` stereo frames (copied). Returns the number of
 * frames queued (clipped to AUDIO_MAX_FRAMES) or -19 without a device. */
long audio_play(const int16_t *samples, size_t frames);
bool audio_playing(void);
/* Square-wave tone (kernel helper; no floating point in the kernel). */
long audio_beep(uint32_t freq_hz, uint32_t ms);

#endif
