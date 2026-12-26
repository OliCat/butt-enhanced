// portaudio functions for butt
//
// Copyright 2007-2018 by Daniel Noethen.
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2, or (at your option)
// any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <pthread.h>
#include <samplerate.h>
#include <string.h>
#include <vector>

#ifdef WIN32
#include <windows.h>
#endif

#include "config.h"
#include "gettext.h"

#include "Fl_LED.h"
#include "aac_encode.h"
#include "aes67_output.h"
#include "atom.h"
#include "butt.h"
#include "cfg.h"
#include "dsp.hpp"
#include "fl_funcs.h"
#include "flgui.h"
#include "icecast.h"
#include "lame_encode.h"
#include "parseconfig.h"
#include "port_audio.h"
#include "ringbuffer.h"
#include "shoutcast.h"
#include "stereo_tool.h"
#include "strfuncs.h"
#include "timer_abstraction.h"
#include "util.h"
#include "vu_meter.h"
#include "wav_header.h"
#include "webrtc.h"
#ifdef __APPLE__
#include "blackhole_output.h"
#endif
#include "timer.h"
#include "headless_event_loop.h"
#include "timer_abstraction.h"
#include <atomic>
#include <time.h>

#define TEST_RESAMPLING 0

// [PATCH SYNCHRONISATION] Déclaration de fonction pour VU-meter POST-StereoTool
static float *vu_stream_buf_post = NULL;
static float *vu_record_buf_post = NULL;
static int vu_buf_size = 0;
void update_vu_buffers_post_stereotool(float *stream_buffer,
                                       float *record_buffer, int frame_size);

// AES67 initialization function
void snd_init_aes67(void);

// BlackHole pour Whisper Streaming (macOS uniquement)
#ifdef __APPLE__
static BlackHoleOutput blackhole_output;
static bool blackhole_initialized = false;
#endif

int pa_frames;

char *encode_buf;
float *pa_pcm_buf;
float *pa_pcm_buf2;
float *pa_mixer_buf;
float *pa_mixer_buf2;
float *stream_buf;
float *record_buf;
int framepacket_size;
int framepacket_size2;
int samplerate_dev2;

volatile bool pa_new_frames = 0;
bool reconnect;
bool silence_detected;
bool signal_detected;
bool reset_streaming_compressor = false;
bool reset_recording_compressor = false;

int num_of_input_channels;
int num_of_input_channels2;

int vu_level_type = 0; // 0 = Streaming, 1 = Recording

bool next_file;
FILE *next_fd;

ringbuf_t rec_rb;
ringbuf_t stream_rb;
ringbuf_t pa_pcm_rb;
ringbuf_t pa_pcm2_rb;

SRC_STATE *srconv_state_opus_stream = NULL;
SRC_STATE *srconv_state_opus_record = NULL;
SRC_STATE *srconv_state_dev2 = NULL;
SRC_DATA srconv_opus_stream;
SRC_DATA srconv_opus_record;
SRC_DATA srconv_dev2;

ATOM_NEW_COND(stream_cond);
ATOM_NEW_COND(rec_cond);

ATOM_NEW_INT(close_mixer_thread, 0);

pthread_t rec_thread_detached;
pthread_t stream_thread_detached;
pthread_t mixer_thread_joinable;

PaStream *stream = NULL;
PaStream *stream2 = NULL;

static bool streams_are_open = false;
static std::atomic<bool> source_missing{false};
static std::atomic<long long> last_audio_ms{0};
static std::atomic<long long> opened_ms{0};
static std::atomic<int> stream_threads_running{0};
static std::atomic<int> rec_threads_running{0};
static pthread_mutex_t shared_state_mutex = PTHREAD_MUTEX_INITIALIZER;

bool snd_get_blackhole_status(double *ppm, double *reserve_ms,
                              unsigned *underruns) {
#ifdef __APPLE__
  if (blackhole_initialized) {
    *ppm = blackhole_output.clockPpm();
    *reserve_ms = blackhole_output.reserveMs();
    *underruns = blackhole_output.underruns();
    return true;
  }
#endif
  return false;
}

static long long monotonic_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void snd_lock_shared_state(void) { pthread_mutex_lock(&shared_state_mutex); }
void snd_unlock_shared_state(void) { pthread_mutex_unlock(&shared_state_mutex); }

bool snd_is_open(void) { return streams_are_open; }
bool snd_source_is_missing(void) { return source_missing; }
void snd_source_set_missing(bool missing) { source_missing = missing; }

long snd_ms_since_last_audio(void) {
  return streams_are_open ? (long)(monotonic_ms() - last_audio_ms) : -1;
}

long snd_ms_since_open(void) {
  return streams_are_open ? (long)(monotonic_ms() - opened_ms) : -1;
}

// Let an encoder thread finish with the ring buffers before they are freed
static void wait_for_threads(std::atomic<int> &running, const char *name) {
  for (int i = 0; i < 500 && running > 0; i++) {
    usleep(10000);
  }
  if (running > 0) {
    printf("BUTT: Warning - %s thread is still running\n", name);
  }
}

DSPEffects *streaming_dsp = NULL;
DSPEffects *recording_dsp = NULL;

void snd_reset_streaming_compressor(void) { reset_streaming_compressor = true; }

void snd_reset_recording_compressor(void) { reset_recording_compressor = true; }

void snd_set_vu_level_type(int type) {
  vu_level_type = type;
  vu_init(); // Reset peak indicators
}

int snd_init(void) {
  char info_buf[256];

  PaError p_err;
  if ((p_err = Pa_Initialize()) != paNoError) {
    snprintf(info_buf, sizeof(info_buf), _("PortAudio init failed:\n%s\n"),
             Pa_GetErrorText(p_err));
    DEBUG_LOG(info_buf);
    fl_alert("%s", info_buf);
    return 1;
  }

  reconnect = false;
  silence_detected = false;
  return 0;
}

int snd_reopen_streams(void) {
  snd_close_streams();
  if ((snd_open_streams() != 0)) {
    return 1;
  }
  return 0;
}

void snd_init_dsp(void) {
  const char *skip_st_env = getenv("BUTT_SKIP_ST");
  bool skip_st = (skip_st_env && (strcmp(skip_st_env, "1") == 0 ||
                                  strcasecmp(skip_st_env, "true") == 0 ||
                                  strcasecmp(skip_st_env, "yes") == 0));
  if (streaming_dsp != NULL) {
    delete streaming_dsp;
    streaming_dsp = NULL;
  }

  if (recording_dsp != NULL) {
    delete recording_dsp;
    recording_dsp = NULL;
  }

  streaming_dsp =
      new DSPEffects(pa_frames, cfg.audio.channel, cfg.audio.samplerate);
  recording_dsp =
      new DSPEffects(pa_frames, cfg.audio.channel, cfg.audio.samplerate);

  // Initialize StereoTool instances if enabled
  printf("DEBUG: snd_init_dsp() - enabled_stream: %d, enabled_rec: %d\n",
         cfg.stereo_tool.enabled_stream, cfg.stereo_tool.enabled_rec);
  fflush(stdout);

  if (!skip_st && cfg.stereo_tool.enabled_stream) {
    printf("DEBUG: Creating StereoTool streaming instance\n");
    fflush(stdout);
    stereo_tool_create_instance(&st_stream, cfg.stereo_tool.license_key,
                                cfg.audio.samplerate, cfg.audio.channel);
    if (cfg.stereo_tool.preset_file_stream) {
      printf("DEBUG: Loading streaming preset: %s\n",
             cfg.stereo_tool.preset_file_stream);
      fflush(stdout);
      stereo_tool_load_preset(&st_stream, cfg.stereo_tool.preset_file_stream);
    }
  }

  if (!skip_st && cfg.stereo_tool.enabled_rec) {
    printf("DEBUG: Creating StereoTool recording instance\n");
    fflush(stdout);
    stereo_tool_create_instance(&st_record, cfg.stereo_tool.license_key,
                                cfg.audio.samplerate, cfg.audio.channel);
    if (cfg.stereo_tool.preset_file_rec) {
      printf("DEBUG: Loading recording preset: %s\n",
             cfg.stereo_tool.preset_file_rec);
      fflush(stdout);
      stereo_tool_load_preset(&st_record, cfg.stereo_tool.preset_file_rec);
    }
  }

  // Mettre à jour la latence globale après initialisation StereoTool
  if (!skip_st) {
    stereo_tool_update_config_latency();
  }

  // Initialize AES67 output if enabled - moved to after audio initialization
  // aes67_output_t* aes67_output = aes67_output_get_global_instance();
  // if (aes67_output) {
  //     if (aes67_output_init(aes67_output) == 0) {
  //         // Configure AES67 with current audio settings
  //         aes67_output_set_audio_format(aes67_output, cfg.audio.samplerate,
  //         cfg.audio.channel, 24); aes67_output_set_destination(aes67_output,
  //         "239.255.255.255", 5004); aes67_output_set_multicast(aes67_output,
  //         true);
  //         // Activer la sortie AES67 par défaut
  //         aes67_output->config.active = true;
  //         print_info("AES67: Output initialized successfully", 0);
  //     } else {
  //         print_info("AES67: Failed to initialize output", 1);
  //     }
  // }
}

// Index of a saved device, or -1 if it is not there. The saved index is only
// trusted if it still points to the saved name: indexes shift whenever a
// device is plugged in or removed. This holds for "remember by ID" too, which
// then only makes a difference between devices of the same name.
static int find_saved_device(int saved_num, char *saved_name) {
  if (saved_name != NULL && saved_num >= 0 && saved_num < cfg.audio.dev_count &&
      !strcmp(saved_name, cfg.audio.pcm_list[saved_num]->name)) {
    return saved_num;
  }
  return snd_get_dev_num_by_name(saved_name);
}

static void free_audio_buffers(void) {
  float **buffers[] = {&pa_pcm_buf, &pa_mixer_buf, &stream_buf, &record_buf,
                       &srconv_opus_stream.data_out,
                       &srconv_opus_record.data_out, &srconv_dev2.data_out};
  for (size_t i = 0; i < sizeof(buffers) / sizeof(buffers[0]); i++) {
    free(*buffers[i]);
    *buffers[i] = NULL;
  }
  free(encode_buf);
  encode_buf = NULL;
}

int snd_open_streams(void) {
  int ret = 0;
  int flag;
  char info_buf[256];

  PaDeviceIndex pa_dev_id;
  PaStreamParameters pa_params;
  PaStreamParameters pa_params2;
  PaError pa_err;
  const PaDeviceInfo *pa_dev_info;

  if (streams_are_open) {
    snd_close_streams();
  }

  int source = find_saved_device(cfg.audio.dev_num, cfg.audio.dev_name);
  if (source < 0 || source >= cfg.audio.dev_count) {
    if (!source_missing) {
      snprintf(info_buf, sizeof(info_buf),
               _("ERROR: audio input not found:\n%s\nWaiting for it..."),
               cfg.audio.dev_name ? cfg.audio.dev_name : "?");
      print_info(info_buf, 1);
    }
    source_missing = true;
    return SND_ERR_SOURCE_MISSING;
  }
  cfg.audio.dev_num = source;

  pa_frames = round((cfg.audio.buffer_ms / 1000.0) * cfg.audio.samplerate);

  pa_dev_id = cfg.audio.pcm_list[cfg.audio.dev_num]->dev_id;

  pa_dev_info = Pa_GetDeviceInfo(pa_dev_id);
  if (pa_dev_info == NULL) {
    snprintf(info_buf, sizeof(info_buf), _("Error getting device Info (%d)"),
             pa_dev_id);
    print_info(info_buf, 1);
    return 1;
  }

  num_of_input_channels = pa_dev_info->maxInputChannels;
  if (num_of_input_channels == 1) {
    cfg.audio.left_ch = 1;
    cfg.audio.right_ch = 1;
  } else if ((cfg.audio.left_ch > num_of_input_channels) ||
             (cfg.audio.right_ch > num_of_input_channels)) {
    cfg.audio.left_ch = 1;
    cfg.audio.right_ch = 2;
  }

  framepacket_size = pa_frames * cfg.audio.channel;

  pa_pcm_buf = (float *)malloc(2 * framepacket_size * sizeof(float));
  pa_mixer_buf = (float *)malloc(2 * framepacket_size * sizeof(float));
  stream_buf = (float *)malloc(2 * framepacket_size * sizeof(float));
  record_buf = (float *)malloc(2 * framepacket_size * sizeof(float));
  encode_buf = (char *)malloc(2 * framepacket_size * sizeof(char));

  srconv_opus_stream.data_in = stream_buf;
  srconv_opus_record.data_in = record_buf;
  srconv_opus_stream.data_out =
      (float *)malloc(32 * framepacket_size * sizeof(float));
  srconv_opus_record.data_out =
      (float *)malloc(32 * framepacket_size * sizeof(float));
  srconv_dev2.data_out = (float *)malloc(32 * framepacket_size * sizeof(float));

  // AMÉLIORATION: Calcul dynamique de la taille des buffers tenant compte de la
  // latence StereoTool
  int base_buffer_frames = 32; // Base minimum
  int stereo_tool_latency_frames = 0;

  if (cfg.stereo_tool.enabled_stream || cfg.stereo_tool.enabled_rec) {
    // Ajouter la latence StereoTool au dimensionnement des buffers
    int max_latency_samples = 0;
    if (cfg.stereo_tool.enabled_stream) {
      max_latency_samples = stereo_tool_get_latency(&st_stream);
    }
    if (cfg.stereo_tool.enabled_rec) {
      int rec_latency = stereo_tool_get_latency(&st_record);
      max_latency_samples =
          max_latency_samples > rec_latency ? max_latency_samples : rec_latency;
    }

    // Convertir la latence en frames de buffer
    stereo_tool_latency_frames = (max_latency_samples / pa_frames) + 1;
    printf(
        "StereoTool: Latence détectée: %d échantillons (%d frames de buffer)\n",
        max_latency_samples, stereo_tool_latency_frames);
  }

  // Calculer la taille totale des buffers : base + latence + marge de sécurité
  int total_buffer_frames =
      base_buffer_frames + stereo_tool_latency_frames + 8; // 8 frames de marge

  rb_init(&rec_rb, total_buffer_frames * framepacket_size * sizeof(float));
  rb_init(&stream_rb, total_buffer_frames * framepacket_size * sizeof(float));
  rb_init(&pa_pcm_rb, total_buffer_frames * framepacket_size * sizeof(float));

  printf("Audio Buffers: Taille ajustée à %d frames (base=%d + StereoTool=%d + "
         "marge=8)\n",
         total_buffer_frames, base_buffer_frames, stereo_tool_latency_frames);

  pa_params.device = pa_dev_id;
  pa_params.channelCount = pa_dev_info->maxInputChannels;
  pa_params.sampleFormat = paFloat32;
  pa_params.suggestedLatency = pa_dev_info->defaultHighInputLatency;
  pa_params.hostApiSpecificStreamInfo = NULL;

  pa_err = Pa_IsFormatSupported(&pa_params, NULL, cfg.audio.samplerate);
  if (pa_err != paFormatIsSupported) {
    if (pa_err == paInvalidSampleRate) {
      snprintf(info_buf, sizeof(info_buf),
               _("Samplerate not supported: %dHz\n"
                 "Using default samplerate: %dHz"),
               cfg.audio.samplerate, (int)pa_dev_info->defaultSampleRate);
      print_info(info_buf, 1);

      if (Pa_IsFormatSupported(&pa_params, NULL,
                               pa_dev_info->defaultSampleRate) !=
          paFormatIsSupported) {
        print_info("FAILED", 1);
        ret = 1;
        goto cleanup1;
      } else {
        cfg.audio.samplerate = (int)pa_dev_info->defaultSampleRate;
        update_samplerates_list();
        update_codec_samplerates();
      }
    } else {
      snprintf(info_buf, sizeof(info_buf), _("PA: Format not supported: %s\n"),
               Pa_GetErrorText(pa_err));
      print_info(info_buf, 1);
      ret = 1;
      goto cleanup1;
    }
  }

  flag = cfg.audio.disable_dithering == 0 ? paNoFlag : paDitherOff;
  pa_err = Pa_OpenStream(&stream, &pa_params, NULL, cfg.audio.samplerate,
                         pa_frames, flag, snd_callback, NULL);
  if (pa_err != paNoError) {
    snprintf(info_buf, sizeof(info_buf), _("error opening sound device: %s"),
             Pa_GetErrorText(pa_err));
    print_info(info_buf, 1);
    ret = 1;
    goto cleanup1;
  }

  // Secondary device. If it is not available, go on without it.
  if (cfg.audio.dev2_num >= 0) {
    cfg.audio.dev2_num =
        find_saved_device(cfg.audio.dev2_num, cfg.audio.dev2_name);
    if (cfg.audio.dev2_num < 0 || cfg.audio.dev2_num >= cfg.audio.dev_count) {
      cfg.audio.dev2_num = -1;
      print_info(_("ERROR: secondary audio input not found, disabled"), 1);
    }
  }

  if (cfg.audio.dev2_num >= 0) {
    int frames_in_dev2;

    pa_dev_id = cfg.audio.pcm_list[cfg.audio.dev2_num]->dev_id;

    pa_dev_info = Pa_GetDeviceInfo(pa_dev_id);
    if (pa_dev_info == NULL) {
      snprintf(info_buf, sizeof(info_buf), _("Error getting device Info (%d)"),
               pa_dev_id);
      print_info(info_buf, 1);
      ret = 1;
      goto cleanup1;
    }

    num_of_input_channels2 = pa_dev_info->maxInputChannels;
    if (num_of_input_channels2 == 1) {
      cfg.audio.left_ch2 = 1;
      cfg.audio.right_ch2 = 1;
    } else if ((cfg.audio.left_ch2 > num_of_input_channels2) ||
               (cfg.audio.right_ch2 > num_of_input_channels2)) {
      cfg.audio.left_ch2 = 1;
      cfg.audio.right_ch2 = 2;
    }

    pa_params2.device = pa_dev_id;
    pa_params2.channelCount = num_of_input_channels2;
    pa_params2.sampleFormat = paFloat32;
    pa_params2.suggestedLatency = pa_dev_info->defaultHighInputLatency;
    pa_params2.hostApiSpecificStreamInfo = NULL;

    pa_err = Pa_IsFormatSupported(&pa_params2, NULL, cfg.audio.samplerate);
#if TEST_RESAMPLING == 1
    if (pa_err == paFormatIsSupported) {
      if (pa_err != paInvalidSampleRate) {
#else
    if (pa_err != paFormatIsSupported) {
      if (pa_err == paInvalidSampleRate) {
#endif

#if TEST_RESAMPLING == 1
        if (Pa_IsFormatSupported(&pa_params2, NULL, 44100) !=
            paFormatIsSupported) {
#else
        // Use default sample rate of secondary audio device and resample to
        // cfg.audio.samplerate
        if (Pa_IsFormatSupported(&pa_params2, NULL,
                                 pa_dev_info->defaultSampleRate) !=
            paFormatIsSupported) {
#endif
          print_info(_("The selected secondary audio device can not be used"),
                     1);
          ret = 1;
          goto cleanup1;
        } else {
#if TEST_RESAMPLING == 1
          samplerate_dev2 = 44100;
#else
          samplerate_dev2 = (int)pa_dev_info->defaultSampleRate;
#endif
          if (srconv_state_dev2 != NULL) {
            src_delete(srconv_state_dev2);
            srconv_state_dev2 = NULL;
          }

          srconv_state_dev2 =
              src_new(cfg.audio.resample_mode, cfg.audio.channel, &pa_err);
          if (srconv_state_dev2 == NULL) {
            print_info(_("ERROR: Could not initialize samplerate converter"),
                       0);
            ret = 1;
            goto cleanup1;
          }

          frames_in_dev2 = (cfg.audio.buffer_ms * samplerate_dev2) / 1000;
          srconv_dev2.src_ratio = (float)cfg.audio.samplerate / samplerate_dev2;
          srconv_dev2.input_frames = frames_in_dev2;
          srconv_dev2.output_frames = pa_frames;
          srconv_dev2.end_of_input = 0;

          snprintf(info_buf, sizeof(info_buf),
                   _("Samplerate of secondary device is resampled from %dHz to "
                     "%dHz\n"),
                   samplerate_dev2, cfg.audio.samplerate);
          print_info(info_buf, 1);
        }
      } else {
        snprintf(info_buf, sizeof(info_buf),
                 _("PA: Format not supported: %s\n"), Pa_GetErrorText(pa_err));
        print_info(info_buf, 1);
        ret = 1;
        goto cleanup1;
      }
    } else {
      frames_in_dev2 = pa_frames;
      samplerate_dev2 = cfg.audio.samplerate;
    }

    framepacket_size2 = frames_in_dev2 * num_of_input_channels2;
    pa_pcm_buf2 = (float *)malloc(2 * framepacket_size2 * sizeof(float));
    pa_mixer_buf2 = (float *)malloc(2 * framepacket_size2 * sizeof(float));
    rb_init(&pa_pcm2_rb, 16 * framepacket_size2 * sizeof(float));
    srconv_dev2.data_in = pa_pcm_buf2;

    int flag = cfg.audio.disable_dithering == 0 ? paNoFlag : paDitherOff;
    pa_err = Pa_OpenStream(&stream2, &pa_params2, NULL, samplerate_dev2,
                           frames_in_dev2, flag, snd_callback2, NULL);

    if (pa_err != paNoError) {
      snprintf(info_buf, sizeof(info_buf),
               _("error opening secondary sound device: %s"),
               Pa_GetErrorText(pa_err));
      print_info(info_buf, 1);
      ret = 1;
      goto cleanup2;
    }

    Pa_StartStream(stream2);
  }

  last_audio_ms = opened_ms = monotonic_ms();
  pa_err = Pa_StartStream(stream);
  if (pa_err != paNoError) {
    snprintf(info_buf, sizeof(info_buf), _("error opening sound device: %s"),
             Pa_GetErrorText(pa_err));
    print_info(info_buf, 1);
    ret = 1;
    if (stream2 != NULL) {
      Pa_CloseStream(stream2);
      stream2 = NULL;
      goto cleanup2;
    }
    goto cleanup1;
  }
  streams_are_open = true;

  // Initialize StereoTool FIRST if enabled
  if (cfg.stereo_tool.enabled_stream || cfg.stereo_tool.enabled_rec) {
    if (stereo_tool_init() != 0) {
      print_info("StereoTool: Initialization failed", 1);
    }
  }

  snd_init_dsp();
  snd_start_mixer_thread();

  g_vu_meter_timer_is_active = 1;
  printf("[DEBUG]  INIT: Démarrage timer VU-mètre, headless=%d\n", g_headless_mode ? 1 : 0);
  fflush(stdout);
  
  // En mode headless, utiliser directement un timer répétitif pour éviter les deadlocks
  if (g_headless_mode) {
    extern void vu_meter_timer(void *);
    // Utiliser butt_repeat_timeout qui gère la map correctement
    butt_repeat_timeout(0.05, vu_meter_timer, NULL);
    printf("[DEBUG]  INIT: Timer VU-mètre répétitif créé\n");
    fflush(stdout);
  } else {
    butt_add_timeout(0.01, vu_meter_timer, NULL);
  }
  printf("[DEBUG]  INIT: Timer VU-mètre ajouté\n");
  fflush(stdout);

  // Initialize AES67 after everything else is ready
  snd_init_aes67();

  source_missing = false;
  return 0;

cleanup2:
  free(pa_pcm_buf2);
  free(pa_mixer_buf2);
  pa_pcm_buf2 = NULL;
  pa_mixer_buf2 = NULL;
  rb_free(&pa_pcm2_rb);

cleanup1:
  if (stream != NULL) { // Primary stream has been opened but not started yet
    Pa_CloseStream(stream);
    stream = NULL;
  }
  free_audio_buffers();
  rb_free(&rec_rb);
  rb_free(&stream_rb);
  rb_free(&pa_pcm_rb);

  return ret;
}

// this function is called by PortAudio when new audio data arrived
int snd_callback(const void *input, void *output, unsigned long frameCount,
                 const PaStreamCallbackTimeInfo *timeInfo,
                 PaStreamCallbackFlags statusFlags, void *userData) {
  float *pcm_input = (float *)input;

  last_audio_ms = monotonic_ms();

  if (cfg.audio.channel == 1) { // User has selected mono
    for (uint32_t i = 0; i < frameCount; i++) {
      if (num_of_input_channels == 1) { // If the device has only one channel
                                        // use that channel as mono input source
        pa_pcm_buf[i] = pcm_input[i];
      } else { // If the device has more than one channel, average the user
               // selected left and right channel into a mono channel
        float left_sample, right_sample;
        float mono_sample;
        left_sample =
            pcm_input[num_of_input_channels * i + (cfg.audio.left_ch - 1)];
        right_sample =
            pcm_input[num_of_input_channels * i + (cfg.audio.right_ch - 1)];
        mono_sample = (left_sample + right_sample) / 2.0;
        pa_pcm_buf[i] = mono_sample;
      }
    }
    rb_write(&pa_pcm_rb, (char *)pa_pcm_buf,
             (int)(1 * frameCount * sizeof(float)));
  } else { // User has selected stereo
    for (uint32_t i = 0; i < frameCount; i++) {
      if (num_of_input_channels ==
          1) { // If the device has only one channel, use the same channel for
               // left and right
        pa_pcm_buf[2 * i] = pcm_input[i];
        pa_pcm_buf[2 * i + 1] = pcm_input[i];
      } else { // If the device has more than one channel, use the selected left
               // and right channel as input source
        pa_pcm_buf[2 * i] =
            pcm_input[num_of_input_channels * i + (cfg.audio.left_ch - 1)];
        pa_pcm_buf[2 * i + 1] =
            pcm_input[num_of_input_channels * i + (cfg.audio.right_ch - 1)];
      }
    }

    rb_write(&pa_pcm_rb, (char *)pa_pcm_buf,
             (int)(2 * frameCount * sizeof(float)));
  }

  /*
  samplerate_out = cfg.audio.samplerate;

  if (dsp->hasToProcessSamples()) {
      if (reset_compressor == true) {
          dsp->reset_compressor();
          reset_compressor = false;
      }

      dsp->processSamples(pa_pcm_buf);
  }

  if (streaming) {
      if ((!strcmp(cfg.audio.codec, "opus")) && (cfg.audio.samplerate != 48000))
  { convert_stream = true; samplerate_out = 48000;
      }

      if (convert_stream == true) {
          srconv_stream.end_of_input = 0;
          srconv_stream.src_ratio = (float)samplerate_out /
  cfg.audio.samplerate; srconv_stream.input_frames = frameCount;
          srconv_stream.output_frames = frameCount * cfg.audio.channel *
  (srconv_stream.src_ratio + 1) * sizeof(float);

          memcpy((float *)srconv_stream.data_in, pa_pcm_buf, frameCount *
  cfg.audio.channel * sizeof(float));

          // The actual resample process
          src_process(srconv_state_stream, &srconv_stream);

          memcpy(stream_buf, srconv_stream.data_out,
  srconv_stream.output_frames_gen * cfg.audio.channel * sizeof(float));

          rb_write(&stream_rb, (char *)stream_buf,
  srconv_stream.output_frames_gen * cfg.audio.channel * sizeof(float));
      }
      else {
          rb_write(&stream_rb, (char *)pa_pcm_buf, frameCount *
  cfg.audio.channel * sizeof(float));
      }

      atom_cond_signal(&stream_cond);
  }

  if (recording) {
      if ((!strcmp(cfg.rec.codec, "opus")) && (cfg.audio.samplerate != 48000)) {
          convert_record = true;
          samplerate_out = 48000;
      }

      if (convert_record == true) {
          srconv_record.end_of_input = 0;
          srconv_record.src_ratio = (float)samplerate_out /
  cfg.audio.samplerate; srconv_record.input_frames = frameCount;
          srconv_record.output_frames = frameCount * cfg.audio.channel *
  (srconv_record.src_ratio + 1) * sizeof(float);

          memcpy((float *)srconv_record.data_in, pa_pcm_buf, frameCount *
  cfg.audio.channel * sizeof(float));

          // The actual resample process
          src_process(srconv_state_record, &srconv_record);

          memcpy(record_buf, srconv_record.data_out,
  srconv_record.output_frames_gen * cfg.audio.channel * sizeof(float));

          rb_write(&rec_rb, (char *)record_buf, srconv_record.output_frames_gen
  * cfg.audio.channel * sizeof(float));
      }
      else {
          rb_write(&rec_rb, (char *)pa_pcm_buf, frameCount * cfg.audio.channel *
  sizeof(float));
      }

      atom_cond_signal(&rec_cond);
  }

  // tell snd_update_vu() that there is new audio data
  pa_new_frames = 1;
  */

  return paContinue;
}

int snd_callback2(const void *input, void *output, unsigned long frameCount,
                  const PaStreamCallbackTimeInfo *timeInfo,
                  PaStreamCallbackFlags statusFlags, void *userData) {
  float *pcm_input = (float *)input;
  if (statusFlags != 0) {
    printf("2 status: %lu\n", statusFlags);
  }

  if (cfg.audio.channel == 1) { // User has selected mono
    for (uint32_t i = 0; i < frameCount; i++) {
      if (num_of_input_channels2 ==
          1) { // If the device has only one channel use that channel as mono
               // input source
        pa_pcm_buf2[i] = pcm_input[i];
      } else { // If the device has more than one channel, average the user
               // selected left and right channel into a mono channel
        float left_sample, right_sample;
        float mono_sample;
        left_sample =
            pcm_input[num_of_input_channels2 * i + (cfg.audio.left_ch2 - 1)];
        right_sample =
            pcm_input[num_of_input_channels2 * i + (cfg.audio.right_ch2 - 1)];
        mono_sample = (left_sample + right_sample) / 2.0;
        pa_pcm_buf2[i] = mono_sample;
      }
    }
  } else { // User has selected stereo
    for (uint32_t i = 0; i < frameCount; i++) {
      if (num_of_input_channels2 ==
          1) { // If the device has only one channel, use the same channel for
               // left and right
        pa_pcm_buf2[2 * i] = pcm_input[i];
        pa_pcm_buf2[2 * i + 1] = pcm_input[i];
      } else { // If the device has more than one channel, use the selected left
               // and right channel as input source
        pa_pcm_buf2[2 * i] =
            pcm_input[num_of_input_channels2 * i + (cfg.audio.left_ch2 - 1)];
        pa_pcm_buf2[2 * i + 1] =
            pcm_input[num_of_input_channels2 * i + (cfg.audio.right_ch2 - 1)];
      }
    }
  }

  if (samplerate_dev2 != cfg.audio.samplerate) {
    // srconv_dev2.input_frames is equal to frameCount
    // srconv_dev2.output_frames_gen is equal to pa_frames
    src_process(srconv_state_dev2, &srconv_dev2);
    memcpy(pa_pcm_buf2, srconv_dev2.data_out,
           srconv_dev2.output_frames_gen * cfg.audio.channel * sizeof(float));
  }

  if (rb_write(&pa_pcm2_rb, (char *)pa_pcm_buf2,
               pa_frames * cfg.audio.channel * sizeof(float)) != 0) {
    printf("Write to pa_pcm_rb2 failed\n");
  }

  return paContinue;
}

void snd_start_streaming_thread(void) {
  wait_for_threads(stream_threads_running, "streaming");
  atom_cond_init(&stream_cond);

  kbytes_sent = 0;
  streaming = 1;
  stream_threads_running++;
  if (pthread_create(&stream_thread_detached, NULL, snd_stream_thread, NULL) !=
      0) {
    print_info(
        "Fatal error: Could not launch streaming thread. Please restart BUTT",
        1);
    stream_threads_running--;
    streaming = 0;
    return;
  }
}

void snd_start_mixer_thread(void) {
  atom_set_int(&close_mixer_thread, 0);
  rb_clear(&pa_pcm_rb);

  if (cfg.audio.dev2_num >= 0) {
    rb_clear(&pa_pcm2_rb);
  }

  snd_reset_samplerate_conv(SND_STREAM);
  snd_reset_samplerate_conv(SND_REC);

  printf("[DEBUG]  MIXER: Démarrage du thread mixer, headless=%d\n", g_headless_mode ? 1 : 0);
  fflush(stdout);
  
  if (pthread_create(&mixer_thread_joinable, NULL, snd_mixer_thread, NULL) !=
      0) {
    print_info(
        "Fatal error: Could not launch mixer thread. Please restart BUTT", 1);
    return;
  }
  
  printf("[DEBUG]  MIXER: Thread mixer créé avec succès\n");
  fflush(stdout);
}

void snd_stop_mixer_thread(void) {
  atom_set_int(&close_mixer_thread, 1);
  pthread_join(mixer_thread_joinable, NULL);
}

void *snd_mixer_thread(void *data) {
  printf("[DEBUG]  MIXER_THREAD: Démarrage, headless=%d\n", g_headless_mode ? 1 : 0);
  fflush(stdout);
  
  int frame_size = pa_frames * cfg.audio.channel * sizeof(float);
  int frame_len = frame_size / sizeof(float);

  int filled1, filled2;
  static int loop_count = 0;

  for (;;) {
    if (cfg.audio.dev2_num < 0) { // Only primary audio device is active
      do {
        filled1 = rb_filled(&pa_pcm_rb);
        if (atom_get_int(&close_mixer_thread) == 1) {
          break;
        }
        Pa_Sleep(1); // ms
      } while (filled1 < frame_size);

      if (atom_get_int(&close_mixer_thread) == 1) {
        break;
      }

      rb_read_len(&pa_pcm_rb, (char *)pa_mixer_buf, frame_size);

      // Apply gain to primary device
      for (int i = 0; i < frame_len; i++) {
        if (cfg.mixer.primary_device_muted == 1) {
          pa_mixer_buf[i] = 0;
        } else if (cfg.mixer.primary_device_gain != 1) {
          pa_mixer_buf[i] *= cfg.mixer.primary_device_gain;
        }

        if (cfg.mixer.cross_fader != 0) {
          pa_mixer_buf[i] *= cfg.mixer.primary_X_fader;
        }
      }
    } else { // Secondary audio device is active as well
      do {
        filled1 = rb_filled(&pa_pcm_rb);
        filled2 = rb_filled(&pa_pcm2_rb);
        if (atom_get_int(&close_mixer_thread) == 1) {
          break;
        }
        Pa_Sleep(1); // ms
      } while (filled1 < frame_size || filled2 < frame_size);

      if (atom_get_int(&close_mixer_thread) == 1) {
        break;
      }

      rb_read_len(&pa_pcm_rb, (char *)pa_mixer_buf, frame_size);
      rb_read_len(&pa_pcm2_rb, (char *)pa_mixer_buf2, frame_size);

      for (int i = 0; i < frame_len; i++) {
        // Apply gain to primary device
        if (cfg.mixer.primary_device_muted == 1) {
          pa_mixer_buf[i] = 0;
        } else if (cfg.mixer.primary_device_gain != 1) {
          pa_mixer_buf[i] *= cfg.mixer.primary_device_gain;
        }

        // Apply gain to secondary device
        if (cfg.mixer.secondary_device_muted == 1) {
          pa_mixer_buf2[i] = 0;
        } else if (cfg.mixer.secondary_device_gain != 1) {
          pa_mixer_buf2[i] *= cfg.mixer.secondary_device_gain;
        }

        if (cfg.mixer.cross_fader != 0) {
          pa_mixer_buf[i] *= cfg.mixer.primary_X_fader;
          pa_mixer_buf2[i] *= cfg.mixer.secondary_X_fader;
        }

        pa_mixer_buf[i] = (pa_mixer_buf[i] + pa_mixer_buf2[i]);
      }
    }

    // To my future self: Do not move this part into the "if (streaming)" block
    // below because the VU meter displays the contents of "stream_buf"
    memcpy(stream_buf, pa_mixer_buf, frame_size);
    if (cfg.mixer.streaming_gain != 1) {
      for (int i = 0; i < frame_len; i++) {
        stream_buf[i] *= cfg.mixer.streaming_gain;
      }
    }

    streaming_dsp->eq_active = cfg.dsp.equalizer_stream;
    streaming_dsp->drc_active = cfg.dsp.compressor_stream;
    if (streaming_dsp->hasToProcessSamples()) {
      if (reset_streaming_compressor == true) {
        streaming_dsp->reset_compressor();
        reset_streaming_compressor = false;
      }
      // Apply built-in DSP if StereoTool is disabled or set to complement
      // existing DSP
      if (!cfg.stereo_tool.enabled_stream || !cfg.stereo_tool.replace_dsp) {
        streaming_dsp->processSamples(stream_buf);
      }
    }

    // Apply StereoTool processing for streaming if enabled
    if (cfg.stereo_tool.enabled_stream) {
      // Lock mutex to check status safely
      pthread_mutex_lock(&st_stream.mutex);
      bool is_enabled = (st_stream.status == STEREO_TOOL_ENABLED);
      pthread_mutex_unlock(&st_stream.mutex);

      if (is_enabled) {
        // Check for bypass on silence if enabled
        bool should_bypass = false;
        if (cfg.stereo_tool.bypass_on_silence) {
          float peak_level = 0.0f;
          for (int i = 0; i < frame_len; i++) {
            float sample = fabs(stream_buf[i]);
            if (sample > peak_level)
              peak_level = sample;
          }
          float peak_db = 20.0f * log10f(peak_level);
          should_bypass = (peak_db < cfg.stereo_tool.bypass_threshold);
        }

        if (!should_bypass) {
          stereo_tool_process_samples(&st_stream, stream_buf, pa_frames);
        }
      }
    }

    // [PATCH SYNCHRONISATION] Mettre à jour buffer VU-meter streaming
    update_vu_buffers_post_stereotool(stream_buf, NULL, frame_size);

    // Send processed audio to AES67 output FIRST
    aes67_output_t *aes67_output = aes67_output_get_global_instance();
    if (aes67_output && aes67_output->initialized &&
        aes67_output->config.active) {
      aes67_output_send(aes67_output, stream_buf, frame_size);
    }

#ifdef __APPLE__
    if (blackhole_initialized) {
      // Envoi direct sans copie pour performances optimales
      blackhole_output.sendInterleaved(stream_buf, pa_frames);
    }
#endif

    // AMÉLIORATION: Synchronisation améliorée pour éviter la distorsion
    // S'assurer que les données sont bien synchronisées avant l'envoi
    if (streaming) {
      // Vérifier que les données ne sont pas toutes nulles
      bool has_valid_data = false;
      for (int i = 0; i < frame_len && i < 100; i++) {
        if (fabs(stream_buf[i]) > 0.0001f) {
          has_valid_data = true;
          break;
        }
      }

      if (has_valid_data) {
        if ((!strcmp(cfg.audio.codec, "opus")) &&
            (cfg.audio.samplerate != 48000)) {
          srconv_opus_stream.data_in = stream_buf;
          src_process(srconv_state_opus_stream, &srconv_opus_stream);
          rb_write(&stream_rb, (char *)srconv_opus_stream.data_out,
                   (int)(srconv_opus_stream.output_frames_gen *
                         cfg.audio.channel * sizeof(float)));
        } else {
          rb_write(&stream_rb, (char *)stream_buf, frame_size);
        }
        atom_cond_signal(&stream_cond);
      }
    }

    memcpy(record_buf, pa_mixer_buf, frame_size);
    if (cfg.mixer.recording_gain != 1) {
      for (int i = 0; i < frame_len; i++) {
        record_buf[i] *= cfg.mixer.recording_gain;
      }
    }

    recording_dsp->eq_active = cfg.dsp.equalizer_rec;
    recording_dsp->drc_active = cfg.dsp.compressor_rec;
    if (recording_dsp->hasToProcessSamples()) {
      // printf("rec: \n");
      if (reset_recording_compressor == true) {
        recording_dsp->reset_compressor();
        reset_recording_compressor = false;
      }
      // Apply built-in DSP if StereoTool is disabled or set to complement
      // existing DSP
      if (!cfg.stereo_tool.enabled_rec || !cfg.stereo_tool.replace_dsp) {
        recording_dsp->processSamples(record_buf);
      }
    }

    // Apply StereoTool processing for recording if enabled
    if (cfg.stereo_tool.enabled_rec) {
      // Lock mutex to check status safely
      pthread_mutex_lock(&st_record.mutex);
      bool is_enabled = (st_record.status == STEREO_TOOL_ENABLED);
      pthread_mutex_unlock(&st_record.mutex);

      if (is_enabled) {
        // Check for bypass on silence if enabled
        bool should_bypass = false;
        if (cfg.stereo_tool.bypass_on_silence) {
          float peak_level = 0.0f;
          for (int i = 0; i < frame_len; i++) {
            float sample = fabs(record_buf[i]);
            if (sample > peak_level)
              peak_level = sample;
          }
          float peak_db = 20.0f * log10f(peak_level);
          should_bypass = (peak_db < cfg.stereo_tool.bypass_threshold);
        }

        if (!should_bypass) {
          stereo_tool_process_samples(&st_record, record_buf, pa_frames);
        }
      }
    }

    // [PATCH SYNCHRONISATION] Mettre à jour buffer VU-meter recording
    update_vu_buffers_post_stereotool(NULL, record_buf, frame_size);

    if (recording) {
      if ((!strcmp(cfg.rec.codec, "opus")) && (cfg.audio.samplerate != 48000)) {
        src_process(srconv_state_opus_record, &srconv_opus_record);
        rb_write(&rec_rb, (char *)srconv_opus_record.data_out,
                 (int)(srconv_opus_record.output_frames_gen *
                       cfg.audio.channel * sizeof(float)));
      } else {
        rb_write(&rec_rb, (char *)record_buf, frame_size);
      }
      atom_cond_signal(&rec_cond);
    }

    pa_new_frames = 1;
    static int mixer_frame_count = 0;
    mixer_frame_count++;
    if (mixer_frame_count <= 10 || mixer_frame_count % 50 == 0) { // Log les 10 premiers puis toutes les ~2.5 secondes
      printf("[DEBUG]  MIXER: pa_new_frames=1 (frame #%d), headless=%d\n", 
             mixer_frame_count, g_headless_mode ? 1 : 0);
      fflush(stdout);
    }
  }

  return NULL;
}

void *snd_stream_thread(void *data) {
  int sent;
  int rb_bytes_read;
  int encode_bytes_read = 0;
  int bytes_to_read;

  char *enc_buf = (char *)malloc(stream_rb.size * sizeof(char) * 10);
  char *audio_buf = (char *)malloc(stream_rb.size * sizeof(char) * 10);

  int (*xc_send)(char *buf, int buf_len) = NULL;

  static int new_stream = 0;

  if (cfg.srv[cfg.selected_srv]->type == ICECAST) {
    xc_send = &ic_send;
  }
#ifdef HAVE_LIBDATACHANNEL
  else if (cfg.srv[cfg.selected_srv]->type == WEBRTC) {
    xc_send = &webrtc_send;
  }
#endif
  else { // Shoutcast
    xc_send = &sc_send;
  }

  set_max_thread_priority();
  while (connected) {
    atom_cond_wait(&stream_cond);
    if (!connected) {
      break;
    }

    if (!strcmp(cfg.audio.codec, "opus")) {
      // Read always chunks of OPUS_FRAME_SIZE frames from the audio ringbuffer
      // to be compatible with OPUS
      bytes_to_read = OPUS_FRAME_SIZE * cfg.audio.channel * sizeof(float);

      while ((rb_filled(&stream_rb)) >= bytes_to_read) {
        if (opus_stream.state == OPUS_STATE_NEW_SONG_AVAILABLE) {
          opus_stream.state = OPUS_STATE_LAST_FRAME;
        }

        if (opus_stream.state == OPUS_STATE_NEW_STREAM) {
          opus_enc_reinit(&opus_stream);
          opus_enc_write_header(&opus_stream);
          encode_bytes_read = opus_enc_encode(
              &opus_stream, opus_stream.last_pcm_packet, enc_buf);
          if (xc_send(enc_buf, encode_bytes_read) == -1) {
            connected = 0;
            break;
          }
        }

        rb_read_len(&stream_rb, audio_buf, bytes_to_read);
        encode_bytes_read =
            opus_enc_encode(&opus_stream, (float *)audio_buf, enc_buf);

        if (xc_send(enc_buf, encode_bytes_read) == -1) {
          connected = 0;
        } else {
          kbytes_sent += encode_bytes_read / 1024.0;
        }
      }
    }
#ifdef HAVE_LIBFDK_AAC
    else if (!strcmp(cfg.audio.codec, "aac")) {
      bytes_to_read =
          aac_stream.info.frameLength * cfg.audio.channel * sizeof(float);
      while ((rb_filled(&stream_rb)) >= bytes_to_read) {
        rb_read_len(&stream_rb, audio_buf, bytes_to_read);
        encode_bytes_read =
            aac_enc_encode(&aac_stream, (float *)audio_buf, enc_buf,
                           bytes_to_read / (cfg.audio.channel * sizeof(float)),
                           stream_rb.size * 10);

        if (xc_send(enc_buf, encode_bytes_read) == -1) {
          connected = 0;
        } else {
          kbytes_sent += encode_bytes_read / 1024.0;
        }
      }
    }
#endif
    else // ogg, mp3 and flac need more data than opus in order to compress the
         // audio data
    {
      if (rb_filled(&stream_rb) < (int)(framepacket_size * sizeof(float))) {
        continue;
      }

      rb_bytes_read = rb_read(&stream_rb, audio_buf);
      if (rb_bytes_read == 0) {
        continue;
      }

      if (!strcmp(cfg.audio.codec, "mp3")) {
        encode_bytes_read =
            lame_enc_encode(&lame_stream, (float *)audio_buf, enc_buf,
                            rb_bytes_read / (cfg.audio.channel * sizeof(float)),
                            stream_rb.size * 10);
      }

      if (!strcmp(cfg.audio.codec, "ogg")) {
        encode_bytes_read = vorbis_enc_encode(
            &vorbis_stream, (float *)audio_buf, enc_buf,
            rb_bytes_read / (cfg.audio.channel * sizeof(float)));
      }

      if (!strcmp(cfg.audio.codec, "flac")) {
        encode_bytes_read = flac_enc_encode_stream(
            &flac_stream, (float *)audio_buf, (uint8_t *)enc_buf,
            rb_bytes_read / (cfg.audio.channel * sizeof(float)),
            cfg.audio.channel, new_stream);

        if (flac_stream.state == FLAC_STATE_UPDATE_META_DATA) {
          flac_enc_init_ogg_stream(&flac_stream);
        }

        if (encode_bytes_read == 0) {
          continue;
        }
      }

      if (xc_send(enc_buf, encode_bytes_read) == -1) {
        connected = 0;
      } else {
        kbytes_sent += encode_bytes_read / 1024.0;
      }
    }
  }

  free(enc_buf);
  free(audio_buf);

  // Detach thread (free ressources) because no one will call pthread_join() on
  // it
  pthread_detach(pthread_self());

  stream_threads_running--;
  return NULL;
}

void snd_stop_streaming_thread(void) {
  connected = 0;
  streaming = 0;

  atom_cond_signal(&stream_cond);

  print_info(_("disconnected\n"), 0);
}

void snd_start_recording_thread(void) {
  wait_for_threads(rec_threads_running, "recording");
  next_file = 0;
  kbytes_written = 0;
  recording = 1;

  atom_cond_init(&rec_cond);

  rec_threads_running++;
  if (pthread_create(&rec_thread_detached, NULL, snd_rec_thread, NULL) != 0) {
    print_info(
        "Fatal error: Could not launch recording thread. Please restart BUTT",
        1);
    rec_threads_running--;
    recording = 0;
    return;
  }

  print_info(_("Recording to:"), 0);
  print_info(cfg.rec.path, 0);
}

void snd_stop_recording_thread(void) {
  recording = 0;

  atom_cond_signal(&rec_cond);

  print_info(_("recording stopped"), 0);
}

// The recording stuff runs in its own thread
// this prevents dropouts in the recording in case the
// bandwidth is smaller than the selected streaming bitrate
void *snd_rec_thread(void *data) {
  int rb_bytes_read;
  int bytes_to_read;
  int opus_header_written;
  int enc_bytes_read;
  int buf_size = rec_rb.size * sizeof(char) * 10;

  char *enc_buf = (char *)malloc(buf_size);
  char *audio_buf = (char *)malloc(buf_size);

  opus_header_written = 0;

  set_max_thread_priority();

  while (recording) {
    atom_cond_wait(&rec_cond);

    if (next_file == 1) {
#ifdef HAVE_LIBFDK_AAC
      if (!strcmp(cfg.rec.codec, "aac")) {
        aac_enc_flush_file(&aac_rec, cfg.rec.fd);
        aac_enc_reinit(&aac_rec);

        fclose(cfg.rec.fd);
        cfg.rec.fd = next_fd;
        next_file = 0;
      }
#endif
      if (!strcmp(cfg.rec.codec, "ogg")) {
        // Flush encoder
        enc_bytes_read = vorbis_enc_encode(&vorbis_rec, NULL, enc_buf, 0);
        printf("flushed %d bytes\n", enc_bytes_read);
        fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd);
        fclose(cfg.rec.fd);
        cfg.rec.fd = next_fd;
        next_file = 0;

        // Re-init encoder for new file
        vorbis_enc_reinit(&vorbis_rec);
      }
      if (!strcmp(cfg.rec.codec, "opus")) {
        opus_rec.state = OPUS_STATE_LAST_FRAME;
        next_file = 0;
      }
      if (!strcmp(cfg.rec.codec, "flac")) {
        flac_enc_close_file(&flac_rec);
        flac_enc_reinit(&flac_rec);
        flac_enc_init_FILE(&flac_rec, next_fd);
        cfg.rec.fd = next_fd;
        next_file = 0;
      }
      if (!strcmp(cfg.rec.codec, "mp3")) {
        lame_enc_flush_file(&lame_rec, cfg.rec.fd);
        lame_enc_reinit(&lame_rec);
        fclose(cfg.rec.fd);
        cfg.rec.fd = next_fd;
        next_file = 0;
      }
      if (!strcmp(cfg.rec.codec, "wav")) {
        wav_write_header(cfg.rec.fd, cfg.audio.channel, cfg.audio.samplerate,
                         cfg.wav_codec_rec.bit_depth);
        fclose(cfg.rec.fd);
        cfg.rec.fd = next_fd;
        next_file = 0;
      }
    }

    // Opus and aac need  special treatments
    // The encoders need a predefined number of frames
    // Therefore we don't feed the encoder with all data we have in the
    // ringbuffer at once
    if (!strcmp(cfg.rec.codec, "opus")) {
      bytes_to_read = OPUS_FRAME_SIZE * cfg.audio.channel * sizeof(float);
      while ((rb_filled(&rec_rb)) >= bytes_to_read) {
        rb_read_len(&rec_rb, audio_buf, bytes_to_read);

        if (!opus_header_written) {
          opus_enc_write_header(&opus_rec);
          opus_header_written = 1;
        }

        enc_bytes_read =
            opus_enc_encode(&opus_rec, (float *)audio_buf, enc_buf);
        kbytes_written +=
            fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd) / 1024.0;

        if (opus_rec.state == OPUS_STATE_NEW_STREAM) {
          fclose(cfg.rec.fd);
          cfg.rec.fd = next_fd;
          opus_enc_reinit(&opus_rec);
          opus_enc_write_header(&opus_rec);
          opus_header_written = 1;
          enc_bytes_read =
              opus_enc_encode(&opus_rec, opus_rec.last_pcm_packet, enc_buf);
          kbytes_written +=
              fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd) / 1024.0;
        }
      }
    }
#ifdef HAVE_LIBFDK_AAC
    else if (!strcmp(cfg.rec.codec, "aac")) {
      bytes_to_read =
          aac_rec.info.frameLength * cfg.audio.channel * sizeof(float);
      while ((rb_filled(&rec_rb)) >= bytes_to_read) {
        rb_read_len(&rec_rb, audio_buf, bytes_to_read);

        enc_bytes_read = aac_enc_encode(
            &aac_rec, (float *)audio_buf, enc_buf,
            bytes_to_read / (cfg.audio.channel * sizeof(float)), buf_size);
        kbytes_written +=
            fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd) / 1024.0;
      }
    }
#endif
    else {
      if (rb_filled(&rec_rb) < (int)(framepacket_size * sizeof(float))) {
        continue;
      }

      rb_bytes_read = rb_read(&rec_rb, audio_buf);
      if (rb_bytes_read == 0) {
        continue;
      }

      if (!strcmp(cfg.rec.codec, "mp3")) {
        enc_bytes_read = lame_enc_encode(
            &lame_rec, (float *)audio_buf, enc_buf,
            rb_bytes_read / (cfg.audio.channel * sizeof(float)), buf_size);
        kbytes_written +=
            fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd) / 1024.0;
      }

      if (!strcmp(cfg.rec.codec, "ogg")) {
        if (vorbis_rec.header_written == 0) {
          vorbis_enc_write_header(&vorbis_rec);
        }

        enc_bytes_read = vorbis_enc_encode(
            &vorbis_rec, (float *)audio_buf, enc_buf,
            rb_bytes_read / (cfg.audio.channel * sizeof(float)));
        kbytes_written +=
            fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd) / 1024.0;
      }

      if (!strcmp(cfg.rec.codec, "flac")) {
        flac_enc_encode(&flac_rec, (float *)audio_buf,
                        rb_bytes_read / (cfg.audio.channel * sizeof(float)),
                        cfg.audio.channel);
        kbytes_written = flac_enc_get_bytes_written() / 1024.0;
      }

      if (!strcmp(cfg.rec.codec, "wav")) {
        // Permanently update the WAV header
        // so in case of a crash we still have a valid WAV file
        wav_write_header(cfg.rec.fd, cfg.audio.channel, cfg.audio.samplerate,
                         cfg.wav_codec_rec.bit_depth);

        // Convert float to samples to int16 samples
        float *pcm_float = (float *)audio_buf;
        int16_t *pcm_int16 = (int16_t *)audio_buf;
        int32_t *pcm_int32 = (int32_t *)audio_buf;

        for (uint32_t i = 0; i < rb_bytes_read / sizeof(float); i++) {
          if (pcm_float[i] > 0) {
            if (cfg.wav_codec_rec.bit_depth == 16) {
              pcm_int16[i] =
                  (int16_t)round(fmin(pcm_float[i] * INT16_MAX, INT16_MAX));
            } else if (cfg.wav_codec_rec.bit_depth == 24) {
              pcm_int32[i] =
                  (int32_t)round(fmin(pcm_float[i] * INT24_MAX, INT24_MAX));

              audio_buf[i * 3 + 0] = audio_buf[i * 4 + 0]; // lsb
              audio_buf[i * 3 + 1] = audio_buf[i * 4 + 1]; // center byte
              audio_buf[i * 3 + 2] = audio_buf[i * 4 + 2]; // msb
            } else { // cfg.wav_codec_rec.bit_depth == 32
              pcm_int32[i] =
                  (int32_t)round(fmin(pcm_float[i] * INT32_MAX, INT32_MAX));
            }
          } else {
            if (cfg.wav_codec_rec.bit_depth == 16) {
              pcm_int16[i] =
                  (int16_t)round(fmax(-pcm_float[i] * INT16_MIN, INT16_MIN));
            } else if (cfg.wav_codec_rec.bit_depth == 24) {
              pcm_int32[i] =
                  (int32_t)round(fmax(-pcm_float[i] * INT24_MIN, INT24_MIN));

              audio_buf[i * 3 + 0] = audio_buf[i * 4 + 0]; // lsb
              audio_buf[i * 3 + 1] = audio_buf[i * 4 + 1]; // center byte
              audio_buf[i * 3 + 2] = audio_buf[i * 4 + 2]; // msb
            } else { // cfg.wav_codec_rec.bit_depth == 32
              pcm_int32[i] =
                  (int32_t)round(fmax(-pcm_float[i] * INT32_MIN, INT32_MIN));
            }
          }
        }

        kbytes_written += fwrite(audio_buf, cfg.wav_codec_rec.bit_depth / 8,
                                 rb_bytes_read / sizeof(float), cfg.rec.fd) /
                          1024.0;
      }
    }
  }

  if (!strcmp(cfg.rec.codec, "wav")) {
    wav_write_header(cfg.rec.fd, cfg.audio.channel, cfg.audio.samplerate,
                     cfg.wav_codec_rec.bit_depth);
  } else if (!strcmp(cfg.rec.codec,
                     "flac")) { // The flac encoder closes the file
    flac_enc_close_file(&flac_rec);
  } else if (!strcmp(cfg.rec.codec, "mp3")) {
    lame_enc_flush_file(&lame_rec, cfg.rec.fd);
    lame_enc_reinit(&lame_rec); // Prepare for next recording
    fclose(cfg.rec.fd);
  } else if (!strcmp(cfg.rec.codec, "ogg")) {
    enc_bytes_read = vorbis_enc_encode(&vorbis_rec, NULL, enc_buf, 0);
    vorbis_enc_reinit(&vorbis_rec);
    fwrite(enc_buf, 1, enc_bytes_read, cfg.rec.fd);
    fclose(cfg.rec.fd);
  }

#ifdef HAVE_LIBFDK_AAC
  else if (!strcmp(cfg.rec.codec, "aac")) {
    aac_enc_flush_file(&aac_rec, cfg.rec.fd);
    aac_enc_reinit(&aac_rec);
    fclose(cfg.rec.fd);
  }
#endif
  else if (!strcmp(cfg.rec.codec, "opus")) {
    opus_enc_reinit(&opus_rec);
    fclose(cfg.rec.fd);
  } else {
    fclose(cfg.rec.fd);
  }

  free(enc_buf);
  free(audio_buf);

  // Detach thread (free ressources) because no one will call pthread_join() on
  // it
  pthread_detach(pthread_self());

  rec_threads_running--;
  return NULL;
}

void snd_update_vu(int reset) {
  int i;
  float decay = cfg.audio.samplerate < 88200 ? 0.5f : 0.7f;
  if (cfg.audio.samplerate == 48000) {
    decay = 0.65f;
  }

  static float stream_lpeak = 0;
  static float stream_rpeak = 0;
  static float rec_lpeak = 0;
  static float rec_rpeak = 0;
  static int call_cnt = 1;
  static double stream_lavg = 0;
  static double stream_ravg = 0;
  static double rec_lavg = 0;
  static double rec_ravg = 0;

  if (reset == 1) {
    if (stream_buf && framepacket_size > 0) {
      memset(stream_buf, 0, framepacket_size * sizeof(float));
    }
    if (record_buf && framepacket_size > 0) {
      memset(record_buf, 0, framepacket_size * sizeof(float));
    }
    if (vu_stream_buf_post && vu_buf_size > 0) {
      memset(vu_stream_buf_post, 0, vu_buf_size);
    }
    if (vu_record_buf_post && vu_buf_size > 0) {
      memset(vu_record_buf_post, 0, vu_buf_size);
    }

    vu_init(); // Reset peak indicators
    call_cnt = 1;
    stream_lpeak = 0;
    stream_rpeak = 0;
    rec_lpeak = 0;
    rec_rpeak = 0;
    stream_lavg = 0;
    stream_ravg = 0;
    rec_lavg = 0;
    rec_ravg = 0;
    return;
  }

  if (!stream_buf || !record_buf || framepacket_size <= 0 || cfg.audio.channel <= 0) {
    return;
  }

  // [PATCH SYNCHRONISATION] Utiliser les buffers POST-StereoTool si disponibles
  float *actual_stream_buf = vu_stream_buf_post ? vu_stream_buf_post : stream_buf;
  float *actual_record_buf = vu_record_buf_post ? vu_record_buf_post : record_buf;

  for (i = 0; i < framepacket_size; i += cfg.audio.channel) {
    float left_sample = fabs(actual_stream_buf[i]);
    float right_sample = fabs(actual_stream_buf[i + (cfg.audio.channel - 1)]);

    if (left_sample > stream_lpeak) {
      stream_lpeak = left_sample;
    }
    if (right_sample > stream_rpeak) {
      stream_rpeak = right_sample;
    }

    if (fabs(actual_record_buf[i]) > rec_lpeak) {
      rec_lpeak = fabs(actual_record_buf[i]);
    }
    if (fabs(actual_record_buf[i + (cfg.audio.channel - 1)]) > rec_rpeak) {
      rec_rpeak = fabs(actual_record_buf[i + (cfg.audio.channel - 1)]);
    }
  }

  float mean_stream_peak = stream_lpeak / 2.0f + stream_rpeak / 2.0f;
  float mean_stream_peak_dB = mean_stream_peak > 0 ? 20.0f * log10f(mean_stream_peak) : -100.0f;

  if (mean_stream_peak_dB < -cfg.audio.silence_level) {
    silence_detected = true;
  } else {
    silence_detected = false;
  }

  if (mean_stream_peak_dB > -cfg.audio.signal_level) {
    signal_detected = true;
  } else {
    signal_detected = false;
  }

  stream_lavg = (decay * stream_lpeak) + (1.0f - decay) * stream_lavg;
  stream_ravg = (decay * stream_rpeak) + (1.0f - decay) * stream_ravg;
  rec_lavg = (decay * rec_lpeak) + (1.0f - decay) * rec_lavg;
  rec_ravg = (decay * rec_rpeak) + (1.0f - decay) * rec_ravg;

  // Seuil de silence numérique (-90 dB = 3.16e-5) pour éviter la dérive flottante vers -240 dB
  if (stream_lavg < 0.00003162f) stream_lavg = 0;
  if (stream_ravg < 0.00003162f) stream_ravg = 0;
  if (rec_lavg < 0.00003162f) rec_lavg = 0;
  if (rec_ravg < 0.00003162f) rec_ravg = 0;

  if (call_cnt == 1) {
    if (vu_level_type == SND_STREAM) {
      vu_meter(stream_lavg, stream_ravg, stream_lpeak, stream_rpeak);
    } else {
      vu_meter(rec_lavg, rec_ravg, rec_lpeak, rec_rpeak);
    }

    if (!g_headless_mode && fl_g && fl_g->LED_comp_threshold) {
      if (cfg.dsp.compressor_stream == 1) {
        fl_g->LED_comp_threshold->set_state(
            streaming_dsp->is_compressing == true ? LED::LED_ON : LED::LED_OFF);
      } else if (cfg.dsp.compressor_rec == 1) {
        fl_g->LED_comp_threshold->set_state(
            recording_dsp->is_compressing == true ? LED::LED_ON : LED::LED_OFF);
      }
    }

    call_cnt = 0;
  } else {
    call_cnt++;
    stream_lpeak = 0;
    stream_rpeak = 0;
    rec_lpeak = 0;
    rec_rpeak = 0;
  }

  pa_new_frames = 0;
}

void update_vu_buffers_post_stereotool(float *stream_buffer,
                                       float *record_buffer, int frame_size) {
  if (vu_buf_size < frame_size) {
    vu_stream_buf_post = (float *)realloc(vu_stream_buf_post, frame_size);
    vu_record_buf_post = (float *)realloc(vu_record_buf_post, frame_size);
    vu_buf_size = frame_size;
  }

  if (stream_buffer && vu_stream_buf_post) {
    memcpy(vu_stream_buf_post, stream_buffer, frame_size);
  }
  if (record_buffer && vu_record_buf_post) {
    memcpy(vu_record_buf_post, record_buffer, frame_size);
  }
}

void snd_free_device_list(snd_dev_t **dev_list, int dev_count) {
  if (dev_list == NULL) {
    return;
  }

  for (int i = 0; i < SND_MAX_DEVICES; i++) {
    if (i < dev_count) {
      free(dev_list[i]->name);
    }

    free(dev_list[i]);
  }
  free(dev_list);
}

snd_dev_t **snd_get_devices(int *dev_count) {
  int available_devices, sr_count, dev_num;
  bool sr_supported = 0;
  bool has_default_input_devices = 0;
  const PaDeviceInfo *p_di;
  char info_buf[256];
  PaStreamParameters pa_params;

  int sr[] = {8000,  11025, 12000, 16000, 22050, 24000,
              32000, 44100, 48000, 88200, 96000};

  snd_dev_t **dev_list;
  dev_list = (snd_dev_t **)malloc(SND_MAX_DEVICES * sizeof(snd_dev_t *));

  for (int i = 0; i < SND_MAX_DEVICES; i++) {
    dev_list[i] = (snd_dev_t *)malloc(sizeof(snd_dev_t));
  }

  dev_num = 0;
  if (Pa_GetDefaultInputDevice() != paNoDevice) {
    dev_list[dev_num]->name =
        (char *)malloc(strlen(_("Default PCM device (default)")) + 1);
    strcpy(dev_list[dev_num]->name, _("Default PCM device (default)"));
    dev_list[dev_num]->dev_id = Pa_GetDefaultInputDevice();
    has_default_input_devices = 1;
    dev_num = 1;
  }

  available_devices = Pa_GetDeviceCount();
  if (available_devices < 0) {
    snprintf(info_buf, sizeof(info_buf), "PaError: %s",
             Pa_GetErrorText(available_devices));
    print_info(info_buf, 1);
  }

  for (int i = 0; i < available_devices && i < SND_MAX_DEVICES - 1; i++) {
    sr_count = 0;
    p_di = Pa_GetDeviceInfo(i);
    if (p_di == NULL) {
      snprintf(info_buf, sizeof(info_buf), _("Error getting device Info (%d)"),
               i);
      print_info(info_buf, 1);
      continue;
    }

    // Save only devices which have input Channels
    if (p_di->maxInputChannels <= 0) {
      continue;
    }

    const PaHostApiInfo *pa_hostapi = Pa_GetHostApiInfo(p_di->hostApi);
    pa_params.device = i;
    pa_params.channelCount = p_di->maxInputChannels;
    pa_params.sampleFormat = paFloat32;
    pa_params.suggestedLatency = p_di->defaultHighInputLatency;
    pa_params.hostApiSpecificStreamInfo = NULL;

    // add the supported samplerates to the device structure
    for (uint32_t j = 0; j < sizeof(sr) / sizeof(sr[0]); j++) {
      if (Pa_IsFormatSupported(&pa_params, NULL, sr[j]) ==
          paFormatIsSupported) {
        dev_list[dev_num]->sr_list[sr_count] = sr[j];
        sr_count++;
        sr_supported = 1;
      }
    }
    // Go to the next device if this one doesn't support at least one of our
    // samplerates
    if (!sr_supported) {
      continue;
    }

    dev_list[dev_num]->num_of_sr = sr_count;

    // Mark the end of the samplerate list for this device with a 0
    dev_list[dev_num]->sr_list[sr_count] = 0;

    dev_list[dev_num]->name =
        (char *)malloc(strlen(p_di->name) + strlen(pa_hostapi->name) + 10);
    dev_list[dev_num]->dev_id = i;
    dev_list[dev_num]->num_of_channels = p_di->maxInputChannels;
    dev_list[dev_num]->is_asio = pa_hostapi->type == paASIO;
    snprintf(dev_list[dev_num]->name,
             strlen(p_di->name) + strlen(pa_hostapi->name) + 10, "%s [%s]",
             p_di->name, pa_hostapi->name);

    // copy the sr_list from the device where the
    // virtual default device points to
    if (has_default_input_devices == 1) {
      if (dev_list[0]->dev_id == dev_list[dev_num]->dev_id) {
        memcpy(dev_list[0]->sr_list, dev_list[dev_num]->sr_list,
               sizeof(dev_list[dev_num]->sr_list));
        dev_list[0]->num_of_sr = dev_list[dev_num]->num_of_sr;
        dev_list[0]->num_of_channels = dev_list[dev_num]->num_of_channels;
        dev_list[0]->is_asio = dev_list[dev_num]->is_asio;
      }
    }

    // Replace  characters from the device name that have a special meaning to
    // FLTK
    strrpl(&dev_list[dev_num]->name, (char *)"\\", (char *)" ",
           MODE_ALL); // Must come first
    strrpl(&dev_list[dev_num]->name, (char *)"/", (char *)"\\/", MODE_ALL);
    strrpl(&dev_list[dev_num]->name, (char *)"|", (char *)" ", MODE_ALL);
    strrpl(&dev_list[dev_num]->name, (char *)"\t", (char *)" ", MODE_ALL);
    strrpl(&dev_list[dev_num]->name, (char *)"_", (char *)" ", MODE_ALL);
    strrpl(&dev_list[dev_num]->name, (char *)"&", (char *)"+", MODE_ALL);

    dev_num++;
  } // for(i = 0; i < devcount && i < 100; i++)

  *dev_count = dev_num;

  return dev_list;
}

void snd_print_devices(void) {
  PaError err;
  const PaDeviceInfo *di;

  if ((err = Pa_Initialize()) != paNoError) {
    printf("PortAudio init failed:\n%s\n", Pa_GetErrorText(err));
    return;
  }

  int dev_count;
  snd_dev_t **dev_list;
  dev_list = snd_get_devices(&dev_count);

  if (dev_count == 0) {
    printf("No input audio device available\n");
    return;
  }

  for (int i = 0; i < dev_count; i++) {
    printf("Device ID: %d\n", i);
    printf("Device name: %s\n", dev_list[i]->name);
    printf("Number of channels: %d\n", dev_list[i]->num_of_channels);
    printf("Supported sample rates: ");
    for (int j = 0; j < dev_list[i]->num_of_sr; j++) {
      if (j < dev_list[i]->num_of_sr - 1) {
        printf("%d Hz, ", dev_list[i]->sr_list[j]);
      } else {
        printf("%d Hz", dev_list[i]->sr_list[j]);
      }
    }

    printf("\n\n");
  }

  snd_free_device_list(dev_list, dev_count);

  Pa_Terminate();
}

void snd_reset_samplerate_conv(int rec_or_stream) {
  int error;

  if (rec_or_stream == SND_STREAM) {
    if (srconv_state_opus_stream != NULL) {
      src_delete(srconv_state_opus_stream);
      srconv_state_opus_stream = NULL;
    }

    srconv_state_opus_stream =
        src_new(cfg.audio.resample_mode, cfg.audio.channel, &error);
    if (srconv_state_opus_stream == NULL) {
      print_info(_("ERROR: Could not initialize samplerate converter"), 0);
    }

    srconv_opus_stream.end_of_input = 0;
    srconv_opus_stream.src_ratio = 48000.0 / cfg.audio.samplerate;
    srconv_opus_stream.input_frames = pa_frames;
    srconv_opus_stream.output_frames =
        pa_frames * (1 + srconv_opus_stream.src_ratio);
  }

  if (rec_or_stream == SND_REC) {
    if (srconv_state_opus_record != NULL) {
      src_delete(srconv_state_opus_record);
      srconv_state_opus_record = NULL;
    }

    srconv_state_opus_record =
        src_new(cfg.audio.resample_mode, cfg.audio.channel, &error);
    if (srconv_state_opus_record == NULL) {
      print_info(_("ERROR: Could not initialize samplerate converter"), 0);
    }

    srconv_opus_record.end_of_input = 0;
    srconv_opus_record.src_ratio = 48000.0 / cfg.audio.samplerate;
    srconv_opus_record.input_frames = pa_frames;
    srconv_opus_record.output_frames =
        pa_frames * (1 + srconv_opus_record.src_ratio);
  }
}

char *snd_get_device_name(int id) {
  const PaDeviceInfo *pa_dev_info;

  pa_dev_info = Pa_GetDeviceInfo(id);
  if (pa_dev_info == NULL) {
    return NULL;
  } else {
    return strdup(
        pa_dev_info
            ->name); // Note: Make sure it will be free'd on the caller side
  }
}

int snd_get_number_of_channels(int id) {
  const PaDeviceInfo *pa_dev_info;

  pa_dev_info = Pa_GetDeviceInfo(id);
  if (pa_dev_info == NULL) {
    return 0;
  } else {
    return pa_dev_info->maxInputChannels;
  }
}

int snd_get_dev_num_by_name(char *name) {
  if (name == NULL) {
    return -1;
  }
  for (int i = 0; i < cfg.audio.dev_count; i++) {
    if (!strcmp(name, cfg.audio.pcm_list[i]->name)) {
      return i;
    }
  }

  // Real devices are named "device [host api]". A name without brackets is the
  // system default entry, which is translated: it may have been saved in
  // another language.
  if (strchr(name, '[') == NULL && cfg.audio.dev_count > 0 &&
      strchr(cfg.audio.pcm_list[0]->name, '[') == NULL) {
    return 0;
  }

  return -1; // Device not found
}

// PortAudio only sees new devices after a restart. No stream may be open.
int snd_rescan_devices(void) {
  snd_dev_t **old_list = cfg.audio.pcm_list;
  snd_dev_t **new_list;
  int old_count = cfg.audio.dev_count;
  int new_count = 0;
  int changed;

  if (streams_are_open) {
    return 0;
  }

  Pa_Terminate();
  if (snd_init() != 0) {
    return 0;
  }
  new_list = snd_get_devices(&new_count);

  changed = (new_count != old_count);
  for (int i = 0; !changed && i < new_count; i++) {
    changed = strcmp(old_list[i]->name, new_list[i]->name) != 0;
  }

  snd_lock_shared_state();
  cfg.audio.pcm_list = new_list;
  cfg.audio.dev_count = new_count;
  if (cfg.audio.dev_num < 0 || cfg.audio.dev_num >= new_count) {
    cfg.audio.dev_num = 0; // stays a valid index, see snd_source_is_missing()
  }
  if (cfg.audio.dev2_num >= new_count) {
    cfg.audio.dev2_num = 0;
  }
  snd_unlock_shared_state();

  snd_free_device_list(old_list, old_count);
  return changed;
}

void snd_close_streams(void) {
  if (!streams_are_open) {
    return;
  }
  printf("BUTT: Début cleanup streams audio...\n");

  // 1. Stop everything that uses the outputs and the buffers: no new audio...
  if (stream2 != NULL) {
    Pa_AbortStream(stream2);
    Pa_CloseStream(stream2);
    stream2 = NULL;
  }
  Pa_AbortStream(stream);
  Pa_CloseStream(stream);
  stream = NULL;
  streams_are_open = false;
  printf("BUTT: Stream principal arrêté\n");

  // ...no more mixing...
  snd_stop_mixer_thread();

  // ...and no more encoding, if streaming or recording has just been stopped
  if (!connected) {
    wait_for_threads(stream_threads_running, "streaming");
  }
  if (!recording) {
    wait_for_threads(rec_threads_running, "recording");
  }

  // 2. Only now release the outputs
  aes67_output_t *aes67_output = aes67_output_get_global_instance();
  if (aes67_output && aes67_output->initialized) {
    aes67_output_cleanup(aes67_output);
    printf("BUTT: AES67 nettoyé\n");
  }
#ifdef __APPLE__
  if (blackhole_initialized) {
    blackhole_output.close();
    blackhole_initialized = false;
    printf("BUTT: BlackHole nettoyé\n");
  }
#endif
  if (stereo_tool_is_available()) {
    stereo_tool_cleanup();
    printf("BUTT: StereoTool nettoyé\n");
  }

  // 3. VU meter
  g_stop_vu_meter_timer = 1;
  butt_remove_timeout(vu_meter_timer);
  g_vu_meter_timer_is_active = 0;
  g_stop_vu_meter_timer = 0;
  snd_update_vu(1);
  silence_detected = false;
  signal_detected = false;

  // 4. Buffers
  free_audio_buffers();
  free(vu_stream_buf_post);
  free(vu_record_buf_post);
  vu_stream_buf_post = NULL;
  vu_record_buf_post = NULL;
  vu_buf_size = 0;

  rb_free(&pa_pcm_rb);
  rb_free(&rec_rb);
  rb_free(&stream_rb);

  if (pa_pcm_buf2 != NULL) {
    free(pa_pcm_buf2);
    free(pa_mixer_buf2);
    pa_pcm_buf2 = NULL;
    pa_mixer_buf2 = NULL;
    rb_free(&pa_pcm2_rb);
  }
  printf("BUTT: Cleanup streams terminé\n");
}

void snd_init_aes67(void) {
  // Allow disabling AES67 via environment for diagnostics
  const char *skip_aes67_env = getenv("BUTT_SKIP_AES67");
  if (skip_aes67_env && (strcmp(skip_aes67_env, "1") == 0 ||
                         strcasecmp(skip_aes67_env, "true") == 0 ||
                         strcasecmp(skip_aes67_env, "yes") == 0)) {
    print_info("AES67: Skipped by BUTT_SKIP_AES67", 0);
    return;
  }
  // Initialize AES67 output after audio is fully initialized
  aes67_output_t *aes67_output = aes67_output_get_global_instance();
  if (aes67_output) {
    // IMPORTANT: Configurer TOUS les paramètres AVANT d'initialiser (création
    // du socket)
    aes67_output->config.sample_rate = cfg.audio.samplerate;
    aes67_output->config.channels = cfg.audio.channel;
    aes67_output->config.bit_depth = 24; // 24-bit (L24) standard AES67 pour OBS
    strncpy(aes67_output->config.destination_ip,
            cfg.aes67.ip ? cfg.aes67.ip : "239.69.145.58",
            sizeof(aes67_output->config.destination_ip) - 1);
    aes67_output->config.destination_port =
        cfg.aes67.port > 0 ? cfg.aes67.port : 5004;
    aes67_output->config.multicast =
        aes67_is_multicast_ip(aes67_output->config.destination_ip);
    aes67_output->config.ttl = cfg.aes67.ttl;
    aes67_output->config.dscp = cfg.aes67.dscp;

    // DEBUG: Afficher l'état de cfg.aes67.iface
    printf("[DEBUG]  DEBUG: cfg.aes67.iface = '%s' (ptr=%p, len=%zu)\n",
           cfg.aes67.iface ? cfg.aes67.iface : "(null)",
           (void *)cfg.aes67.iface,
           cfg.aes67.iface ? strlen(cfg.aes67.iface) : 0);

    if (cfg.aes67.iface && strlen(cfg.aes67.iface) > 0) {
      strncpy(aes67_output->config.outgoing_if, cfg.aes67.iface,
              sizeof(aes67_output->config.outgoing_if) - 1);
      aes67_output->config
          .outgoing_if[sizeof(aes67_output->config.outgoing_if) - 1] = '\0';
      printf("[OK]  AES67: Interface réseau pré-configurée: %s\n",
             cfg.aes67.iface);
    } else {
      printf("[WARN]   AES67: cfg.aes67.iface est vide au démarrage\n");
    }
    aes67_output->config.multicast_loopback = cfg.aes67.loopback;
    printf("[DEBUG]  DEBUG: multicast_loopback configuré = %d\n", cfg.aes67.loopback);

    // Maintenant initialiser (cela créera le socket avec tous les paramètres
    // corrects)
    if (aes67_output_init(aes67_output) == 0) {

      // NE PAS activer PTP par défaut - sera activé par l'interface utilisateur
      // si nécessaire aes67_output_enable_ptp(aes67_output, true);

      // Générer la description SDP
      aes67_output_generate_sdp(aes67_output);

      // NE PAS démarrer les annonces SAP par défaut - elles démarreront quand
      // AES67 sera activé aes67_output_start_sap_announcements(aes67_output);

      // Restaurer l'état depuis la config
      if (cfg.aes67.active) {
        aes67_output_enable(aes67_output);
        if (cfg.aes67.ptp) {
          aes67_output_set_ptp_enabled(aes67_output, true);
        }
        if (cfg.aes67.sap) {
          aes67_output_set_sap_enabled(aes67_output, true);
        }
        print_info(
            "AES67: Output initialized and ENABLED (restored from config)", 0);
      } else {
        aes67_output->config.active = false;
        print_info("AES67: Output initialized but DISABLED (default)", 0);
      }
      print_info("AES67: Audio format synchronized with system settings", 0);

      // Afficher la description SDP
      const char *sdp = aes67_output_get_sdp(aes67_output);
      if (sdp) {
        print_info("AES67: SDP Session Description:", 0);
        print_info(sdp, 0);
      }
    } else {
      print_info("AES67: Failed to initialize output", 1);
    }
  }

  // Initialiser BlackHole pour Whisper Streaming (macOS uniquement)
#ifdef __APPLE__
  print_info("BlackHole: Starting initialization...", 0);
  if (!blackhole_initialized) {
    int sample_rate = cfg.audio.samplerate;
    int channels = cfg.audio.channel;

    print_info("BlackHole: Attempting to initialize...", 0);
    if (blackhole_output.initialize(sample_rate, channels)) {
      blackhole_initialized = true;
      char msg[256];
      snprintf(msg, sizeof(msg),
               "✅ BlackHole initialisé pour Whisper Streaming (sample_rate: "
               "%d, channels: %d)",
               sample_rate, channels);
      print_info(msg, 0);
    } else {
      print_info(
          "⚠️  BlackHole non initialisé, Whisper Streaming ne fonctionnera pas",
          1);
      print_info("    Installez BlackHole avec: brew install blackhole-2ch", 0);
    }
  } else {
    print_info("BlackHole: Already initialized", 0);
  }
#endif
}

void snd_close_portaudio(void) { Pa_Terminate(); }
