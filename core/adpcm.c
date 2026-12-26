/* SPDX-License-Identifier: GPL-3.0-or-later
 * IMA ADPCM decoder matching server/native/adpcm.js.
 */
#include <stdlib.h>
#include <string.h>
#include "adpcm.h"

static const int IMA_STEP[89] = {
  7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,
  107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,
  724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,
  3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
  15289,16818,18500,20350,22385,24623,27086,29794,32767
};
static const int IMA_INDEX[8] = {-1,-1,-1,-1,2,4,6,8};

int tmr_adpcm_decode(const uint8_t *data, size_t size, int channels, uint32_t frames, TmrPcmClip *out) {
  if (channels < 1 || channels > 2) return 0;
  size_t per_channel = 4u + (size_t)(frames >> 1);
  if ((uint64_t)per_channel * (uint64_t)channels > size) return 0;
  out->channels = channels;
  out->frames = frames;
  out->samples = (int16_t *)calloc((size_t)frames * channels ? (size_t)frames * channels : 1, sizeof(int16_t));
  if (!out->samples) return 0;
  for (int ch = 0; ch < channels; ch++) {
    const uint8_t *src = data + (size_t)ch * per_channel;
    int predictor = (int16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8));
    int index = (int)((uint16_t)src[2] | ((uint16_t)src[3] << 8));
    if (index > 88) index = 88;
    const uint8_t *nibbles = src + 4;
    if (frames > 0) out->samples[ch] = (int16_t)predictor;
    for (uint32_t i = 1; i < frames; i++) {
      uint32_t j = i - 1;
      uint8_t byte = nibbles[j >> 1];
      int code = (j & 1) ? ((byte >> 4) & 0x0f) : (byte & 0x0f);
      int step = IMA_STEP[index];
      int diff = step >> 3;
      if (code & 4) diff += step;
      if (code & 2) diff += step >> 1;
      if (code & 1) diff += step >> 2;
      if (code & 8) predictor -= diff; else predictor += diff;
      if (predictor > 32767) predictor = 32767;
      else if (predictor < -32768) predictor = -32768;
      index += IMA_INDEX[code & 7];
      if (index < 0) index = 0; else if (index > 88) index = 88;
      out->samples[(size_t)i * channels + ch] = (int16_t)predictor;
    }
  }
  return 1;
}

void tmr_pcm_clip_free(TmrPcmClip *clip) {
  free(clip->samples);
  clip->samples = NULL;
}
