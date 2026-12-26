/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_ADPCM_H
#define TMR_ADPCM_H
#include <stdint.h>
#include <stddef.h>
typedef struct {
  int sample_rate;
  int channels;
  uint32_t frames;
  int16_t *samples; /* interleaved PCM16 */
} TmrPcmClip;
int tmr_adpcm_decode(const uint8_t *data, size_t size, int channels, uint32_t frames, TmrPcmClip *out);
void tmr_pcm_clip_free(TmrPcmClip *clip);
#endif
