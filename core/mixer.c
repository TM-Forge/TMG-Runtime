/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR WAV/ADPCM mixer with ALSA output (loaded dynamically).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#if defined(_WIN32)
#define TMR_NO_ALSA 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#elif defined(__ANDROID__)
#include <aaudio/AAudio.h>
#else
#include <dlfcn.h>
#include <alsa/asoundlib.h>
#endif
#include "runtime.h"
#include "adpcm.h"

typedef struct TmrClip {
  char *path;
  TmrPcmClip pcm;
  int sample_rate;
  int channels;
  struct TmrClip *next;
} TmrClip;

typedef struct TmrVoice {
  TmrClip *clip;
  int is_bgm;
  int loop;
  double pos;
  struct TmrVoice *next;
} TmrVoice;

struct TmrMixer {
  TmrApp *app;
  void *lib;
#if defined(_WIN32)
  IAudioClient *wasapi_client;
  IAudioRenderClient *wasapi_render;
  UINT32 wasapi_frames;
  int wasapi_com_init;
#elif defined(__ANDROID__)
  AAudioStream *aaudio;
#elif !defined(TMR_NO_ALSA)
  snd_pcm_t *pcm;
#else
  void *pcm;
#endif
#if !defined(TMR_NO_ALSA) && !defined(__ANDROID__)
  int (*fn_open)(snd_pcm_t **, const char *, snd_pcm_stream_t, int);
  int (*fn_set_params)(snd_pcm_t *, snd_pcm_format_t, snd_pcm_access_t, unsigned int, unsigned int, int, unsigned int);
  snd_pcm_sframes_t (*fn_writei)(snd_pcm_t *, const void *, snd_pcm_uframes_t);
  int (*fn_recover)(snd_pcm_t *, int, int);
  int (*fn_close)(snd_pcm_t *);
  const char *(*fn_strerror)(int);
#endif
  pthread_t thread;
  pthread_mutex_t lock;
  int running;
  int paused;
  int has_thread;
  TmrClip *clips;
  TmrVoice *voices;
  char err[256];
};

#if !defined(TMR_NO_ALSA) && !defined(__ANDROID__)
static int load_alsa(TmrMixer *m) {
  m->lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
  if (!m->lib) { snprintf(m->err, sizeof(m->err), "libasound.so.2 not found"); return 0; }
  m->fn_open = (int (*)(snd_pcm_t **, const char *, snd_pcm_stream_t, int))dlsym(m->lib, "snd_pcm_open");
  m->fn_set_params = (int (*)(snd_pcm_t *, snd_pcm_format_t, snd_pcm_access_t, unsigned int, unsigned int, int, unsigned int))dlsym(m->lib, "snd_pcm_set_params");
  m->fn_writei = (snd_pcm_sframes_t (*)(snd_pcm_t *, const void *, snd_pcm_uframes_t))dlsym(m->lib, "snd_pcm_writei");
  m->fn_recover = (int (*)(snd_pcm_t *, int, int))dlsym(m->lib, "snd_pcm_recover");
  m->fn_close = (int (*)(snd_pcm_t *))dlsym(m->lib, "snd_pcm_close");
  m->fn_strerror = (const char *(*)(int))dlsym(m->lib, "snd_strerror");
  if (!m->fn_open || !m->fn_set_params || !m->fn_writei || !m->fn_recover || !m->fn_close) {
    snprintf(m->err, sizeof(m->err), "libasound symbols missing");
    return 0;
  }
  return 1;
}
#endif

static TmrClip *find_or_load_clip(TmrMixer *m, const char *path) {
  for (TmrClip *c = m->clips; c; c = c->next) if (strcmp(c->path, path) == 0) return c;
  TmrPackEntry *e = tmr_pack_find(&m->app->pack, path);
  if (!e || e->type != TMPK_TYPE_WAV) {
    fprintf(stderr, "warning: audio asset not found in pack: %s\n", path);
    return NULL;
  }
  TmrClip *clip = (TmrClip *)calloc(1, sizeof(TmrClip));
  if (!clip) abort();
  clip->path = strdup(path);
  clip->sample_rate = (int)e->width;
  clip->channels = (int)e->height;
  if (!tmr_adpcm_decode(e->data, e->data_size, clip->channels, e->aux, &clip->pcm)) {
    fprintf(stderr, "warning: cannot decode audio asset: %s\n", path);
    free(clip->path); free(clip);
    return NULL;
  }
  clip->next = m->clips;
  m->clips = clip;
  return clip;
}

static void *mixer_thread(void *arg) {
  TmrMixer *m = (TmrMixer *)arg;
  const int frames = 1024;
  int16_t *out = (int16_t *)malloc((size_t)frames * 2 * sizeof(int16_t));
  if (!out) abort();
  while (m->running) {
#if defined(_WIN32)
    if (m->wasapi_client && m->wasapi_render) {
      UINT32 padding = 0;
      while (m->running) {
        if (FAILED(m->wasapi_client->lpVtbl->GetCurrentPadding(m->wasapi_client, &padding))) break;
        if (m->wasapi_frames >= padding + (UINT32)frames) break;
        Sleep(4);
      }
    }
#endif
    memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
    pthread_mutex_lock(&m->lock);
    int paused = m->paused;
    Vm *vm = m->app->vm;
    double master = vm ? vm->audio_volume : 1.0;
    double sfx_vol = vm ? vm->audio_sfx_volume : 1.0;
    double bgm_vol = vm ? vm->audio_bgm_volume : 1.0;
    int mute_sfx = vm ? (vm->audio_muted_sfx ? 1 : 0) : 0;
    int mute_bgm = vm ? (vm->audio_muted_bgm ? 1 : 0) : 0;
    if (!paused) {
      TmrVoice **pp = &m->voices;
      while (*pp) {
        TmrVoice *v = *pp;
        int muted = v->is_bgm ? mute_bgm : mute_sfx;
        double gain = master * (v->is_bgm ? bgm_vol : sfx_vol);
        if (muted) gain = 0;
        TmrPcmClip *pcm = &v->clip->pcm;
        double step = (double)v->clip->sample_rate / 48000.0;
        for (int i = 0; i < frames; i++) {
          if (v->pos >= (double)pcm->frames) {
            if (v->loop) {
              v->pos = pcm->frames > 0 ? fmod(v->pos, (double)pcm->frames) : 0;
              if (pcm->frames == 0) break;
            } else {
              v->pos = (double)pcm->frames;
              break;
            }
          }
          uint32_t i0 = (uint32_t)v->pos;
          uint32_t i1 = i0 + 1 < pcm->frames ? i0 + 1 : i0;
          double frac = v->pos - (double)i0;
          for (int ch = 0; ch < 2; ch++) {
            int sch = ch < pcm->channels ? ch : 0;
            double s0 = pcm->samples[(size_t)i0 * pcm->channels + sch] / 32768.0;
            double s1 = pcm->samples[(size_t)i1 * pcm->channels + sch] / 32768.0;
            double s = (s0 + (s1 - s0) * frac) * gain;
            double mixed = out[(size_t)i * 2 + ch] / 32768.0 + s;
            if (mixed > 1.0) mixed = 1.0;
            if (mixed < -1.0) mixed = -1.0;
            out[(size_t)i * 2 + ch] = (int16_t)(mixed * 32767.0);
          }
          v->pos += step;
        }
        if (v->pos >= (double)pcm->frames && !v->loop) {
          *pp = v->next;
          free(v);
        } else {
          pp = &v->next;
        }
      }
    }
    pthread_mutex_unlock(&m->lock);
#if defined(_WIN32)
    if (m->wasapi_render && m->wasapi_client) {
      BYTE *data = NULL;
      if (SUCCEEDED(m->wasapi_render->lpVtbl->GetBuffer(m->wasapi_render, frames, &data)) && data) {
        memcpy(data, out, (size_t)frames * 2 * sizeof(int16_t));
        m->wasapi_render->lpVtbl->ReleaseBuffer(m->wasapi_render, frames, 0);
      }
    }
#elif defined(__ANDROID__)
    if (m->aaudio) AAudioStream_write(m->aaudio, out, frames, 1000000000LL);
#elif !defined(TMR_NO_ALSA)
    if (m->pcm) {
      snd_pcm_sframes_t written = m->fn_writei(m->pcm, out, frames);
      if (written < 0) m->fn_recover(m->pcm, (int)written, 1);
    }
#endif
  }
  free(out);
  return NULL;
}

TmrMixer *tmr_mixer_create(TmrApp *app, char *err, size_t errlen) {
  TmrMixer *m = (TmrMixer *)calloc(1, sizeof(TmrMixer));
  if (!m) abort();
  m->app = app;
  pthread_mutex_init(&m->lock, NULL);
#if defined(__ANDROID__)
  {
    AAudioStreamBuilder *builder = NULL;
    if (AAudio_createStreamBuilder(&builder) == AAUDIO_OK && builder) {
      AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
      AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
      AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
      AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
      AAudioStreamBuilder_setSampleRate(builder, 48000);
      AAudioStreamBuilder_setChannelCount(builder, 2);
      AAudioStream *stream = NULL;
      aaudio_result_t r = AAudioStreamBuilder_openStream(builder, &stream);
      AAudioStreamBuilder_delete(builder);
      if (r == AAUDIO_OK && stream) {
        if (AAudioStream_requestStart(stream) == AAUDIO_OK) m->aaudio = stream;
        else AAudioStream_close(stream);
      }
    }
    if (!m->aaudio) fprintf(stderr, "warning: AAudio output unavailable; mixer runs silently\n");
  }
#elif defined(_WIN32)
  {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) m->wasapi_com_init = 1;
    IMMDeviceEnumerator *enumerator = NULL;
    IMMDevice *device = NULL;
    WAVEFORMATEX wf;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 48000 * 4;
    if (SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&enumerator)) && enumerator) {
      if (SUCCEEDED(enumerator->lpVtbl->GetDefaultAudioEndpoint(enumerator, eRender, eConsole, &device)) && device) {
        if (SUCCEEDED(device->lpVtbl->Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&m->wasapi_client)) && m->wasapi_client) {
          if (SUCCEEDED(m->wasapi_client->lpVtbl->Initialize(m->wasapi_client, AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, &wf, NULL))) {
            if (SUCCEEDED(m->wasapi_client->lpVtbl->GetBufferSize(m->wasapi_client, &m->wasapi_frames)) &&
                SUCCEEDED(m->wasapi_client->lpVtbl->GetService(m->wasapi_client, &IID_IAudioRenderClient, (void **)&m->wasapi_render))) {
              m->wasapi_client->lpVtbl->Start(m->wasapi_client);
            }
          }
        }
        device->lpVtbl->Release(device);
      }
      enumerator->lpVtbl->Release(enumerator);
    }
    if (!m->wasapi_render) fprintf(stderr, "warning: WASAPI output unavailable; mixer runs silently\n");
  }
#elif !defined(TMR_NO_ALSA)
  if (load_alsa(m)) {
    int r = m->fn_open(&m->pcm, "default", SND_PCM_STREAM_PLAYBACK, 0);
    if (r >= 0) {
      r = m->fn_set_params(m->pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 2, 48000, 1, 100000);
      if (r < 0) {
        m->fn_close(m->pcm);
        m->pcm = NULL;
      }
    } else {
      m->pcm = NULL;
    }
  }
  if (!m->pcm) {
    fprintf(stderr, "warning: audio output unavailable (%s); mixer runs silently\n", m->err[0] ? m->err : "ALSA open failed");
  }
#else
  fprintf(stderr, "warning: WASAPI audio backend is initializing in silent fallback mode\n");
#endif
  m->running = 1;
  if (pthread_create(&m->thread, NULL, mixer_thread, m) == 0) m->has_thread = 1;
  (void)err; (void)errlen;
  return m;
}

void tmr_mixer_destroy(TmrMixer *m) {
  if (!m) return;
  m->running = 0;
  if (m->has_thread) pthread_join(m->thread, NULL);
  pthread_mutex_lock(&m->lock);
  TmrVoice *v = m->voices;
  while (v) { TmrVoice *n = v->next; free(v); v = n; }
  m->voices = NULL;
  TmrClip *c = m->clips;
  while (c) {
    TmrClip *n = c->next;
    tmr_pcm_clip_free(&c->pcm);
    free(c->path);
    free(c);
    c = n;
  }
  m->clips = NULL;
  pthread_mutex_unlock(&m->lock);
#if defined(_WIN32)
  if (m->wasapi_client) m->wasapi_client->lpVtbl->Stop(m->wasapi_client);
  if (m->wasapi_render) m->wasapi_render->lpVtbl->Release(m->wasapi_render);
  if (m->wasapi_client) m->wasapi_client->lpVtbl->Release(m->wasapi_client);
  if (m->wasapi_com_init) CoUninitialize();
#elif defined(__ANDROID__)
  if (m->aaudio) { AAudioStream_requestStop(m->aaudio); AAudioStream_close(m->aaudio); }
#elif !defined(TMR_NO_ALSA)
  if (m->pcm && m->fn_close) m->fn_close(m->pcm);
  if (m->lib) dlclose(m->lib);
#endif
  pthread_mutex_destroy(&m->lock);
  free(m);
}

void tmr_mixer_play(TmrMixer *m, const char *path, const char *type, int loop) {
  if (!m || !path || !type) return;
  int is_bgm = strcmp(type, "bgm") == 0;
  if (strcmp(type, "sfx") != 0 && !is_bgm) return;
  pthread_mutex_lock(&m->lock);
  if (is_bgm) {
    TmrVoice **pp = &m->voices;
    while (*pp) {
      if ((*pp)->is_bgm) { TmrVoice *old = *pp; *pp = old->next; free(old); }
      else pp = &(*pp)->next;
    }
  }
  TmrClip *clip = find_or_load_clip(m, path);
  if (clip) {
    TmrVoice *v = (TmrVoice *)calloc(1, sizeof(TmrVoice));
    if (!v) abort();
    v->clip = clip;
    v->is_bgm = is_bgm;
    v->loop = is_bgm ? (loop != 0) : (loop != 0);
    v->pos = 0;
    v->next = m->voices;
    m->voices = v;
  }
  pthread_mutex_unlock(&m->lock);
}

void tmr_mixer_stop(TmrMixer *m, const char *target) {
  if (!m) return;
  pthread_mutex_lock(&m->lock);
  TmrVoice **pp = &m->voices;
  while (*pp) {
    TmrVoice *v = *pp;
    int remove = 0;
    if (!target || target[0] == '\0' || strcmp(target, "bgm") == 0) {
      if (v->is_bgm) remove = 1;
    } else if (strcmp(v->clip->path, target) == 0) {
      remove = 1;
    }
    if (remove) { *pp = v->next; free(v); }
    else pp = &v->next;
  }
  pthread_mutex_unlock(&m->lock);
}

void tmr_mixer_pause(TmrMixer *m) {
  if (!m) return;
  pthread_mutex_lock(&m->lock);
  m->paused = 1;
  pthread_mutex_unlock(&m->lock);
}

void tmr_mixer_resume(TmrMixer *m) {
  if (!m) return;
  pthread_mutex_lock(&m->lock);
  m->paused = 0;
  pthread_mutex_unlock(&m->lock);
}
